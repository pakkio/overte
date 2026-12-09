//
//  lua.js
//
//  Lua binding for entity scripts, running on the Lua 5.4 built into Interface.
//  Usage in a wrapper script:
//      (function () { return Script.require("../../modules/lua.js").entityUrl(Script.resolvePath("toucher.lua")); });
//
//  Lua side:
//      local overte = require("overte")
//      local Toucher = overte.class(overte.Behaviour)
//      function Toucher:on_touch(who)
//          self.entity:say(who .. " touched me!")
//      end
//      overte.run(Toucher)
//
//  The classes (class, Vec3, Color, Entity, Behaviour, Timer) are in overte.lua, next to this file.
//  Every entity gets its own Lua state, so scripts do not share globals.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

/* global Script, NativeScripting, JSON */

var LIBRARY_URL = Script.require.resolve("./overte.lua", __filename);

var bridge = module.require("./bridge.js");

function report(error) {
    if (error) {
        print("lua.js: " + error);
    }
}

// A script that returns a table of handlers (preload, clickDownOnEntity, ...) is handed to overte._adopt.
// The wrapper adds no line breaks at the start, so the line numbers in error messages stay right.
function adoptable(source) {
    return "local __handlers = (function(...) " + source +
        "\nend)(); if type(__handlers) == 'table' then package.loaded.overte._adopt(__handlers) end";
}

// Runs a script in a new Lua state and returns its bridge instance.
function start(source, url, entityID) {
    var id = 0;
    var instance = new bridge.Instance(entityID, url, function (event, argument, extra) {
        if (id) {
            report(NativeScripting.dispatch(id, JSON.stringify(
                [event, argument === undefined ? null : argument, extra === undefined ? null : extra])));
        }
    });
    instance.onClose = function () {
        NativeScripting.close(id);
        id = 0;
    };
    bridge.download(LIBRARY_URL, function (library) {
        // The script may have been stopped while we were downloading.
        if (instance.closed) {
            return;
        }
        id = NativeScripting.createLua(bridge.invoker(instance));
        report(NativeScripting.loadLua(id, library, adoptable(source), url.split("/").pop()));
        instance.dispatch("load");
    });
    return instance;
}

// Interface uses these two when it is given a .lua file directly.
function entitySource(source, url) {
    return bridge.entityClass(function (entityID) {
        return start(source, url, entityID);
    });
}

function runSource(source, url) {
    bridge.clientScript(function (entityID) {
        return start(source, url, entityID);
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
