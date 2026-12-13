//
//  python.js
//
//  Python binding. Scripts normally run on Skulpt (a Python 3 subset in JavaScript), which is
//  sandboxed like JavaScript. A local .py file that you start with Run in the Script Editor
//  runs on the CPython built into Interface instead, with full access to your computer.
//  Usage in a wrapper script:
//      (function () { return Script.require("../../modules/python.js").entityUrl(Script.resolvePath("toucher.py")); });
//
//  Python side:
//      import overte
//      @overte.on_touch
//      def touched(entity, who):
//          entity.say(who + " touched me! (touch #" + str(overte.count()) + ")")
//
//  The classes (Vec3, Color, Entity, Behaviour, Timer) are in overte.py, next to this file.
//  Needs skulpt.min.js and skulpt-stdlib.js in ./skulpt/.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

/* global Sk, Script, NativeScripting, JSON */

var LIBRARY_URL = Script.require.resolve("./overte.py", __filename);
var SKULPT_URL = "/~/modules/skulpt/skulpt.min.js";
var STDLIB_URL = "/~/modules/skulpt/skulpt-stdlib.js";

var bridge = module.require("./bridge.js");
var librarySource = null;
var instances = {};
var nextInstance = 0;
var loading = 0;   // the instance whose script is being imported
var ready = false;
var output = "";

function toPython(value) {
    return value === undefined || value === null ? Sk.builtin.none.none$ : Sk.ffi.remapToPy(value);
}

// Skulpt runs the code it compiles with eval(). In Interface the global eval() does nothing when it is
// called from a timer or download callback, which is where scripts are loaded, so it gets a direct eval.
function evaluate() {
    return eval(arguments[0]); // eslint-disable-line no-eval
}

function configure() {
    if (ready) {
        return;
    }
    Script.include(SKULPT_URL);
    Script.include(STDLIB_URL);
    var skulptGlobal = Object.create(Sk.global);
    skulptGlobal.eval = evaluate;
    Sk.global = skulptGlobal;
    // Python's jseval() would now run inside this module and see the other scripts.
    delete Sk.builtins.jseval;
    Sk.configure({
        __future__: Sk.python3,
        output: function (text) {
            // Skulpt sends print() in pieces; log whole lines.
            var lines = (output + text).split("\n");
            output = lines.pop();
            lines.forEach(function (line) { print(line); });
        },
        read: function (name) {
            if (/(^|\/)overte\.py$/.test(name)) {
                return librarySource;
            }
            if (Sk.builtinFiles && Sk.builtinFiles.files[name] !== undefined) {
                return Sk.builtinFiles.files[name];
            }
            // The script's own .py files. Skulpt asks for "./name.py" or "src/lib/name.py".
            if (/\.py$/.test(name) && instances[loading]) {
                var source = instances[loading].functions.read_module(name.replace(/^(\.\/|src\/lib\/)/, ""));
                if (source !== null) {
                    return source;
                }
            }
            throw new Error("File not found: '" + name + "'");
        }
    });
    // Two Python built-ins connect overte.py to JavaScript.
    Sk.builtins._overte_instance = new Sk.builtin.func(function () {
        return toPython(loading);
    });
    Sk.builtins._overte_call = new Sk.builtin.func(function (id, name) {
        var instance = instances[Sk.ffi.remapToJs(id)];
        var functionName = Sk.ffi.remapToJs(name);
        if (functionName === "register") {
            instance.handler = arguments[2];   // the Python function itself, not converted
            return Sk.builtin.none.none$;
        }
        var args = Array.prototype.slice.call(arguments, 2).map(function (arg) {
            return Sk.ffi.remapToJs(arg);
        });
        try {
            return toPython(instance.functions[functionName].apply(null, args));
        } catch (e) {
            throw new Sk.builtin.RuntimeError(functionName + ": " + e.toString());
        }
    });
    ready = true;
}

// Runs a script on Skulpt and returns its bridge instance.
function start(source, url, entityID) {
    var id = ++nextInstance;
    var instance = new bridge.Instance(entityID, url, function (event, argument, extra) {
        if (instance.handler) {
            // Imports made by a handler must see this script's own modules.
            var modules = Sk.sysmodules;
            var previous = loading;
            Sk.sysmodules = instance.modules;
            loading = id;
            try {
                Sk.misceval.callsimArray(instance.handler,
                    [toPython(event), toPython(argument), toPython(extra)]);
            } catch (e) {
                print("python.js: " + e.toString());
            }
            Sk.sysmodules = modules;
            loading = previous;
        }
    });
    instance.onClose = function () {
        delete instances[id];
    };
    instances[id] = instance;
    configure();
    bridge.download(LIBRARY_URL, function (library) {
        librarySource = library;
        // The script may have been stopped while we were downloading.
        if (instance.closed) {
            return;
        }
        loading = id;
        try {
            // This clears sys.modules, so every script gets its own copy of "overte".
            Sk.importMainWithBody("<stdin>", false, source, false);
        } catch (e) {
            print("python.js: " + e.toString());
        }
        instance.modules = Sk.sysmodules;
        instance.dispatch("load");
    });
    return instance;
}

// Runs the script on CPython if Interface allows it for this file; returns null otherwise.
function startNative(url) {
    var id = 0;
    var instance = new bridge.Instance(null, url, function (event, argument, extra) {
        if (id) {
            var error = NativeScripting.dispatch(id, JSON.stringify(
                [event, argument === undefined ? null : argument, extra === undefined ? null : extra]));
            if (error) {
                print("python.js: " + error);
            }
        }
    });
    id = NativeScripting.createPython(bridge.invoker(instance));
    if (!id) {
        return null;
    }
    instance.onClose = function () {
        NativeScripting.close(id);
        id = 0;
    };
    print("python.js: running on native CPython");
    bridge.download(LIBRARY_URL, function (library) {
        if (!instance.closed) {
            var error = NativeScripting.loadPython(id, library);
            if (error) {
                print("python.js: " + error);
            }
            instance.dispatch("load");
        }
    });
    return instance;
}

// Interface uses these two when it is given a .py file directly.
function entitySource(source, url) {
    return bridge.entityClass(function (entityID) {
        return start(source, url, entityID);
    });
}

function runSource(source, url) {
    bridge.clientScript(function () {
        return startNative(url) || start(source, url, null);
    });
}

// For JavaScript wrapper scripts.
function entityUrl(url) {
    return bridge.entityClass(function (entityID) {
        var pending = { closed: false, instance: null };
        bridge.download(url, function (source) {
            if (!pending.closed) {
                pending.instance = start(source, url, entityID);
            }
        });
        return bridge.deferred(pending);
    });
}

module.exports = { entityUrl: entityUrl, entitySource: entitySource, runSource: runSource };
