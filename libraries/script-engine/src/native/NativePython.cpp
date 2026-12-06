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
#include <windows.h>
#endif

#include "NativeVM.h"

#ifdef OVERTE_NATIVE_PYTHON

#include <mutex>

namespace {

const char* SESSION_CAPSULE = "overte.session";

// The interpreter is started once and shared by all scripts; each call takes the GIL.
bool startPython() {
    static std::once_flag once;
    static bool started = false;
    std::call_once(once, [] {
        // The DLL is delay-loaded, so load it from the Python installation before the first call.
        if (!LoadLibraryW(OVERTE_PYTHON_DLL)) {
            return;
        }
        PyConfig config;
        PyConfig_InitIsolatedConfig(&config);
        PyStatus status = PyConfig_SetString(&config, &config.home, OVERTE_PYTHON_HOME);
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
    PyObject* result = json ? PyObject_CallMethod(json, function, "O", argument) : nullptr;
    Py_XDECREF(json);
    return result;
}

class NativePython : public NativeVM {
public:
    explicit NativePython(Invoke invoke) : _invoke(std::move(invoke)) {}

    ~NativePython() override {
        Lock lock;
        Py_CLEAR(_handler);
        Py_CLEAR(_globals);
        Py_CLEAR(_module);
    }

    std::string load(const std::string& library, const std::string& source, const std::string& name) override {
        Lock lock;
        static PyMethodDef instanceMethod = { "_overte_instance", instance, METH_VARARGS, nullptr };
        static PyMethodDef callMethod = { "_overte_call", call, METH_VARARGS, nullptr };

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
        PyDict_SetItemString(PyImport_GetModuleDict(), "overte", _module);

        std::string error = run(library, "overte.py", dictionary);
        if (!error.empty()) {
            return error;
        }

        // Let the script import other files from its own folder.
        const size_t slash = name.find_last_of('/');
        PyObject* path = PySys_GetObject("path");
        if (path && slash != std::string::npos) {
            PyObject* folder = PyUnicode_FromString(name.substr(0, slash).c_str());
            if (folder && !PySequence_Contains(path, folder)) {
                PyList_Insert(path, 0, folder);
            }
            Py_XDECREF(folder);
        }

        _globals = PyDict_New();
        PyDict_SetItemString(_globals, "__builtins__", PyEval_GetBuiltins());
        PyObject* mainName = PyUnicode_FromString("__main__");
        PyDict_SetItemString(_globals, "__name__", mainName);
        Py_XDECREF(mainName);
        // Interface has no console, so print() goes to the script log.
        PyObject* print = PyDict_GetItemString(dictionary, "_print");
        if (print) {
            PyDict_SetItemString(_globals, "print", print);
        }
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
