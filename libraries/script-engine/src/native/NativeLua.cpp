//
//  NativeLua.cpp
//  libraries/script-engine/src/native
//
//  Sandboxed Lua 5.4. Entity scripts come from the worlds people visit, so the state has no
//  file, process or debug libraries, cannot load bytecode, and has memory and time limits.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#include "NativeVM.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

#include <lua.hpp>

#include "overtelua.h"

#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>

namespace {

const size_t MEMORY_LIMIT = 256 * 1024 * 1024;
const int MAX_DEPTH = 16;
const int HOOK_INSTRUCTIONS = 1000;
const size_t TICK_WORK = 65536;
const std::chrono::milliseconds STOPPING_TIME_LIMIT { 1000 };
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

-- The time limit is a debug hook, and Lua switches hooks off inside finalizers, inside the
-- message handler of an error raised by a hook, and when closing a coroutine that such an
-- error killed. Remove those ways of running code.
local raw_setmetatable, raw_rawget, raw_type, raw_error, raw_pcall = setmetatable, rawget, type, error, pcall
local create, resume = coroutine.create, coroutine.resume

function setmetatable(object, metatable)
    if raw_type(metatable) == "table" and raw_rawget(metatable, "__gc") ~= nil then
        raw_error("__gc is not allowed", 2)
    end
    return raw_setmetatable(object, metatable)
end

local function handled(handler, ok, ...)
    if ok then
        return true, ...
    end
    return false, (handler((...)))
end
function xpcall(f, handler, ...)
    return handled(handler, raw_pcall(f, ...))
end

local function unwrap(ok, ...)
    if not ok then
        raw_error((...), 0)
    end
    return ...
end
function coroutine.wrap(f)
    local thread = create(f)
    return function(...) return unwrap(resume(thread, ...)) end
end
coroutine.close = nil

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
    // The hook does not run inside C functions, so the library loops call this.
    static void tick(lua_State* L, size_t work) {
        thread_local size_t done = 0;
        done += work;
        if (done >= TICK_WORK) {
            done = 0;
            checkTime(L, nullptr);
        }
    }

    NativeLua(Invoke invoke, std::function<bool()> isStopping, std::chrono::milliseconds timeLimit) :
        _invoke(std::move(invoke)), _isStopping(std::move(isStopping)), _timeLimit(timeLimit) {}

    ~NativeLua() override {
        if (_state) {
            lua_close(_state);
        }
    }

    std::string load(const std::string& library, const std::string& source, const std::string& name) override {
        if (_state) {
            return "the Lua script is already loaded";
        }
        _state = lua_newstate(allocate, this);
        if (!_state) {
            return "could not create the Lua state";
        }
        *static_cast<NativeLua**>(lua_getextraspace(_state)) = this;
        // New coroutines inherit the hook.
        lua_sethook(_state, checkTime, LUA_MASKCOUNT | LUA_MASKCALL, HOOK_INSTRUCTIONS);

        const Chunks chunks { this, library, source, "@" + name };
        return protectedCall(loadChunks, &chunks);
    }

    std::string dispatch(const std::string& arguments) override {
        if (!_state || _dispatch == LUA_NOREF || _timedOut) {
            return std::string();
        }
        const Event event { this, QJsonDocument::fromJson(QByteArray::fromStdString(arguments)).array() };
        return protectedCall(callDispatch, &event);
    }

private:
    using Clock = std::chrono::steady_clock;

    struct Chunks {
        NativeLua* self;
        const std::string& library;
        const std::string& source;
        const std::string name;
    };

    struct Event {
        NativeLua* self;
        const QJsonArray arguments;
    };

    // Every use of the state that can allocate goes through here: outside of a protected
    // call, running out of memory aborts the whole program.
    std::string protectedCall(lua_CFunction function, const void* data) {
        if (_depth++ == 0) {
            _start = Clock::now();
        }
        // Neither of these two pushes allocates.
        lua_pushcfunction(_state, function);
        lua_pushlightuserdata(_state, const_cast<void*>(data));
        const std::string error = lua_pcall(_state, 1, 0, 0) == LUA_OK ? std::string() : popError();
        _depth--;
        return error;
    }

