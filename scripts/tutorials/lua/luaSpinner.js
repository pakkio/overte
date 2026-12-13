//
//  luaSpinner.js
//
//  Client script example: runs spinner.lua, which rezzes a box in front of you and spins it.
//  Run it from Edit > Running Scripts > Load script from URL/file.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

var Lua = Script.require("../../modules/lua.js");
print("Lua bridge: " + Lua.VERSION);
Lua.runUrl(Script.resolvePath("spinner.lua"));
