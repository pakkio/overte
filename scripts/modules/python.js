//
//  python.js
//
//  Tiny Python binding for entity scripts, built on Skulpt (Python 3 subset in JS).
//  Usage in a wrapper script:
//      (function () { return Script.require("../../modules/python.js").entityUrl(Script.resolvePath("toucher.py")); });
//
//  Python side:
//      import overte
//      @overte.on_touch
//      def touched(entity, who):
//          entity.say(who + " touched me! (touch #" + str(overte.count()) + ")")
//
//  Needs skulpt.min.js and skulpt-stdlib.js next to this file, in ./skulpt/.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

/* global Sk, Entities, Messages, MyAvatar, Script, JSON, Date */

var COOLDOWN_MS = 1000;
var CHAT_CHANNEL = "local";

var loaded = false;
function loadSkulpt() {
    if (loaded) {
        return;
    }
    Script.include(Script.resolvePath("skulpt/skulpt.min.js"));
    Script.include(Script.resolvePath("skulpt/skulpt-stdlib.js"));
    loaded = true;
}

// Native half of the "overte" Python module; the Python half below adds the sugar.
var state = { entityID: null, handler: null, touches: 0, lastTouch: 0 };

function say(text) {
    var props = Entities.getEntityProperties(state.entityID, ["name", "position"]);
    Messages.sendMessage("chat", JSON.stringify({
        action: "send_chat_message",
        channel: CHAT_CHANNEL,
        displayName: props.name || "Toucher",
        message: text,
        position: props.position
    }));
}

function nativeModule() {
    var mod = {};
    mod.say = new Sk.builtin.func(function (text) {
        say(Sk.ffi.remapToJs(text));
        return Sk.builtin.none.none$;
    });
    mod.who = new Sk.builtin.func(function () {
        return Sk.ffi.remapToPy(MyAvatar.sessionDisplayName);
    });
    mod.count = new Sk.builtin.func(function () {
        return Sk.ffi.remapToPy(state.touches);
    });
    mod.register = new Sk.builtin.func(function (fn) {
        state.handler = fn;
        return Sk.builtin.none.none$;
    });
    return mod;
}

var OVERTE_PY = [
    "import _overte",
    "class Entity:",
    "    def say(self, text):",
    "        _overte.say(text)",
    "count = _overte.count",
    "def on_touch(fn):",
    "    _overte.register(lambda: fn(Entity(), _overte.who()))",
    "    return fn",
    ""
].join("\n");

function configure() {
    Sk.configure({
        output: function (text) { print(text); },
        read: function (name) {
            if (name === "src/lib/_overte.js") {
                return "var $builtinmodule = " + nativeModule.toString().replace(/^function nativeModule/, "function") +
                       ";";
            }
            if (name === "src/lib/overte.py") {
                return OVERTE_PY;
            }
            if (Sk.builtinFiles && Sk.builtinFiles.files[name] !== undefined) {
                return Sk.builtinFiles.files[name];
            }
            throw new Error("File not found: '" + name + "'");
        }
    });
}

function touched() {
    var now = Date.now();
    if (now - state.lastTouch < COOLDOWN_MS || !state.handler) {
        return;
    }
    state.lastTouch = now;
    state.touches++;
    Sk.misceval.callsimArray(state.handler, []);
}

function entityUrl(pythonUrl) {
    function Entity() {}
    Entity.prototype = {
        preload: function (entityID) {
            var self = this;
            state.entityID = entityID;
            state.touches = 0;
            loadSkulpt();
            configure();
            var request = new XMLHttpRequest();
            request.onreadystatechange = function () {
                if (request.readyState !== 4) {
                    return;
                }
                if (request.status !== 200) {
                    print("python.js: could not load " + pythonUrl + " (" + request.status + ")");
                    return;
                }
                try {
                    Sk.importMainWithBody("<stdin>", false, request.responseText, true);
                } catch (e) {
                    print("python.js: " + e.toString());
                }
                self.ready = true;
            };
            request.open("GET", pythonUrl);
            request.send();
        },
        clickDownOnEntity: function () { touched(); },
        startNearTrigger: function () { touched(); },
        startFarTrigger: function () { touched(); }
    };
    return Entity;
}

module.exports = { entityUrl: entityUrl };