    // Lua errors skip C++ destructors, so these functions own no C++ objects.
    static void run(lua_State* L, const char* source, size_t size, const char* name, int results) {
        if (luaL_loadbufferx(L, source, size, name, "t") != LUA_OK) {
            lua_error(L);
        }
        lua_call(L, 0, results);
    }

    static int loadChunks(lua_State* L) {
        const auto chunks = static_cast<const Chunks*>(lua_touserdata(L, 1));
        const luaL_Reg libraries[] = {
            { LUA_GNAME, luaopen_base }, { LUA_COLIBNAME, luaopen_coroutine }, { LUA_TABLIBNAME, overte_luaopen_table },
            { LUA_STRLIBNAME, overte_luaopen_string }, { LUA_MATHLIBNAME, luaopen_math }, { LUA_UTF8LIBNAME, luaopen_utf8 }
        };
        for (const auto& entry : libraries) {
            luaL_requiref(L, entry.name, entry.func, 1);
            lua_pop(L, 1);
        }

        if (luaL_loadbufferx(L, PRELUDE, strlen(PRELUDE), "@prelude", "t") != LUA_OK) {
            return lua_error(L);
        }
        lua_pushlightuserdata(L, chunks->self);
        lua_pushcclosure(L, invokeFromLua, 1);
        lua_call(L, 1, 0);

        run(L, chunks->library.data(), chunks->library.size(), "@overte.lua", 0);
        // Keep overte._dispatch at hand, so that events do not have to be compiled each time.
        const char* getDispatch = "return require('overte')._dispatch";
        run(L, getDispatch, strlen(getDispatch), "@dispatch", 1);
        chunks->self->_dispatch = luaL_ref(L, LUA_REGISTRYINDEX);
        run(L, chunks->source.data(), chunks->source.size(), chunks->name.c_str(), 0);
        return 0;
    }

    static int callDispatch(lua_State* L) {
        const auto event = static_cast<const Event*>(lua_touserdata(L, 1));
        lua_rawgeti(L, LUA_REGISTRYINDEX, event->self->_dispatch);
        const int size = event->arguments.size();
        luaL_checkstack(L, size, "too many event arguments");
        for (int i = 0; i < size; i++) {
            pushJson(L, event->arguments.at(i), 0);
        }
        lua_call(L, size, 0);
        return 0;
    }

    static void checkTime(lua_State* L, lua_Debug*) {
        NativeLua* self = *static_cast<NativeLua**>(lua_getextraspace(L));
        const auto limit = self->_isStopping && self->_isStopping() ?
            std::min(self->_timeLimit, STOPPING_TIME_LIMIT) : self->_timeLimit;
        if (!self->_timedOut && Clock::now() - self->_start < limit) {
            return;
        }
        self->_timedOut = true;
        // From now on fail at every instruction, so that pcall cannot keep the script running.
        lua_sethook(L, checkTime, LUA_MASKCOUNT | LUA_MASKCALL, 1);
        luaL_error(L, "the script ran for too long and was stopped");
    }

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
            // Time spent waiting for the bridge does not count against the time limit.
            const auto before = Clock::now();
            const std::string reply = self->_invoke(
                name, QJsonDocument(arguments).toJson(QJsonDocument::Compact).toStdString());
            self->_start += Clock::now() - before;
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

    std::string popError() {
        // Converting a number here would allocate outside of a protected call.
        const char* message = lua_type(_state, -1) == LUA_TSTRING ? lua_tostring(_state, -1) : nullptr;
        const std::string result = message ? message : "unknown Lua error";
        lua_pop(_state, 1);
        return result;
    }

    Invoke _invoke;
    std::function<bool()> _isStopping;
    const std::chrono::milliseconds _timeLimit;
    Clock::time_point _start;
    int _depth { 0 };
    bool _timedOut { false };
    lua_State* _state { nullptr };
    int _dispatch { LUA_NOREF };
    size_t _used { 0 };
};

}

extern "C" void overteLuaTick(lua_State* L, size_t work) {
    NativeLua::tick(L, work);
}

std::unique_ptr<NativeVM> createNativeLua(NativeVM::Invoke invoke, std::function<bool()> isStopping,
                                          std::chrono::milliseconds timeLimit) {
    return std::make_unique<NativeLua>(std::move(invoke), std::move(isStopping), timeLimit);
}
