//
//  luaClicker.js
//
//  Entity script example: put this file's URL in an entity's "script" property.
//  The behaviour itself is written in clicker.lua, next to this file.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

(function () {
    var Lua = Script.require("../../modules/lua.js");
    // Each entity gets its own Lua state; returning an object from the constructor
    // makes the Lua handlers the entity script's methods.
    return Lua.newState().entityUrl(Script.resolvePath("clicker.lua"));
});
