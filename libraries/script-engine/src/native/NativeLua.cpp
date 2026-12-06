//
//  NativeLua.cpp
//  libraries/script-engine/src/native
//
//  Sandboxed Lua 5.4. Entity scripts come from the worlds people visit, so the state has no
//  file, process or debug libraries, cannot load bytecode, and has a memory limit.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#include "NativeVM.h"

#include <cmath>
#include <cstdlib>
#include <cstring>

#include <lua.hpp>

#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>

namespace {

const size_t MEMORY_LIMIT = 256 * 1024 * 1024;
const int MAX_DEPTH = 16;
const double MAX_EXACT_INTEGER = 9007199254740992.0;

// Runs once in every new state, before overte.lua. Its argument is the C function "invoke".
const char* PRELUDE = R"LUA(
local invoke = ...
local raw_load = load

-- Text chunks only: crafted bytecode can break out of the sandbox.
function load(chunk, name, mode, env)
    if env == nil then
        return raw_load(chunk, name, "t")
    end
    return raw_load(chunk, name, "t", env)
end
dofile, loadfile, string.dump = nil, nil, nil

-- "require" only reads .lua files from the folder of the running script.
package = { loaded = {} }
function require(name)
    if package.loaded[name] ~= nil then
        return package.loaded[name]
    end
    local source = invoke("read_module", (name:gsub("%.", "/")) .. ".lua")
    if not source then
        error("module not found: " .. name, 2)
    end
    local chunk = assert(raw_load(source, "@" .. name .. ".lua", "t"))
    local result = chunk(name)
    if result == nil then
        result = true
    end
    package.loaded[name] = result
    return result
end

_overte = setmetatable({}, {
    __index = function(_, name)
        return function(...) return invoke(name, ...) end
    end
})
)LUA";

QJsonValue toJson(lua_State* L, int index, int depth) {
    index = lua_absindex(L, index);
    switch (lua_type(L, index)) {
        case LUA_TBOOLEAN:
            return QJsonValue(lua_toboolean(L, index) != 0);
        case LUA_TNUMBER:
            return QJsonValue(static_cast<double>(lua_tonumber(L, index)));
        case LUA_TSTRING: {
            size_t length = 0;
            const char* text = lua_tolstring(L, index, &length);
            return QJsonValue(QString::fromUtf8(text, static_cast<int>(length)));
        }
        case LUA_TTABLE:
            break;
        default:
            return QJsonValue();
    }
    if (depth > MAX_DEPTH || !lua_checkstack(L, 4)) {
        return QJsonValue();
    }
    QJsonObject object;
    lua_pushnil(L);
    while (lua_next(L, index) != 0) {
        // Convert a copy of the key: converting the original would confuse lua_next.
        lua_pushvalue(L, -2);
        const char* key = lua_tostring(L, -1);
        const QString name = key ? QString::fromUtf8(key) : QString();
        lua_pop(L, 1);
        if (key) {
            object.insert(name, toJson(L, -1, depth + 1));
        }
        lua_pop(L, 1);
    }
    // Tables with the keys 1..n become arrays.
    QJsonArray array;
    for (int i = 1; i <= object.size(); i++) {
        const auto found = object.constFind(QString::number(i));
        if (found == object.constEnd()) {
            return object;
        }
        array.append(found.value());
    }
    return object.isEmpty() ? QJsonValue(object) : QJsonValue(array);
}

void pushJson(lua_State* L, const QJsonValue& value, int depth) {
    if (depth > MAX_DEPTH || !lua_checkstack(L, 4)) {
        lua_pushnil(L);
        return;
    }
    switch (value.type()) {
        case QJsonValue::Bool:
            lua_pushboolean(L, value.toBool());
            break;
        case QJsonValue::Double: {
            const double number = value.toDouble();
            if (std::floor(number) == number && std::fabs(number) < MAX_EXACT_INTEGER) {
                lua_pushinteger(L, static_cast<lua_Integer>(number));
            } else {
                lua_pushnumber(L, number);
            }
            break;
        }
        case QJsonValue::String: {
            const QByteArray text = value.toString().toUtf8();
            lua_pushlstring(L, text.constData(), text.size());
            break;
        }
        case QJsonValue::Array: {
            const QJsonArray array = value.toArray();
            lua_newtable(L);
            for (int i = 0; i < array.size(); i++) {
                pushJson(L, array.at(i), depth + 1);
                lua_rawseti(L, -2, i + 1);
            }
            break;
        }
        case QJsonValue::Object: {
            const QJsonObject object = value.toObject();
            lua_newtable(L);
            for (auto it = object.constBegin(); it != object.constEnd(); ++it) {
                const QByteArray key = it.key().toUtf8();
                lua_pushlstring(L, key.constData(), key.size());
                pushJson(L, it.value(), depth + 1);
                lua_rawset(L, -3);
            }
            break;
        }
        default:
            lua_pushnil(L);
    }
}

