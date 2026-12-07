//
//  NativePython.cpp
//  libraries/script-engine/src/native
//
//  CPython. It is NOT sandboxed: NativeScripting only creates it for local files that the
//  user started from the Script Editor.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#ifdef OVERTE_NATIVE_PYTHON
#define PY_SSIZE_T_CLEAN
#include <Python.h>
#ifdef _WIN32
#include <windows.h>
#endif
#endif

#include "NativeVM.h"

#ifdef OVERTE_NATIVE_PYTHON

#include <atomic>
#include <mutex>

namespace {

const char* SESSION_CAPSULE = "overte.session";

// All scripts share one interpreter, because many extension modules cannot be loaded into
// sub-interpreters. This gives each script its own "overte" module and its own copies of the
// modules in its folder, without putting either under a name that another script would find.
const char* ISOLATION = R"PY(
import builtins, importlib.util, os, sys, types

def create(number, folder, overte):
    prefix = "_overte%d" % number
    own = dict(builtins.__dict__)
    local = {}
    standard = set(sys.builtin_module_names) | set(getattr(sys, "stdlib_module_names", ()))

    # (file, package folder) of a module in the script's folder, or None.
    def locate(name):
        base = os.path.join(folder, *name.split("."))
        init = os.path.join(base, "__init__.py")
        if os.path.isfile(init):
            return init, base
        if os.path.isfile(base + ".py"):
            return base + ".py", None
        if os.path.isdir(base):
            return None, base
        return None

    def is_local(top):
        if top in local:
            return True
        if not folder or top in standard:
            return False
        found = locate(top)
        # A plain folder must not hide an installed package of the same name.
        return found is not None and (found[0] is not None or importlib.util.find_spec(top) is None)

    def load(name):
        if name in local:
            return local[name]
        found = locate(name)
        if found is None:
            raise ModuleNotFoundError("No module named %r" % name, name=name)
        path, directory = found
        unique = prefix + "." + name
        module = types.ModuleType(unique)
        module.__dict__["__builtins__"] = own
        module.__package__ = unique if directory else unique.rpartition(".")[0]
        if directory:
            module.__path__ = [directory]
        local[name] = sys.modules[unique] = module
        try:
            if path:
                module.__file__ = path
                with open(path, "rb") as source:
                    exec(compile(source.read(), path, "exec"), module.__dict__)
        except BaseException:
            local.pop(name, None)
            sys.modules.pop(unique, None)
            raise
        parent, _, child = name.rpartition(".")
        if parent:
            setattr(local[parent], child, module)
        return module

    def import_module(name, globals=None, locals=None, fromlist=(), level=0):
        package = (globals or {}).get("__package__") or ""
        if level and package.startswith(prefix + "."):
            parts = package.split(".")[1:]
            if level > len(parts):
                raise ImportError("attempted relative import beyond top-level package")
            full = ".".join(parts[:len(parts) - level + 1] + ([name] if name else []))
        elif not level and name == "overte":
            return overte
        elif not level and is_local(name.partition(".")[0]):
            full = name
        else:
            return builtins.__import__(name, globals, locals, fromlist, level)
        pieces = full.split(".")
        for count in range(1, len(pieces) + 1):
            module = load(".".join(pieces[:count]))
        if not fromlist:
            return module if level else local[pieces[0]]
        for item in fromlist:
            if item != "*" and not hasattr(module, item) and locate(full + "." + item):
                load(full + "." + item)
        return module

    def forget():
        for name in list(local):
            sys.modules.pop(prefix + "." + name, None)
        local.clear()

    own["__import__"] = import_module
    # Interface has no console, so print() goes to the script log.
    if hasattr(overte, "_print"):
        own["print"] = overte._print
    return own, forget
)PY";

#ifdef _WIN32
// The folder of an installed Python of the version Interface was built with, or an empty string.
std::wstring findPythonHome() {
    const auto hasDll = [](const std::wstring& home) {
        return !home.empty() && GetFileAttributesW((home + L"\\" OVERTE_PYTHON_DLL).c_str()) != INVALID_FILE_ATTRIBUTES;
    };
    wchar_t buffer[MAX_PATH] = {};
    const DWORD length = GetEnvironmentVariableW(L"OVERTE_PYTHON_HOME", buffer, MAX_PATH);
    if (length > 0 && length < MAX_PATH && hasDll(buffer)) {
        return buffer;
    }
    // Where the python.org installers record themselves, per user and for all users.
    for (HKEY root : { HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE }) {
        DWORD size = sizeof(buffer);
        if (RegGetValueW(root, L"Software\\Python\\PythonCore\\" OVERTE_PYTHON_VERSION L"\\InstallPath", nullptr,
                         RRF_RT_REG_SZ, nullptr, buffer, &size) == ERROR_SUCCESS && hasDll(buffer)) {
            return buffer;
        }
    }
    return std::wstring();
}
#endif

