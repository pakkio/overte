#
#  Copyright 2026 Overte e.V.
#
#  Distributed under the Apache License, Version 2.0.
#  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
#  SPDX-License-Identifier: Apache-2.0
#
# Links Lua 5.4. Conan builds it with lua:compile_as_cpp=True, so Lua errors unwind
# C++ frames with exceptions instead of longjmp; ScriptEngineLua relies on that.
macro(TARGET_LUA)
    if(OVERTE_USE_SYSTEM_LIBS)
        find_package(PkgConfig REQUIRED)
        pkg_check_modules(lua REQUIRED lua5.4)
        target_include_directories(${TARGET_NAME} SYSTEM PRIVATE ${lua_INCLUDE_DIRS})
        target_link_libraries(${TARGET_NAME} ${lua_LINK_LIBRARIES})
        # A system Lua is compiled as C: errors use longjmp across C++ frames.
        target_compile_definitions(${TARGET_NAME} PRIVATE OVERTE_LUA_IS_C=1)
    else()
        find_package(lua QUIET REQUIRED)
        target_link_libraries(${TARGET_NAME} lua::lua)
    endif()
endmacro()