class NativeLua : public NativeVM {
public:
    explicit NativeLua(Invoke invoke) : _invoke(std::move(invoke)) {}

    ~NativeLua() override {
        if (_state) {
            lua_close(_state);
        }
    }

    std::string load(const std::string& library, const std::string& source, const std::string& name) override {
        _state = lua_newstate(allocate, this);
        if (!_state) {
            return "could not create the Lua state";
        }
        const luaL_Reg libraries[] = {
            { LUA_GNAME, luaopen_base }, { LUA_COLIBNAME, luaopen_coroutine }, { LUA_TABLIBNAME, luaopen_table },
            { LUA_STRLIBNAME, luaopen_string }, { LUA_MATHLIBNAME, luaopen_math }, { LUA_UTF8LIBNAME, luaopen_utf8 }
        };
        for (const auto& entry : libraries) {
            luaL_requiref(_state, entry.name, entry.func, 1);
            lua_pop(_state, 1);
        }

        if (luaL_loadbufferx(_state, PRELUDE, strlen(PRELUDE), "@prelude", "t") != LUA_OK) {
            return popError();
        }
        lua_pushlightuserdata(_state, this);
        lua_pushcclosure(_state, invokeFromLua, 1);
        if (lua_pcall(_state, 1, 0, 0) != LUA_OK) {
            return popError();
        }

        std::string error = run(library, "overte.lua", 0);
        if (!error.empty()) {
            return error;
        }
        // Keep overte._dispatch at hand, so that events do not have to be compiled each time.
        error = run("return require('overte')._dispatch", "dispatch", 1);
        if (!error.empty()) {
            return error;
        }
        _dispatch = luaL_ref(_state, LUA_REGISTRYINDEX);
        return run(source, name, 0);
    }

    std::string dispatch(const std::string& arguments) override {
        if (!_state || _dispatch == LUA_NOREF) {
            return std::string();
        }
        const QJsonArray array = QJsonDocument::fromJson(QByteArray::fromStdString(arguments)).array();
        lua_rawgeti(_state, LUA_REGISTRYINDEX, _dispatch);
        for (const auto& value : array) {
            pushJson(_state, value, 0);
        }
        return lua_pcall(_state, array.size(), 0, 0) == LUA_OK ? std::string() : popError();
    }

private:
    static void* allocate(void* userData, void* pointer, size_t oldSize, size_t newSize) {
        auto self = static_cast<NativeLua*>(userData);
        const size_t previous = pointer ? oldSize : 0;
        if (newSize == 0) {
            self->_used -= previous;
            std::free(pointer);
            return nullptr;
        }
        if (newSize > previous && self->_used - previous + newSize > MEMORY_LIMIT) {
            return nullptr;
        }
        void* result = std::realloc(pointer, newSize);
        if (result) {
            self->_used = self->_used - previous + newSize;
        }
        return result;
    }

    static int invokeFromLua(lua_State* L) {
        auto self = static_cast<NativeLua*>(lua_touserdata(L, lua_upvalueindex(1)));
        const char* name = luaL_checkstring(L, 1);
        bool failed = false;
        // lua_error does not unwind C++ objects, so they all live inside this block.
        {
            QJsonArray arguments;
            for (int i = 2; i <= lua_gettop(L); i++) {
                arguments.append(toJson(L, i, 0));
            }
            const std::string reply = self->_invoke(
                name, QJsonDocument(arguments).toJson(QJsonDocument::Compact).toStdString());
            const QJsonObject result = QJsonDocument::fromJson(QByteArray::fromStdString(reply)).object();
            if (result.contains("e")) {
                failed = true;
                const QByteArray message = result.value("e").toString().toUtf8();
                lua_pushlstring(L, message.constData(), message.size());
            } else {
                pushJson(L, result.value("r"), 0);
            }
        }
        return failed ? lua_error(L) : 1;
    }

    std::string run(const std::string& source, const std::string& name, int results) {
        const std::string chunkName = "@" + name;
        if (luaL_loadbufferx(_state, source.data(), source.size(), chunkName.c_str(), "t") != LUA_OK ||
                lua_pcall(_state, 0, results, 0) != LUA_OK) {
            return popError();
        }
        return std::string();
    }

    std::string popError() {
        const char* message = lua_tostring(_state, -1);
        const std::string result = message ? message : "unknown Lua error";
        lua_pop(_state, 1);
        return result;
    }

    Invoke _invoke;
    lua_State* _state { nullptr };
    int _dispatch { LUA_NOREF };
    size_t _used { 0 };
};

}

std::unique_ptr<NativeVM> createNativeLua(NativeVM::Invoke invoke) {
    return std::make_unique<NativeLua>(std::move(invoke));
}
