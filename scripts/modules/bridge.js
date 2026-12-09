//
//  bridge.js
//
//  The part shared by lua.js and python.js: the Overte functions their scripts can use,
//  and the life cycle of one entity script (events, timers, signal connections).
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

/* global Entities, Messages, MyAvatar, Script, JSON, Date, XMLHttpRequest */

var COOLDOWN_MS = 1000;
var CHAT_CHANNEL = "local";
var MIN_TIMER_MS = 50;
var FORBIDDEN = ["constructor", "prototype", "__proto__"];

var globalObject = (function () { return this; }).call(null);

function download(url, callback) {
    var request = new XMLHttpRequest();
    request.onreadystatechange = function () {
        if (request.readyState !== 4) {
            return;
        }
        // Local files report status 0, not 200.
        var local = request.status === 0 && /^file:/i.test(url) && request.responseText;
        if (request.status !== 200 && !local) {
            print("script bridge: could not load " + url + " (" + request.status + ")");
            return;
        }
        callback(request.responseText);
    };
    request.open("GET", url);
    request.send();
}

// Fetches a file and waits for it; returns null if it cannot be read.
function fetchNow(url) {
    var request = new XMLHttpRequest();
    request.open("GET", url, false);
    request.send();
    var local = request.status === 0 && /^file:/i.test(url) && request.responseText;
    return request.status === 200 || local ? request.responseText : null;
}

// Overte objects are not always plain JavaScript objects, so copy them before handing them over.
function plain(value) {
    if (value === undefined || value === null || typeof value === "function") {
        return null;
    }
    return JSON.parse(JSON.stringify(value));
}

// Objects with methods or signals cannot be copied: the script gets a reference to them instead.
function isLive(value) {
    if (value === null || typeof value !== "object" || Array.isArray(value)) {
        return false;
    }
    for (var name in value) {
        var member = value[name];
        if (typeof member === "function" || (member && typeof member.connect === "function")) {
            return true;
        }
    }
    return false;
}

// A result on its way to Lua or Python.
function wrap(value, instance) {
    if (Array.isArray(value)) {
        return value.map(function (item) { return wrap(item, instance); });
    }
    return isLive(value) ? instance.handle(value) : plain(value);
}

function checkName(name) {
    if (FORBIDDEN.indexOf(String(name)) !== -1) {
        throw new Error("not allowed: " + name);
    }
    return name;
}

// "Entities.findEntities" -> { owner: Entities, name: "findEntities" }
function resolve(path) {
    var parts = String(path).split(".");
    var owner = globalObject;
    for (var i = 0; i < parts.length; i++) {
        if (FORBIDDEN.indexOf(parts[i]) !== -1) {
            throw new Error("not allowed: " + path);
        }
        if (i < parts.length - 1) {
            owner = owner[parts[i]];
            if (owner === undefined || owner === null) {
                throw new Error("unknown API: " + path);
            }
        }
    }
    return { owner: owner, name: parts[parts.length - 1] };
}

// The arguments of a call. Lua cannot send a list with a nil in it: it arrives as an object, such as
// {"2": [...]} for f(nil, {...}). Calling the API with fewer arguments than the script wrote can crash
// Interface, so such a call fails with an error that names the missing argument.
function argumentList(args, label, instance) {
    if (Array.isArray(args)) {
        return revive(args, instance);
    }
    if (args === null || typeof args !== "object") {
        return [];
    }
    var list = [];
    var keys = Object.keys(args).map(Number).filter(function (key) { return key > 0; });
    var last = keys.length ? Math.max.apply(null, keys) : 0;
    for (var i = 1; i <= last; i++) {
        if (!(i in args)) {
            throw new Error(label + ": argument " + i + " is nil");
        }
        list.push(revive(args[i], instance));
    }
    return list;
}

// An argument on its way to JavaScript: markers become the callback or object they stand for.
function revive(value, instance) {
    if (value === null || typeof value !== "object") {
        return value;
    }
    if (typeof value.__callback__ === "string") {
        return instance.callback(value.__callback__);
    }
    if (typeof value.__object__ === "number") {
        return instance.objects[value.__object__];
    }
    var copy = Array.isArray(value) ? [] : {};
    Object.keys(value).forEach(function (name) {
        copy[name] = revive(value[name], instance);
    });
    return copy;
}

