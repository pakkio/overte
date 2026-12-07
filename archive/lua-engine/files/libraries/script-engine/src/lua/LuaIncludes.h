//
//  LuaIncludes.h
//  libraries/script-engine/src/lua
//
//  Copyright 2026 Overte e.V.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//  SPDX-License-Identifier: Apache-2.0
//

#ifndef hifi_LuaIncludes_h
#define hifi_LuaIncludes_h

// The Conan build compiles Lua as C++ (lua:compile_as_cpp), so its symbols use C++ linkage and
// lua_error() unwinds with an exception. A system Lua (OVERTE_USE_SYSTEM_LIBS) is plain C.
#ifdef OVERTE_LUA_IS_C
extern "C" {
#endif
#include <lua.h>
#include <lauxlib.h>
#include <lualib.h>
#ifdef OVERTE_LUA_IS_C
}
#endif

#endif  // hifi_LuaIncludes_h