// The interpreter is started once and shared by all scripts; each call takes the GIL.
bool startPython() {
    static std::once_flag once;
    static bool started = false;
    std::call_once(once, [] {
#ifdef _WIN32
        // The DLL is delay-loaded, so load it from the Python installation before the first call.
        const std::wstring home = findPythonHome();
        if (home.empty() || !LoadLibraryExW((home + L"\\" OVERTE_PYTHON_DLL).c_str(), nullptr,
                                            LOAD_WITH_ALTERED_SEARCH_PATH)) {
            return;
        }
#endif
        PyConfig config;
        PyConfig_InitIsolatedConfig(&config);
        PyStatus status = PyStatus_Ok();
#ifdef _WIN32
        status = PyConfig_SetString(&config, &config.home, home.c_str());
#endif
        if (!PyStatus_Exception(status)) {
            status = Py_InitializeFromConfig(&config);
        }
        PyConfig_Clear(&config);
        if (!PyStatus_Exception(status)) {
            PyEval_SaveThread();
            started = true;
        }
    });
    return started;
}

struct Lock {
    PyGILState_STATE state { PyGILState_Ensure() };
    ~Lock() { PyGILState_Release(state); }
};

// Data symbols such as Py_None and PyExc_* cannot be delay-loaded on Windows (LNK1194),
// so look them up through functions instead. All callers hold the GIL.
PyObject* pyNone() {
    static PyObject* none = nullptr;
    if (!none) {
        none = Py_BuildValue("");
    }
    return none;
}

PyObject* pyBuiltin(const char* name) {
    return PyDict_GetItemString(PyEval_GetBuiltins(), name);
}

// Describes and clears the pending Python exception.
std::string takeError() {
    PyObject* type = nullptr;
    PyObject* value = nullptr;
    PyObject* traceback = nullptr;
    PyErr_Fetch(&type, &value, &traceback);
    PyErr_NormalizeException(&type, &value, &traceback);
    std::string result = "unknown Python error";
    PyObject* module = PyImport_ImportModule("traceback");
    if (module && type) {
        PyObject* lines = PyObject_CallMethod(module, "format_exception", "OOO", type,
                                              value ? value : pyNone(), traceback ? traceback : pyNone());
        PyObject* empty = PyUnicode_FromString("");
        PyObject* text = lines && empty ? PyUnicode_Join(empty, lines) : nullptr;
        const char* utf8 = text ? PyUnicode_AsUTF8(text) : nullptr;
        if (utf8) {
            result = utf8;
        }
        Py_XDECREF(text);
        Py_XDECREF(empty);
        Py_XDECREF(lines);
    }
    Py_XDECREF(module);
    Py_XDECREF(type);
    Py_XDECREF(value);
    Py_XDECREF(traceback);
    PyErr_Clear();
    return result;
}

PyObject* callJson(const char* function, PyObject* argument) {
    PyObject* json = PyImport_ImportModule("json");
    // "(O)": with a plain "O", a tuple would be spread over several arguments instead of being passed itself.
    PyObject* result = json ? PyObject_CallMethod(json, function, "(O)", argument) : nullptr;
    Py_XDECREF(json);
    return result;
}

class NativePython : public NativeVM {
public:
    explicit NativePython(Invoke invoke) : _invoke(std::move(invoke)) {}

    ~NativePython() override {
        Lock lock;
        if (_forget) {
            PyObject* result = PyObject_CallObject(_forget, nullptr);
            if (!result) {
                PyErr_Clear();
            }
            Py_XDECREF(result);
        }
        Py_CLEAR(_forget);
        Py_CLEAR(_builtins);
        Py_CLEAR(_handler);
        Py_CLEAR(_globals);
        Py_CLEAR(_module);
    }

    std::string load(const std::string& library, const std::string& source, const std::string& name) override {
        Lock lock;
        static PyMethodDef instanceMethod = { "_overte_instance", instance, METH_VARARGS, nullptr };
        static PyMethodDef callMethod = { "_overte_call", call, METH_VARARGS, nullptr };

        if (_module) {
            return "the Python script is already loaded";
        }
        // Every script gets its own "overte" module.
        _module = PyModule_New("overte");
        if (!_module) {
            return takeError();
        }
        PyObject* dictionary = PyModule_GetDict(_module);
        PyObject* session = PyCapsule_New(this, SESSION_CAPSULE, nullptr);
        PyObject* instanceFunction = PyCFunction_New(&instanceMethod, session);
        PyObject* callFunction = PyCFunction_New(&callMethod, session);
        PyDict_SetItemString(dictionary, "__builtins__", PyEval_GetBuiltins());
        PyDict_SetItemString(dictionary, "_overte_instance", instanceFunction);
        PyDict_SetItemString(dictionary, "_overte_call", callFunction);
        Py_XDECREF(instanceFunction);
        Py_XDECREF(callFunction);
        Py_XDECREF(session);

        std::string error = run(library, "overte.py", dictionary);
        if (!error.empty()) {
            return error;
        }

        const size_t slash = name.find_last_of('/');
        error = isolate(slash == std::string::npos ? std::string() : name.substr(0, slash));
        if (!error.empty()) {
            return error;
        }

        _globals = PyDict_New();
        PyDict_SetItemString(_globals, "__builtins__", _builtins);
        PyObject* mainName = PyUnicode_FromString("__main__");
        PyDict_SetItemString(_globals, "__name__", mainName);
        Py_XDECREF(mainName);
        return run(source, name, _globals);
    }

