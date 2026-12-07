//
//  entry.js -> scripts/modules/lua.js
//
//  Runs Lua 5.3 inside Overte's JavaScript engine using Fengari.
//
//  Usage from any Overte script:
//      var Lua = Script.require("/~/modules/lua.js");   // or a relative path
//      Lua.run('print("hello from " .. _VERSION)');
//      Lua.runUrl(Script.resolvePath("myScript.lua"));
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

"use strict";

var fengari = require("fengari");
var interop = require("fengari-interop");

var lua = fengari.lua;
var lauxlib = fengari.lauxlib;
var lualib = fengari.lualib;
var to_luastring = fengari.to_luastring;
var to_jsstring = fengari.to_jsstring;

// Lua side of the bridge, run once per state.
var PRELUDE = [
    'local js = require "js"',
    'local G = js.global',
    'local Object, Array = G.Object, G.Array',
    '',
    '-- Overte APIs (Entities, MyAvatar, Vec3, Script, ...) read straight from the JS global object.',
    'setmetatable(_G, { __index = function(_, k)',
    '    local v = G[k]',
    '    if v ~= nil then return v end',
    'end })',
    '',
    'local function isarray(t)',
    '    local n = #t',
    '    if n == 0 then return false end',
    '    local count = 0',
    '    for _ in pairs(t) do count = count + 1 end',
    '    return count == n',
    'end',
    '',
    '-- Deep-convert a Lua table to a plain JS object/array, so Overte receives real',
    '-- objects (e.g. entity properties) instead of an opaque Lua wrapper.',
    'local function obj(v)',
    '    if type(v) ~= "table" then return v end',
    '    local o',
    '    if isarray(v) then',
    '        o = js.new(Array)',
    '        for i = 1, #v do o[i - 1] = obj(v[i]) end',
    '    else',
    '        o = js.new(Object)',
    '        for k, x in pairs(v) do o[tostring(k)] = obj(x) end',
    '    end',
    '    return o',
    'end',
    '',
    'local out = G.print or G.console.log',
    'print = function(...)',
    '    local parts = {}',
    '    for i = 1, select("#", ...) do parts[i] = tostring((select(i, ...))) end',
    '    out(G, table.concat(parts, "\\t"))',
    'end',
    '',
    '_G.js = js',
    '_G.obj = obj',
    '_G.jsnull = js.null'
].join("\n");

function check(L, status, what) {
    if (status !== lua.LUA_OK) {
        var msg = lua.lua_tojsstring(L, -1);
        lua.lua_pop(L, 1);
        throw new Error("[Lua] " + what + ": " + msg);
    }
}

function traceback(L) {
    var msg = lua.lua_tostring(L, 1);
    if (msg === null && !lua.lua_isnoneornil(L, 1)) {
        msg = to_luastring("(error object is a " + to_jsstring(lauxlib.luaL_typename(L, 1)) + " value)");
    }
    lauxlib.luaL_traceback(L, L, msg, 1);
    return 1;
}

// Loads and calls the chunk; returns all results converted to JS.
function exec(L, source, chunkName) {
    var base = lua.lua_gettop(L);
    lua.lua_pushcfunction(L, traceback);
    check(L, lauxlib.luaL_loadbuffer(L, to_luastring(source), null, to_luastring("=" + chunkName)),
          "syntax error in " + chunkName);
    check(L, lua.lua_pcall(L, 0, lua.LUA_MULTRET, base + 1), "runtime error in " + chunkName);
    var results = [];
    for (var i = base + 2; i <= lua.lua_gettop(L); i++) {
        results.push(interop.tojs(L, i));
    }
    lua.lua_settop(L, base);
    return results;
}

function fetchText(url) {
    var req = new XMLHttpRequest();
    req.open("GET", url, false);   // synchronous; supported by Overte's XMLHttpRequest
    req.send();
    if (req.status !== 200 && req.status !== 0) {
        throw new Error("[Lua] could not load " + url + " (HTTP " + req.status + ")");
    }
    return req.responseText;
}

function newState() {
    var L = lauxlib.luaL_newstate();
    lualib.luaL_openlibs(L);
    lauxlib.luaL_requiref(L, to_luastring("js"), interop.luaopen_js, 0);
    lua.lua_pop(L, 1);
    exec(L, PRELUDE, "lua.js prelude");

    var state = {
        // Runs Lua source; returns the chunk's first result (converted to JS).
        run: function (source, chunkName) {
            return exec(L, source, chunkName || "lua")[0];
        },
        // Same, returning every result as an array.
        runAll: function (source, chunkName) {
            return exec(L, source, chunkName || "lua");
        },
        // Loads Lua source from an http(s):// or file:// URL and runs it.
        runUrl: function (url) {
            return exec(L, fetchText(url), String(url).replace(/^.*\//, ""))[0];
        },
        // Reads a Lua global as a JS value (Lua functions become callable JS functions).
        get: function (name) {
            lua.lua_getglobal(L, to_luastring(name));
            var v = interop.tojs(L, -1);
            lua.lua_pop(L, 1);
            return v;
        },
        // Sets a Lua global from a JS value.
        set: function (name, value) {
            interop.push(L, value);
            lua.lua_setglobal(L, to_luastring(name));
        },
        // Runs a Lua chunk that returns a table of handlers (preload, unload,
        // clickDownOnEntity, ...) and returns them as a plain JS object, ready to be
        // the instance of an Overte entity script.
        entity: function (source, chunkName) {
            state.set("__entitySource", source);
            state.set("__entityName", "=" + (chunkName || "entity.lua"));
            return exec(L, [
                "local src, name = __entitySource, __entityName",
                "__entitySource, __entityName = nil, nil",
                "local handlers = assert(load(src, name))()",
                "assert(type(handlers) == 'table', name:sub(2) .. ' must return a table of handlers')",
                "return obj(handlers)"
            ].join("\n"), "entity loader")[0];
        },
        // Same as entity(), loading the Lua source from a URL.
        entityUrl: function (url) {
            return state.entity(fetchText(url), String(url).replace(/^.*\//, ""));
        },
        close: function () {
            lua.lua_close(L);
        }
    };
    return state;
}

// One shared state for simple use; call newState() for an isolated one.
var shared = null;
function sharedState() {
    return shared || (shared = newState());
}

module.exports = {
    VERSION: fengari.FENGARI_RELEASE + " (" + lua.LUA_RELEASE + ")",
    newState: newState,
    run: function (source, chunkName) { return sharedState().run(source, chunkName); },
    runUrl: function (url) { return sharedState().runUrl(url); },
    get: function (name) { return sharedState().get(name); },
    set: function (name, value) { return sharedState().set(name, value); }
};
