//
//  LuaStateSwitch.h
//  libraries/script-engine/src/lua
//
//  Copyright 2026 Overte e.V.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//  SPDX-License-Identifier: Apache-2.0
//

#ifndef hifi_LuaStateSwitch_h
#define hifi_LuaStateSwitch_h

#include "ScriptEngineLua.h"

// Native functions can be called from a coroutine, whose lua_State differs from the engine's
// main state. Every lua_CFunction entry point creates one of these so the engine's helpers
// (which use ScriptEngineLua::luaState()) work on the calling thread's stack.
class LuaStateSwitch {
public:
    LuaStateSwitch(ScriptEngineLua* engine, lua_State* L) : _engine(engine), _previous(engine->_L) { engine->_L = L; }
    ~LuaStateSwitch() { _engine->_L = _previous; }
private:
    ScriptEngineLua* _engine;
    lua_State* _previous;
    Q_DISABLE_COPY(LuaStateSwitch)
};

#endif  // hifi_LuaStateSwitch_h