// "dispatch(event, argument, extra)" is provided by the language binding.
function Instance(entityID, scriptURL, dispatch) {
    var self = this;
    this.entityID = entityID;
    this.folder = String(scriptURL).replace(/[?#].*$/, "").replace(/[^\/]*$/, "");
    this.objects = {};
    this.nextObject = 0;
    this.onClose = null;
    this.timers = {};
    this.signals = [];
    this.update = null;
    this.lastTouch = 0;
    this.closed = false;
    this.dispatch = function (event, argument, extra) {
        // Callbacks that outlive the script are ignored.
        if (!self.closed || event === "unload") {
            dispatch(event, argument, extra);
        }
    };

    // The functions that the Lua and Python libraries call.
    this.functions = {
        self_id: function () {
            return self.entityID === null ? null : String(self.entityID);
        },
        who: function () {
            return MyAvatar.sessionDisplayName;
        },
        avatar_position: function () {
            return plain(MyAvatar.position);
        },
        log: function (text) {
            print(text);
        },
        say: function (id, text) {
            var props = Entities.getEntityProperties(id, ["name", "position"]);
            Messages.sendMessage("chat", JSON.stringify({
                action: "send_chat_message",
                channel: CHAT_CHANNEL,
                displayName: props.name || "Script",
                message: String(text),
                position: props.position
            }));
        },
        get: function (id, name) {
            return plain(Entities.getEntityProperties(id, [name])[name]);
        },
        set: function (id, properties) {
            Entities.editEntity(id, properties);
        },
        create: function (properties) {
            // Entities made by scripts are temporary unless the script asks otherwise.
            if (properties.lifetime === undefined) {
                properties.lifetime = 300;
            }
            return String(Entities.addEntity(properties));
        },
        remove: function (id) {
            Entities.deleteEntity(id);
        },
        start_timer: function (key, seconds, repeats) {
            var start = repeats ? Script.setInterval : Script.setTimeout;
            self.timers[key] = {
                repeats: repeats,
                handle: start.call(Script, function () {
                    if (!repeats) {
                        delete self.timers[key];
                    }
                    self.dispatch("timer", key);
                }, Math.max(MIN_TIMER_MS, seconds * 1000))
            };
        },
        stop_timer: function (key) {
            self.stopTimer(key);
        },
        want_update: function () {
            if (!self.update) {
                self.update = function (deltaTime) { self.dispatch("update", deltaTime); };
                Script.update.connect(self.update);
            }
        },
        // Another file of the same script, from its folder or below.
        read_module: function (path) {
            if (!self.folder || /\.\.|:|^[\\\/]/.test(path)) {
                return null;
            }
            return fetchNow(self.folder + path);
        },
        // The rest give access to the whole JavaScript API.
        api_call: function (path, args) {
            var target = resolve(path);
            // An empty Lua table arrives as an object, not an array.
            return wrap(target.owner[target.name].apply(target.owner,
                argumentList(args, path, self)), self);
        },
        api_get: function (path) {
            var target = resolve(path);
            return wrap(target.owner[target.name], self);
        },
        api_set: function (path, value) {
            var target = resolve(path);
            target.owner[target.name] = revive(value, self);
        },
        api_connect: function (path, key) {
            var target = resolve(path);
            self.connect(target.owner[target.name], key);
        },
        api_new: function (path, args) {
            var target = resolve(path);
            var Constructor = target.owner[target.name];
            var values = [null].concat(argumentList(args, path, self));
            return self.handle(new (Function.prototype.bind.apply(Constructor, values))());
        },
        api_object: function (path) {
            var target = resolve(path);
            return self.handle(target.owner[target.name]);
        },
        object_get: function (id, name) {
            var member = self.objects[id][checkName(name)];
            if (member && typeof member.connect === "function") {
                return { __signal__: true };
            }
            return typeof member === "function" ? { __method__: true } : wrap(member, self);
        },
        object_set: function (id, name, value) {
            self.objects[id][checkName(name)] = revive(value, self);
        },
        object_call: function (id, name, args) {
            var object = self.objects[id];
            return wrap(object[checkName(name)].apply(object,
                argumentList(args, name, self)), self);
        },
        object_connect: function (id, name, key) {
            self.connect(self.objects[id][checkName(name)], key);
        },
        object_release: function (id) {
            delete self.objects[id];
        }
    };
}

Instance.prototype = {
    handle: function (object) {
        if (object === undefined || object === null) {
            return null;
        }
        this.objects[++this.nextObject] = object;
        return { __object__: this.nextObject };
    },
    callback: function (key) {
        var self = this;
        return function () {
            self.dispatch("signal", key, Array.prototype.map.call(arguments, function (value) {
                return wrap(value, self);
            }));
        };
    },
    connect: function (signal, key) {
        var handler = this.callback(key);
        signal.connect(handler);
        this.signals.push({ signal: signal, handler: handler });
    },
    stopTimer: function (key) {
        var timer = this.timers[key];
        if (timer) {
            if (timer.repeats) {
                Script.clearInterval(timer.handle);
            } else {
                Script.clearTimeout(timer.handle);
            }
            delete this.timers[key];
        }
    },
    touch: function () {
        var now = Date.now();
        if (now - this.lastTouch >= COOLDOWN_MS) {
            this.lastTouch = now;
            this.dispatch("touch", MyAvatar.sessionDisplayName);
        }
    },
    close: function () {
        this.closed = true;
        this.dispatch("unload");
        Object.keys(this.timers).forEach(this.stopTimer, this);
        this.signals.forEach(function (connection) {
            connection.signal.disconnect(connection.handler);
        });
        this.signals = [];
        if (this.update) {
            Script.update.disconnect(this.update);
            this.update = null;
        }
        this.objects = {};
        if (this.onClose) {
            this.onClose();
        }
    }
};

// Builds the entity script object. "start(instance)" loads the language and runs the user's script.
// Interface runs "new" on the wrapper script, so the wrapper has to return an object: given the class
// itself, Interface would find no preload and no click handlers on it.
function entityClass(start) {
    function ScriptedEntity() {}

    function who(self, event) {
        if (self.instance) {
            self.instance.dispatch(event, MyAvatar.sessionDisplayName);
        }
    }

    ScriptedEntity.prototype = {
        preload: function (entityID) {
            this.instance = start(entityID);
        },
        unload: function () {
            if (this.instance) {
                this.instance.close();
            }
        },
        clickDownOnEntity: function () { this.instance.touch(); },
        startNearTrigger: function () { this.instance.touch(); },
        startFarTrigger: function () { this.instance.touch(); },
        clickReleaseOnEntity: function () { who(this, "release"); },
        enterEntity: function () { who(this, "enter"); },
        leaveEntity: function () { who(this, "leave"); },
        hoverEnterEntity: function () { who(this, "hover"); },
        hoverLeaveEntity: function () { who(this, "unhover"); },
        collisionWithEntity: function (myID, otherID) {
            if (this.instance) {
                this.instance.dispatch("collision", String(otherID));
            }
        }
    };
    return new ScriptedEntity();
}

// Stands in for the instance until the script has been downloaded.
function deferred(pending) {
    return {
        touch: function () {
            if (pending.instance) {
                pending.instance.touch();
            }
        },
        dispatch: function (event, argument) {
            if (pending.instance) {
                pending.instance.dispatch(event, argument);
            }
        },
        close: function () {
            pending.closed = true;
            if (pending.instance) {
                pending.instance.close();
            }
        }
    };
}

// A script that is not attached to an entity, like a JavaScript client script.
function clientScript(start) {
    var instance = start(null);
    Script.scriptEnding.connect(function () {
        instance.close();
    });
    return instance;
}

// The function that native code calls to reach this instance, in JSON both ways.
function invoker(instance) {
    return function (name, argumentsJSON) {
        try {
            var result = instance.functions[name].apply(null, JSON.parse(argumentsJSON));
            return JSON.stringify({ r: result === undefined ? null : result });
        } catch (e) {
            return JSON.stringify({ e: name + ": " + e.toString() });
        }
    };
}

module.exports = { invoker: invoker, Instance: Instance, entityClass: entityClass, clientScript: clientScript, deferred: deferred, download: download };
