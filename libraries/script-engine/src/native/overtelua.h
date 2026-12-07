//
//  overtelua.h
//  libraries/script-engine/src/native
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#ifndef overte_overtelua_h
#define overte_overtelua_h

#include <stddef.h>

#include <lua.h>

#ifdef __cplusplus
extern "C" {
#endif

// The string and table libraries with calls to overteLuaTick in their loops.
int overte_luaopen_string(lua_State* L);
int overte_luaopen_table(lua_State* L);

// "work" is roughly the number of loop steps done. Raises a Lua error once the time is up.
void overteLuaTick(lua_State* L, size_t work);

#ifdef __cplusplus
}
#endif

#endif // overte_overtelua_h