    std::string dispatch(const std::string& arguments) override {
        Lock lock;
        if (!_handler) {
            return std::string();
        }
        PyObject* text = PyUnicode_FromString(arguments.c_str());
        PyObject* list = text ? callJson("loads", text) : nullptr;
        PyObject* tuple = list ? PySequence_Tuple(list) : nullptr;
        PyObject* result = tuple ? PyObject_CallObject(_handler, tuple) : nullptr;
        const std::string error = result ? std::string() : takeError();
        Py_XDECREF(result);
        Py_XDECREF(tuple);
        Py_XDECREF(list);
        Py_XDECREF(text);
        return error;
    }

private:
    static NativePython* fromCapsule(PyObject* capsule) {
        return static_cast<NativePython*>(PyCapsule_GetPointer(capsule, SESSION_CAPSULE));
    }

    static PyObject* instance(PyObject*, PyObject*) {
        return PyLong_FromLong(1);
    }

    // _overte_call(instance, name, *arguments)
    static PyObject* call(PyObject* capsule, PyObject* args) {
        NativePython* self = fromCapsule(capsule);
        const Py_ssize_t size = PyTuple_Size(args);
        const char* name = size >= 2 ? PyUnicode_AsUTF8(PyTuple_GetItem(args, 1)) : nullptr;
        if (!self || !name) {
            PyErr_SetString(pyBuiltin("TypeError"), "_overte_call(instance, name, ...)");
            return nullptr;
        }
        const std::string function = name;
        if (function == "register" && size == 3) {
            PyObject* handler = PyTuple_GetItem(args, 2);
            Py_INCREF(handler);
            Py_XSETREF(self->_handler, handler);
            PyObject* none = pyNone();
            Py_INCREF(none);
            return none;
        }

        PyObject* rest = PyTuple_GetSlice(args, 2, size);
        PyObject* encoded = rest ? callJson("dumps", rest) : nullptr;
        Py_XDECREF(rest);
        const char* json = encoded ? PyUnicode_AsUTF8(encoded) : nullptr;
        if (!json) {
            Py_XDECREF(encoded);
            return nullptr;
        }
        const std::string arguments = json;
        Py_DECREF(encoded);

        std::string reply;
        // The bridge may wait for the network, so let other scripts run meanwhile.
        Py_BEGIN_ALLOW_THREADS
        reply = self->_invoke(function, arguments);
        Py_END_ALLOW_THREADS

        PyObject* text = PyUnicode_FromString(reply.c_str());
        PyObject* decoded = text ? callJson("loads", text) : nullptr;
        Py_XDECREF(text);
        if (!decoded) {
            return nullptr;
        }
        PyObject* failure = PyDict_GetItemString(decoded, "e");
        if (failure) {
            PyErr_SetObject(pyBuiltin("RuntimeError"), failure);
            Py_DECREF(decoded);
            return nullptr;
        }
        PyObject* result = PyDict_GetItemString(decoded, "r");
        if (!result) {
            result = pyNone();
        }
        Py_INCREF(result);
        Py_DECREF(decoded);
        return result;
    }

    // Creates the builtins of this script, with its own "import".
    std::string isolate(const std::string& folder) {
        static std::atomic<int> count { 0 };
        PyObject* globals = PyDict_New();
        PyDict_SetItemString(globals, "__builtins__", PyEval_GetBuiltins());
        std::string error = run(ISOLATION, "isolation", globals);
        if (error.empty()) {
            PyObject* create = PyDict_GetItemString(globals, "create");
            PyObject* result = PyObject_CallFunction(create, "isO", ++count, folder.c_str(), _module);
            if (result) {
                _builtins = PyTuple_GetItem(result, 0);
                _forget = PyTuple_GetItem(result, 1);
                Py_XINCREF(_builtins);
                Py_XINCREF(_forget);
                Py_DECREF(result);
            } else {
                error = takeError();
            }
        }
        Py_DECREF(globals);
        return error;
    }

    std::string run(const std::string& source, const std::string& name, PyObject* globals) {
        PyObject* code = Py_CompileString(source.c_str(), name.c_str(), Py_file_input);
        PyObject* result = code ? PyEval_EvalCode(code, globals, globals) : nullptr;
        const std::string error = result ? std::string() : takeError();
        Py_XDECREF(result);
        Py_XDECREF(code);
        return error;
    }

    Invoke _invoke;
    PyObject* _module { nullptr };
    PyObject* _globals { nullptr };
    PyObject* _builtins { nullptr };
    PyObject* _forget { nullptr };
    PyObject* _handler { nullptr };
};

}

std::unique_ptr<NativeVM> createNativePython(NativeVM::Invoke invoke) {
    if (!startPython()) {
        return nullptr;
    }
    return std::make_unique<NativePython>(std::move(invoke));
}

bool isNativePythonAvailable() {
    return startPython();
}

#else

std::unique_ptr<NativeVM> createNativePython(NativeVM::Invoke) {
    return nullptr;
}

bool isNativePythonAvailable() {
    return false;
}

#endif
