//
//  ScriptEngineLua.cpp
//  libraries/script-engine/src/lua
//
//  Copyright 2026 Overte e.V.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//  SPDX-License-Identifier: Apache-2.0
//

#include "ScriptEngineLua.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDateTime>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QJsonValue>
#include <QtCore/QMetaEnum>
#include <QtCore/QRegularExpression>
#include <QtCore/QThread>
#include <QtCore/QUrl>

#include <cmath>

#include <QtGui/QColor>

#include <RegisteredMetaTypes.h>
#include <shared/QtHelpers.h>
#include "../ScriptEngineCast.h"
#include "../ScriptEngineLogging.h"
#include "../ScriptManager.h"
#include "../ScriptValueIterator.h"

#include "LuaStateSwitch.h"
#include "ScriptObjectLuaProxy.h"
#include "ScriptValueLua.h"

// Addresses used as unique registry keys / sentinels.
static char NULL_SENTINEL;
static char KEY_DATA_TABLE;
static char KEY_ARRAY_METATABLE;
static char KEY_ERROR_METATABLE;
static char KEY_ACCESSORS;

Q_DECLARE_METATYPE(ScriptValue);
Q_DECLARE_METATYPE(QVariantMap);

// ---------------------------------------------------------------------------------------------
// helpers

ScriptEngineLua* ScriptEngineLua::fromState(lua_State* L) {
    return *static_cast<ScriptEngineLua**>(lua_getextraspace(L));
}

bool ScriptEngineLua::isLuaScriptName(const QString& fileNameOrUrl) {
    QString path = fileNameOrUrl;
    int cut = path.indexOf(QRegularExpression("[?#]"));
    if (cut >= 0) {
        path.truncate(cut);
    }
    return path.endsWith(".lua", Qt::CaseInsensitive);
}

static int luaTracebackHandler(lua_State* L) {
    QByteArray message;
    if (lua_type(L, 1) == LUA_TSTRING) {
        message = lua_tostring(L, 1);
    } else if (lua_type(L, 1) == LUA_TTABLE && lua_getfield(L, 1, "message") == LUA_TSTRING) {
        message = lua_tostring(L, -1);
        lua_pop(L, 1);
    } else {
        message = luaL_tolstring(L, 1, nullptr);
        lua_pop(L, 1);
    }
    luaL_traceback(L, L, message.constData(), 1);
    return 1;
}

// Invokes a native ScriptEngine::FunctionSignature with a ScriptContext built from the Lua call.
static int nativeFunctionTrampoline(lua_State* L) {
    ScriptEngineLua* engine = ScriptEngineLua::fromState(L);
    bool failed = false;
    {
        LuaStateSwitch stateSwitch(engine, L);
        auto fun = reinterpret_cast<ScriptEngine::FunctionSignature>(lua_touserdata(L, lua_upvalueindex(1)));
        const int numArgs = lua_gettop(L);
        ScriptValueList args;
        args.reserve(numArgs);
        for (int i = 1; i <= numArgs; ++i) {
            args.append(ScriptValueLuaWrapper::fromStack(engine, i));
        }
        ScriptValue thisObject = engine->takeNativeThis();
        if (!thisObject.isValid()) {
            thisObject = engine->globalObject();
        }
        auto context = std::make_shared<ScriptContextLua>(engine, args, thisObject, engine->currentContextPointer());
        engine->pushContext(context);
        ScriptValue result;
        {
            ScriptContextGuard guard(context.get());
            result = fun(context.get(), engine);
        }
        engine->popContext();
        lua_settop(L, 0);
        if (engine->hasPendingThrow()) {
            engine->pushScriptValue(engine->takePendingThrow());
            failed = true;
        } else {
            engine->pushScriptValue(result);
        }
    }
    if (failed) {
        return lua_error(L);  // no C++ objects with destructors are alive here
    }
    return 1;
}

// __index / __newindex for tables that carry native getters/setters (registerGetterSetter).
static int accessorIndex(lua_State* L) {
    // upvalue 1: accessor table { name = { get = fn, set = fn } }
    if (lua_type(L, 2) == LUA_TSTRING && lua_getfield(L, lua_upvalueindex(1), lua_tostring(L, 2)) == LUA_TTABLE) {
        if (lua_getfield(L, -1, "get") == LUA_TFUNCTION) {
            lua_call(L, 0, 1);
            return 1;
        }
        lua_pop(L, 1);
    }
    lua_settop(L, 2);
    lua_rawget(L, 1);
    return 1;
}

static int accessorNewIndex(lua_State* L) {
    if (lua_type(L, 2) == LUA_TSTRING && lua_getfield(L, lua_upvalueindex(1), lua_tostring(L, 2)) == LUA_TTABLE) {
        if (lua_getfield(L, -1, "set") == LUA_TFUNCTION) {
            lua_pushvalue(L, 3);
            lua_call(L, 1, 0);
            return 0;
        }
        lua_pop(L, 1);
    }
    lua_settop(L, 3);
    lua_rawset(L, 1);
    return 0;
}

static int errorToString(lua_State* L) {
    lua_getfield(L, 1, "name");
    lua_getfield(L, 1, "message");
    lua_pushfstring(L, "%s: %s", luaL_optstring(L, -2, "Error"), luaL_optstring(L, -1, ""));
    return 1;
}

// ---------------------------------------------------------------------------------------------
// construction

ScriptEngineLua::ScriptEngineLua(ScriptManager* manager) : ScriptEngine(manager) {
    _L = luaL_newstate();
    Q_ASSERT(_L);
    *static_cast<ScriptEngineLua**>(lua_getextraspace(_L)) = this;

    LuaLock lock(_luaLock);
    openLibraries();
    installGlobals();
    registerSystemTypes();
    pinCustomTypes();
    ScriptObjectLuaProxy::registerMetatables(this);

    _contexts.append(std::make_shared<ScriptContextLua>(this, ScriptValueList(), ScriptValue(), nullptr, "(global)",
                                                        ScriptFunctionContext::ScriptFunction));
    installJson();
}

ScriptEngineLua::~ScriptEngineLua() {
    *_alive = false;
    disconnectSignalProxies();
    LuaLock lock(_luaLock);
    _nativeThis = ScriptValue();
    _pendingThrow = ScriptValue();
    _contexts.clear();
    {
        QMutexLocker locker(&_releaseQueueLock);
        _releaseQueue.clear();
    }
    lua_close(_L);
    _L = nullptr;
}

void ScriptEngineLua::openLibraries() {
    luaL_openlibs(_L);

    // Sandbox: scripts come from the network, so nothing that reaches the file system,
    // processes or native libraries, and no debug library (it can break the sandbox).
    lua_pushnil(_L);
    lua_setglobal(_L, "io");
    lua_pushnil(_L);
    lua_setglobal(_L, "dofile");
    lua_pushnil(_L);
    lua_setglobal(_L, "loadfile");

    lua_getglobal(_L, "os");
    for (const char* name : { "execute", "exit", "getenv", "remove", "rename", "tmpname", "setlocale" }) {
        lua_pushnil(_L);
        lua_setfield(_L, -2, name);
    }
    lua_pop(_L, 1);

    lua_getglobal(_L, "debug");
    lua_getfield(_L, -1, "traceback");
    lua_newtable(_L);
    lua_insert(_L, -2);
    lua_setfield(_L, -2, "traceback");  // debug = { traceback = debug.traceback }
    lua_setglobal(_L, "debug");
    lua_pop(_L, 1);

    // require only resolves package.preload; Lua files are loaded with Script.include.
    lua_getglobal(_L, "package");
    lua_pushnil(_L);
    lua_setfield(_L, -2, "loadlib");
    lua_pushstring(_L, "");
    lua_setfield(_L, -2, "path");
    lua_pushstring(_L, "");
    lua_setfield(_L, -2, "cpath");
    lua_getfield(_L, -1, "searchers");
    for (lua_Integer i = luaL_len(_L, -1); i >= 2; --i) {
        lua_pushnil(_L);
        lua_rawseti(_L, -2, i);
    }
    lua_pop(_L, 2);
}

void ScriptEngineLua::installGlobals() {
    lua_pushlightuserdata(_L, &NULL_SENTINEL);
    lua_setglobal(_L, "null");

    lua_newtable(_L);  // ScriptValue::data() side table, weak keys
    lua_newtable(_L);
    lua_pushstring(_L, "k");
    lua_setfield(_L, -2, "__mode");
    lua_setmetatable(_L, -2);
    lua_rawsetp(_L, LUA_REGISTRYINDEX, &KEY_DATA_TABLE);

    lua_newtable(_L);  // marks tables created as arrays (so an empty array stays an array)
    lua_pushstring(_L, "Array");
    lua_setfield(_L, -2, "__name");
    lua_rawsetp(_L, LUA_REGISTRYINDEX, &KEY_ARRAY_METATABLE);

    lua_newtable(_L);
    lua_pushstring(_L, "Error");
    lua_setfield(_L, -2, "__name");
    lua_pushcfunction(_L, errorToString);
    lua_setfield(_L, -2, "__tostring");
    lua_rawsetp(_L, LUA_REGISTRYINDEX, &KEY_ERROR_METATABLE);

    lua_newtable(_L);  // global getters/setters
    lua_rawsetp(_L, LUA_REGISTRYINDEX, &KEY_ACCESSORS);

    // The shared value converters (ScriptValueUtils.cpp) build vectors and colors with a prototype
    // stored in a global such as __hifi_vec3__, creating it with JavaScript when it is missing.
    // Defining them here in Lua keeps that JavaScript from ever running. A prototype marked with
    // __instance_metatable becomes the value's metatable (see ScriptValueLuaWrapper::setPrototype),
    // so v.red, v.r and v[1] all read v.x. Lua indices are 1-based.
    static const char* PROTOTYPES = R"LUA(
        local function aliases(map)
            return {
                defined = true,
                __instance_metatable = true,
                __index = function(t, k)
                    local real = map[k]
                    if real then return rawget(t, real) end
                end,
                __newindex = function(t, k, v)
                    rawset(t, map[k] or k, v)
                end,
            }
        end
        local xyz = { "x", "y", "z", r = "x", g = "y", b = "z", red = "x", green = "y", blue = "z" }
        local rgb = { "red", "green", "blue", r = "red", g = "green", b = "blue", x = "red", y = "green", z = "blue" }
        __hifi_vec2__ = aliases({ "x", "y", u = "x", v = "y" })
        __hifi_vec3__ = aliases(xyz)
        __hifi_u8vec3__ = aliases(xyz)
        __hifi_vec3_color__ = aliases(rgb)
        __hifi_u8vec3_color__ = aliases(rgb)
        __hifi_vec4_color__ = aliases({ "red", "green", "blue", "alpha", r = "red", g = "green", b = "blue", a = "alpha",
                                        x = "red", y = "green", z = "blue", w = "alpha" })
    )LUA";
    if (luaL_dostring(_L, PROTOTYPES) != LUA_OK) {
        qCWarning(scriptengine) << "ScriptEngineLua: prototype setup failed:" << lua_tostring(_L, -1);
        lua_pop(_L, 1);
    }
}

// ---------------------------------------------------------------------------------------------
// system types (same set as the V8 engine)

static ScriptValue StringListToScriptValue(ScriptEngine* engine, const QStringList& src) {
    ScriptValue dest = engine->newArray(src.length());
    for (int idx = 0; idx < src.length(); ++idx) {
        dest.setProperty(idx, engine->newValue(src.at(idx)));
    }
    return dest;
}

static bool StringListFromScriptValue(const ScriptValue& src, QStringList& dest) {
    if (!src.isArray()) return false;
    int len = src.property("length").toInteger();
    dest.clear();
    for (int idx = 0; idx < len; ++idx) {
        dest.append(src.property(idx).toString());
    }
    return true;
}

static ScriptValue VariantListToScriptValue(ScriptEngine* engine, const QVariantList& src) {
    ScriptValue dest = engine->newArray(src.length());
    for (int idx = 0; idx < src.length(); ++idx) {
        dest.setProperty(idx, engine->newVariant(src.at(idx)));
    }
    return dest;
}

static bool VariantListFromScriptValue(const ScriptValue& src, QVariantList& dest) {
    if (!src.isArray()) return false;
    int len = src.property("length").toInteger();
    dest.clear();
    for (int idx = 0; idx < len; ++idx) {
        dest.append(src.property(idx).toVariant());
    }
    return true;
}

template <typename Map>
static ScriptValue MapToScriptValue(ScriptEngine* engine, const Map& src) {
    ScriptValue dest = engine->newObject();
    for (auto iter = src.cbegin(); iter != src.cend(); ++iter) {
        dest.setProperty(iter.key(), engine->newVariant(iter.value()));
    }
    return dest;
}

template <typename Map>
static bool MapFromScriptValue(const ScriptValue& src, Map& dest) {
    dest.clear();
    ScriptValueIteratorPointer iter = src.newIterator();
    while (iter->hasNext()) {
        iter->next();
        dest.insert(iter->name(), iter->value().toVariant());
    }
    return true;
}

static ScriptValue JsonValueToScriptValue(ScriptEngine* engine, const QJsonValue& src) {
    return engine->newVariant(src.toVariant());
}

static bool JsonValueFromScriptValue(const ScriptValue& src, QJsonValue& dest) {
    dest = QJsonValue::fromVariant(src.toVariant());
    return true;
}

static ScriptValue JsonObjectToScriptValue(ScriptEngine* engine, const QJsonObject& src) {
    return MapToScriptValue(engine, src.toVariantMap());
}

static bool JsonObjectFromScriptValue(const ScriptValue& src, QJsonObject& dest) {
    QVariantMap map;
    MapFromScriptValue(src, map);
    dest = QJsonObject::fromVariantMap(map);
    return true;
}

static ScriptValue JsonArrayToScriptValue(ScriptEngine* engine, const QJsonArray& src) {
    return VariantListToScriptValue(engine, src.toVariantList());
}

static bool JsonArrayFromScriptValue(const ScriptValue& src, QJsonArray& dest) {
    QVariantList list;
    if (!VariantListFromScriptValue(src, list)) return false;
    dest = QJsonArray::fromVariantList(list);
    return true;
}

void ScriptEngineLua::registerSystemTypes() {
    scriptRegisterMetaType<QStringList, StringListToScriptValue, StringListFromScriptValue>(this);
    scriptRegisterMetaType<QVariantList, VariantListToScriptValue, VariantListFromScriptValue>(this);
    scriptRegisterMetaType<QVariantMap, MapToScriptValue<QVariantMap>, MapFromScriptValue<QVariantMap>>(this);
    scriptRegisterMetaType<QVariantHash, MapToScriptValue<QVariantHash>, MapFromScriptValue<QVariantHash>>(this);
    scriptRegisterMetaType<QJsonValue, JsonValueToScriptValue, JsonValueFromScriptValue>(this);
    scriptRegisterMetaType<QJsonObject, JsonObjectToScriptValue, JsonObjectFromScriptValue>(this);
    scriptRegisterMetaType<QJsonArray, JsonArrayToScriptValue, JsonArrayFromScriptValue>(this);
}

// The shared glm::vec3 and QByteArray converters are V8-specific (FastScriptValueUtils), so this
// engine installs its own and ignores later registrations for those types.
static ScriptValue luaVec3ToScriptValue(ScriptEngine* engine, const void* ptr) {
    const glm::vec3& vec3 = *static_cast<const glm::vec3*>(ptr);
    ScriptValue value = engine->newObject();
    value.setProperty("x", engine->newValue(static_cast<double>(vec3.x)));
    value.setProperty("y", engine->newValue(static_cast<double>(vec3.y)));
    value.setProperty("z", engine->newValue(static_cast<double>(vec3.z)));
    value.setPrototype(engine->globalObject().property("__hifi_vec3__"));
    return value;
}

static bool luaVec3FromScriptValue(const ScriptValue& object, QVariant& dest) {
    glm::vec3 vec3;
    if (object.isNumber()) {
        vec3 = glm::vec3(static_cast<float>(object.toNumber()));
    } else if (object.isString()) {
        QColor color(object.toString());
        if (!color.isValid()) {
            return false;
        }
        vec3 = glm::vec3(color.red(), color.green(), color.blue());
    } else if (object.isArray()) {
        if (object.property("length").toInt32() != 3) {
            return false;
        }
        vec3 = glm::vec3(object.property(0).toNumber(), object.property(1).toNumber(), object.property(2).toNumber());
    } else if (object.isObject()) {
        auto component = [&object](const char* a, const char* b, const char* c) -> float {
            for (const char* name : { a, b, c }) {
                ScriptValue value = object.property(name);
                if (value.isValid()) {
                    return static_cast<float>(value.toNumber());
                }
            }
            return 0.0f;
        };
        vec3 = glm::vec3(component("x", "r", "red"), component("y", "g", "green"), component("z", "b", "blue"));
    } else {
        return false;
    }
    dest = QVariant::fromValue(vec3);
    return true;
}

static ScriptValue luaByteArrayToScriptValue(ScriptEngine* engine, const void* ptr) {
    return engine->newArrayBuffer(*static_cast<const QByteArray*>(ptr));  // a Lua string holds raw bytes
}

static bool luaByteArrayFromScriptValue(const ScriptValue& object, QVariant& dest) {
    ScriptValueLuaWrapper* wrapper = ScriptValueLuaWrapper::unwrap(object);
    if (!wrapper) {
        return false;
    }
    ScriptEngineLua* engine = wrapper->luaEngine();
    LuaLock lock(engine->luaLock());
    wrapper->push();
    lua_State* L = engine->luaState();
    bool ok = lua_type(L, -1) == LUA_TSTRING;
    if (ok) {
        size_t length = 0;
        const char* bytes = lua_tolstring(L, -1, &length);
        dest = QVariant::fromValue(QByteArray(bytes, static_cast<int>(length)));
    }
    lua_pop(L, 1);
    return ok;
}

// JSON.stringify(value) and JSON.parse(text), named like their JavaScript counterparts so that
// message formats shared with JavaScript scripts read the same.
static ScriptValue luaJsonStringify(ScriptContext* context, ScriptEngine* engine) {
    QJsonValue value = QJsonValue::fromVariant(context->argument(0).toVariant());
    if (value.isObject()) {
        return engine->newValue(QString::fromUtf8(QJsonDocument(value.toObject()).toJson(QJsonDocument::Compact)));
    }
    if (value.isArray()) {
        return engine->newValue(QString::fromUtf8(QJsonDocument(value.toArray()).toJson(QJsonDocument::Compact)));
    }
    // a scalar: format it inside an array, then strip the brackets
    QByteArray wrapped = QJsonDocument(QJsonArray({ value })).toJson(QJsonDocument::Compact);
    return engine->newValue(QString::fromUtf8(wrapped.mid(1, wrapped.size() - 2)));
}

static ScriptValue luaJsonParse(ScriptContext* context, ScriptEngine* engine) {
    QByteArray text = context->argument(0).toString().toUtf8();
    QJsonParseError error;
    // wrapped in an array so that scalars ("3", "\"x\"") parse too
    QJsonDocument document = QJsonDocument::fromJson("[" + text + "]", &error);
    if (error.error != QJsonParseError::NoError) {
        context->throwError("JSON.parse: " + error.errorString());
        return engine->undefinedValue();
    }
    return engine->newVariant(document.array().at(0).toVariant());
}

void ScriptEngineLua::installJson() {
    ScriptValue json = newObject();
    json.setProperty("stringify", newFunction(luaJsonStringify));
    json.setProperty("parse", newFunction(luaJsonParse));
    globalObject().setProperty("JSON", json);
}

void ScriptEngineLua::pinCustomTypes() {
    QWriteLocker locker(&_customTypeProtect);
    int vec3Type = qRegisterMetaType<glm::vec3>();
    _customTypes.insert(vec3Type, CustomMarshal{ luaVec3ToScriptValue, luaVec3FromScriptValue });
    _pinnedTypes.insert(vec3Type);
    _customTypes.insert(QMetaType::QByteArray, CustomMarshal{ luaByteArrayToScriptValue, luaByteArrayFromScriptValue });
    _pinnedTypes.insert(QMetaType::QByteArray);
}

void ScriptEngineLua::registerCustomType(int type, ScriptEngine::MarshalFunction marshalFunc,
                                         ScriptEngine::DemarshalFunction demarshalFunc) {
    QWriteLocker locker(&_customTypeProtect);
    if (_pinnedTypes.contains(type)) {
        return;
    }
    _customTypes.insert(type, CustomMarshal{ marshalFunc, demarshalFunc });
}

ScriptEngine::DemarshalFunction ScriptEngineLua::demarshalFor(int typeId) const {
    QReadLocker locker(&_customTypeProtect);
    auto lookup = _customTypes.find(typeId);
    return lookup != _customTypes.cend() ? lookup.value().demarshalFunc : nullptr;
}

ScriptEngine::MarshalFunction ScriptEngineLua::marshalFor(int typeId) const {
    QReadLocker locker(&_customTypeProtect);
    auto lookup = _customTypes.find(typeId);
    return lookup != _customTypes.cend() ? lookup.value().marshalFunc : nullptr;
}

void ScriptEngineLua::setDefaultPrototype(int metaTypeId, const ScriptValue& prototype) {
    LuaLock lock(_luaLock);
    pushScriptValue(prototype);
    int ref = luaL_ref(_L, LUA_REGISTRYINDEX);
    QWriteLocker locker(&_customTypeProtect);
    int old = _customPrototypes.value(metaTypeId, LUA_NOREF);
    _customPrototypes.insert(metaTypeId, ref);
    if (old != LUA_NOREF) {
        luaL_unref(_L, LUA_REGISTRYINDEX, old);
    }
}

bool ScriptEngineLua::prototypeFor(int metaTypeId) const {
    QReadLocker locker(&_customTypeProtect);
    return _customPrototypes.contains(metaTypeId);
}

void ScriptEngineLua::pushPrototypeObject(int metaTypeId) {
    int ref;
    {
        QReadLocker locker(&_customTypeProtect);
        ref = _customPrototypes.value(metaTypeId, LUA_NOREF);
    }
    if (ref == LUA_NOREF) {
        lua_pushnil(_L);
    } else {
        lua_rawgeti(_L, LUA_REGISTRYINDEX, ref);
    }
}

ScriptValue ScriptEngineLua::create(int type, const void* ptr) {
    LuaLock lock(_luaLock);
    pushVariant(QVariant(type, ptr));
    ScriptValue result = valueFromStack(-1);
    lua_pop(_L, 1);
    return result;
}

QVariant ScriptEngineLua::convert(const ScriptValue& value, int typeId) {
    LuaLock lock(_luaLock);
    pushScriptValue(value);
    QVariant dest;
    bool ok = castValueToVariant(-1, dest, typeId);
    lua_pop(_L, 1);
    return ok ? dest : QVariant();
}

// ---------------------------------------------------------------------------------------------
// Lua stack <-> ScriptValue / QVariant

ScriptValue ScriptEngineLua::valueFromStack(int idx) {
    return ScriptValueLuaWrapper::fromStack(this, idx);
}

void ScriptEngineLua::pushScriptValue(const ScriptValue& value) {
    ScriptValueLuaWrapper* wrapper = ScriptValueLuaWrapper::unwrap(value);
    if (wrapper && wrapper->luaEngine() == this) {
        wrapper->push();
    } else if (!value.isValid()) {
        lua_pushnil(_L);
    } else {
        // a value from another engine (e.g. V8): copy it through QVariant
        pushVariant(value.toVariant());
    }
}

void ScriptEngineLua::pushNull() {
    lua_pushlightuserdata(_L, &NULL_SENTINEL);
}

bool ScriptEngineLua::isNullAt(int idx) {
    return lua_islightuserdata(_L, idx) && lua_touserdata(_L, idx) == &NULL_SENTINEL;
}

void ScriptEngineLua::pushNewArray(int sizeHint) {
    lua_createtable(_L, sizeHint, 0);
    lua_rawgetp(_L, LUA_REGISTRYINDEX, &KEY_ARRAY_METATABLE);
    lua_setmetatable(_L, -2);
}

bool ScriptEngineLua::isArrayAt(int idx) {
    if (lua_type(_L, idx) != LUA_TTABLE) {
        return false;
    }
    idx = lua_absindex(_L, idx);
    if (lua_getmetatable(_L, idx)) {
        lua_rawgetp(_L, LUA_REGISTRYINDEX, &KEY_ARRAY_METATABLE);
        bool marked = lua_rawequal(_L, -1, -2);
        lua_pop(_L, 2);
        if (marked) {
            return true;
        }
    }
    lua_Unsigned length = lua_rawlen(_L, idx);
    if (length == 0) {
        return false;
    }
    lua_Unsigned count = 0;
    lua_pushnil(_L);
    while (lua_next(_L, idx)) {
        lua_pop(_L, 1);
        if (++count > length) {
            lua_pop(_L, 1);
            return false;
        }
    }
    return count == length;
}

void ScriptEngineLua::pushErrorMetatable() {
    lua_rawgetp(_L, LUA_REGISTRYINDEX, &KEY_ERROR_METATABLE);
}

bool ScriptEngineLua::isErrorAt(int idx) {
    if (lua_type(_L, idx) != LUA_TTABLE) {
        return false;
    }
    idx = lua_absindex(_L, idx);
    if (!lua_getmetatable(_L, idx)) {
        return false;
    }
    pushErrorMetatable();
    bool isError = lua_rawequal(_L, -1, -2);
    lua_pop(_L, 2);
    return isError;
}

void ScriptEngineLua::pushDataTable() {
    lua_rawgetp(_L, LUA_REGISTRYINDEX, &KEY_DATA_TABLE);
}

static QString formatNumber(lua_State* L, int idx) {
    if (lua_isinteger(L, idx)) {
        return QString::number(lua_tointeger(L, idx));
    }
    double value = lua_tonumber(L, idx);
    double integral;
    if (std::modf(value, &integral) == 0.0 && std::abs(value) < 1e15) {
        return QString::number(static_cast<qlonglong>(value));  // 3.0 -> "3", like JavaScript
    }
    return QString::number(value, 'g', 17);
}

QString ScriptEngineLua::luaValueToString(int idx) {
    switch (lua_type(_L, idx)) {
        case LUA_TNONE:
        case LUA_TNIL:
            return "undefined";
        case LUA_TBOOLEAN:
            return lua_toboolean(_L, idx) ? "true" : "false";
        case LUA_TNUMBER:
            return formatNumber(_L, idx);
        case LUA_TSTRING: {
            size_t len = 0;
            const char* str = lua_tolstring(_L, idx, &len);
            return QString::fromUtf8(str, static_cast<int>(len));
        }
        case LUA_TLIGHTUSERDATA:
            if (isNullAt(idx)) {
                return "null";
            }
            break;
        case LUA_TTABLE: {
            idx = lua_absindex(_L, idx);
            if (lua_getmetatable(_L, idx)) {
                lua_rawgetp(_L, LUA_REGISTRYINDEX, &KEY_ERROR_METATABLE);
                bool isError = lua_rawequal(_L, -1, -2);
                lua_pop(_L, 2);
                if (isError) {
                    lua_getfield(_L, idx, "name");
                    lua_getfield(_L, idx, "message");
                    QString text = QString("%1: %2").arg(lua_isstring(_L, -2) ? lua_tostring(_L, -2) : "Error",
                                                         lua_isstring(_L, -1) ? lua_tostring(_L, -1) : "");
                    lua_pop(_L, 2);
                    return text;
                }
            }
            return isArrayAt(idx) ? "[array]" : "[object Object]";
        }
        case LUA_TFUNCTION:
            return "[function]";
        case LUA_TUSERDATA: {
            QObject* object = qobjectAt(idx);
            if (object) {
                return object->objectName().isEmpty() ? QString(object->metaObject()->className()) : object->objectName();
            }
            QVariant variant;
            if (variantAt(idx, variant)) {
                return variant.toString();
            }
            break;
        }
        default:
            break;
    }
    return QString(luaL_typename(_L, idx));
}

void ScriptEngineLua::pushVariant(const QVariant& val) {
    int valTypeId = val.userType();

    if (valTypeId == qMetaTypeId<ScriptValue>()) {
        pushScriptValue(val.value<ScriptValue>());
        return;
    }

    if (ScriptEngine::MarshalFunction marshalFunc = marshalFor(valTypeId)) {
        Q_ASSERT(val.constData() != nullptr);
        pushScriptValue(marshalFunc(this, val.constData()));
        return;
    }

    switch (valTypeId) {
        case QMetaType::UnknownType:
        case QMetaType::Void:
            lua_pushnil(_L);
            return;
        case QMetaType::Nullptr:
            pushNull();
            return;
        case QMetaType::Bool:
            lua_pushboolean(_L, val.toBool());
            return;
        case QMetaType::Int:
        case QMetaType::Long:
        case QMetaType::Short:
        case QMetaType::Char:
        case QMetaType::SChar:
            lua_pushinteger(_L, val.toInt());
            return;
        case QMetaType::UInt:
        case QMetaType::UShort:
        case QMetaType::ULong:
        case QMetaType::UChar:
            lua_pushinteger(_L, val.toUInt());
            return;
        case QMetaType::LongLong:
            lua_pushinteger(_L, val.toLongLong());
            return;
        case QMetaType::ULongLong:
            lua_pushinteger(_L, static_cast<lua_Integer>(val.toULongLong()));
            return;
        case QMetaType::Float:
        case QMetaType::Double:
            lua_pushnumber(_L, val.toDouble());
            return;
        case QMetaType::QString:
        case QMetaType::QByteArray:
        case QMetaType::QUrl: {
            QByteArray utf8 = val.toString().toUtf8();
            lua_pushlstring(_L, utf8.constData(), utf8.size());
            return;
        }
        case QMetaType::QUuid: {
            QByteArray text = val.toString().toUtf8();
            lua_pushlstring(_L, text.constData(), text.size());
            return;
        }
        case QMetaType::QVariant:
            pushVariant(val.value<QVariant>());
            return;
        case QMetaType::QObjectStar: {
            QObject* obj = val.value<QObject*>();
            if (obj) {
                pushQObject(obj);
            } else {
                pushNull();
            }
            return;
        }
        case QMetaType::QDateTime:
            lua_pushnumber(_L, static_cast<double>(val.value<QDateTime>().toMSecsSinceEpoch()));
            return;
        case QMetaType::QDate:
            lua_pushnumber(_L, static_cast<double>(val.value<QDate>().startOfDay().toMSecsSinceEpoch()));
            return;
        default:
            break;
    }

    if (QMetaType::typeFlags(valTypeId) & (QMetaType::PointerToQObject | QMetaType::TrackingPointerToQObject)) {
        QObject* obj = val.value<QObject*>();
        if (obj) {
            pushQObject(obj);
        } else {
            pushNull();
        }
        return;
    }

    if (prototypeFor(valTypeId)) {
        pushPrototypedVariant(val, valTypeId);
        return;
    }

    qCDebug(scriptengine) << "ScriptEngineLua::pushVariant: no conversion for" << QMetaType::typeName(valTypeId);
    lua_pushnil(_L);
}

int ScriptEngineLua::computeCastPenalty(int idx, int destTypeId) {
    switch (lua_type(_L, idx)) {
        case LUA_TNUMBER:
            switch (destTypeId) {
                case QMetaType::Bool:
                    return 5;
                case QMetaType::UInt:
                case QMetaType::ULong:
                case QMetaType::Int:
                case QMetaType::Long:
                case QMetaType::Short:
                case QMetaType::Double:
                case QMetaType::Float:
                case QMetaType::ULongLong:
                case QMetaType::LongLong:
                case QMetaType::UShort:
                    return 0;
                case QMetaType::QString:
                case QMetaType::QByteArray:
                case QMetaType::QDateTime:
                case QMetaType::QDate:
                    return 100;
                default:
                    return 5;
            }
        case LUA_TSTRING:
            switch (destTypeId) {
                case QMetaType::Bool:
                    return 100;
                case QMetaType::UInt:
                case QMetaType::ULong:
                case QMetaType::Int:
                case QMetaType::Long:
                case QMetaType::Short:
                case QMetaType::Double:
                case QMetaType::Float:
                case QMetaType::ULongLong:
                case QMetaType::LongLong:
                case QMetaType::UShort:
                    return 100;
                case QMetaType::QString:
                    return 0;
                default:
                    return 5;
            }
        case LUA_TBOOLEAN:
            switch (destTypeId) {
                case QMetaType::Bool:
                    return 0;
                case QMetaType::QString:
                case QMetaType::QByteArray:
                case QMetaType::QDateTime:
                case QMetaType::QDate:
                    return 50;
                default:
                    return 5;
            }
        default:
            return 0;
    }
}

static bool isNumberLike(lua_State* L, int idx) {
    int type = lua_type(L, idx);
    return type == LUA_TNUMBER || type == LUA_TSTRING || type == LUA_TBOOLEAN || type == LUA_TNIL;
}

static double toNumberJS(ScriptEngineLua* engine, lua_State* L, int idx) {
    switch (lua_type(L, idx)) {
        case LUA_TNUMBER:
            return lua_tonumber(L, idx);
        case LUA_TBOOLEAN:
            return lua_toboolean(L, idx) ? 1.0 : 0.0;
        case LUA_TSTRING: {
            bool ok = false;
            double value = QString::fromUtf8(lua_tostring(L, idx)).trimmed().toDouble(&ok);
            return ok ? value : 0.0;
        }
        default:
            Q_UNUSED(engine);
            return 0.0;
    }
}

bool ScriptEngineLua::castValueToVariant(int idx, QVariant& dest, int destTypeId) {
    idx = lua_absindex(_L, idx);
    const int type = lua_type(_L, idx);

    // not interested in a specific type: is it a QObject of a registered pointer type?
    if (destTypeId == QMetaType::UnknownType) {
        if (QObject* obj = qobjectAt(idx)) {
            for (const QMetaObject* metaObject = obj->metaObject(); metaObject; metaObject = metaObject->superClass()) {
                QByteArray typeName = QByteArray(metaObject->className()) + "*";
                int typeId = QMetaType::type(typeName.constData());
                if (typeId != QMetaType::UnknownType) {
                    destTypeId = typeId;
                    break;
                }
            }
        }
    }

    if (destTypeId == qMetaTypeId<ScriptValue>()) {
        dest = QVariant::fromValue(valueFromStack(idx));
        return true;
    }

    if (ScriptEngine::DemarshalFunction demarshalFunc = demarshalFor(destTypeId)) {
        dest = QVariant();
        ScriptValue wrapped = valueFromStack(idx);
        bool success = demarshalFunc(wrapped, dest);
        if (!success) {
            dest = QVariant();
        }
        return success;
    }

    auto toGenericVariant = [&](QVariant& out) -> bool {
        switch (type) {
            case LUA_TNONE:
            case LUA_TNIL:
                out = QVariant();
                return true;
            case LUA_TBOOLEAN:
                out = QVariant::fromValue(static_cast<bool>(lua_toboolean(_L, idx)));
                return true;
            case LUA_TNUMBER:
                out = QVariant::fromValue(lua_tonumber(_L, idx));
                return true;
            case LUA_TSTRING:
                out = QVariant::fromValue(luaValueToString(idx));
                return true;
            case LUA_TLIGHTUSERDATA:
                if (isNullAt(idx)) {
                    out = QVariant::fromValue(nullptr);
                    return true;
                }
                return false;
            case LUA_TUSERDATA: {
                if (QObject* obj = qobjectAt(idx)) {
                    out = QVariant::fromValue(obj);
                    return true;
                }
                return variantAt(idx, out);
            }
            case LUA_TTABLE: {
                if (isArrayAt(idx)) {
                    QVariantList list;
                    lua_Unsigned length = lua_rawlen(_L, idx);
                    for (lua_Unsigned i = 1; i <= length; ++i) {
                        lua_rawgeti(_L, idx, static_cast<lua_Integer>(i));
                        QVariant item;
                        castValueToVariant(-1, item, QMetaType::UnknownType);
                        list.append(item);
                        lua_pop(_L, 1);
                    }
                    out = list;
                    return true;
                }
                QVariantMap map;
                lua_pushnil(_L);
                while (lua_next(_L, idx)) {
                    QString key;
                    if (lua_type(_L, -2) == LUA_TSTRING) {
                        key = QString::fromUtf8(lua_tostring(_L, -2));
                    } else if (lua_type(_L, -2) == LUA_TNUMBER) {
                        key = formatNumber(_L, -2);
                    }
                    if (!key.isNull()) {
                        QVariant item;
                        castValueToVariant(-1, item, QMetaType::UnknownType);
                        map.insert(key, item);
                    }
                    lua_pop(_L, 1);
                }
                out = map;
                return true;
            }
            default:
                return false;
        }
    };

    switch (destTypeId) {
        case QMetaType::UnknownType:
        case QMetaType::QVariant:
            if (!toGenericVariant(dest)) {
                qCDebug(scriptengine) << "ScriptEngineLua: cannot convert" << valueType(idx) << "to a variant";
                return false;
            }
            return true;
        case QMetaType::Bool:
            if (type == LUA_TNUMBER) {
                dest = QVariant::fromValue(lua_tonumber(_L, idx) != 0.0);
            } else {
                dest = QVariant::fromValue(lua_toboolean(_L, idx) && !isNullAt(idx));
            }
            break;
        case QMetaType::QDateTime:
        case QMetaType::QDate:
            if (type != LUA_TNUMBER) {
                return false;
            }
            dest = QVariant::fromValue(QDateTime::fromMSecsSinceEpoch(static_cast<qint64>(lua_tonumber(_L, idx))));
            break;
        case QMetaType::UInt:
        case QMetaType::ULong:
        case QMetaType::UShort:
            if (!isNumberLike(_L, idx)) {
                return false;
            }
            dest = QVariant::fromValue(static_cast<uint>(static_cast<qint64>(toNumberJS(this, _L, idx))));
            break;
        case QMetaType::Int:
        case QMetaType::Long:
        case QMetaType::Short:
            if (!isNumberLike(_L, idx)) {
                return false;
            }
            dest = QVariant::fromValue(static_cast<int>(static_cast<qint64>(toNumberJS(this, _L, idx))));
            break;
        case QMetaType::LongLong:
        case QMetaType::ULongLong:
            if (!isNumberLike(_L, idx)) {
                return false;
            }
            if (lua_isinteger(_L, idx)) {
                dest = QVariant::fromValue(static_cast<qlonglong>(lua_tointeger(_L, idx)));
            } else {
                dest = QVariant::fromValue(toNumberJS(this, _L, idx));
            }
            break;
        case QMetaType::Double:
        case QMetaType::Float:
            if (!isNumberLike(_L, idx)) {
                return false;
            }
            dest = QVariant::fromValue(toNumberJS(this, _L, idx));
            break;
        case QMetaType::QString:
        case QMetaType::QByteArray:
            dest = (type == LUA_TNIL || type == LUA_TNONE) ? QVariant::fromValue(QString())
                                                           : QVariant::fromValue(luaValueToString(idx));
            break;
        case QMetaType::QObjectStar:
            dest = QVariant::fromValue(qobjectAt(idx));
            break;
        default:
            if (QMetaType::typeFlags(destTypeId) & (QMetaType::PointerToQObject | QMetaType::TrackingPointerToQObject)) {
                QObject* obj = qobjectAt(idx);
                if (!obj) {
                    return false;
                }
                const QMetaObject* destMeta = QMetaType::metaObjectForType(destTypeId);
                if (destMeta) {
                    obj = destMeta->cast(obj);
                }
                if (!obj) {
                    return false;
                }
                dest = QVariant::fromValue(obj);
                break;
            }
            if (variantAt(idx, dest)) {
                break;
            }
            if (!toGenericVariant(dest)) {
                return false;
            }
            break;
    }

    return destTypeId == QMetaType::UnknownType || dest.userType() == destTypeId || dest.convert(destTypeId);
}

QString ScriptEngineLua::valueType(int idx) {
    switch (lua_type(_L, idx)) {
        case LUA_TNONE:
        case LUA_TNIL:
            return "nil";
        case LUA_TBOOLEAN:
            return "boolean";
        case LUA_TNUMBER:
            return "number";
        case LUA_TSTRING:
            return "string";
        case LUA_TTABLE:
            return isArrayAt(idx) ? "array" : "table";
        case LUA_TFUNCTION:
            return "function";
        case LUA_TLIGHTUSERDATA:
            return isNullAt(idx) ? "null" : "lightuserdata";
        case LUA_TUSERDATA: {
            if (QObject* obj = qobjectAt(idx)) {
                return obj->objectName().isEmpty() ? QString(obj->metaObject()->className()) : obj->objectName();
            }
            QVariant variant;
            if (variantAt(idx, variant)) {
                return variant.typeName();
            }
            return "userdata";
        }
        default:
            return luaL_typename(_L, idx);
    }
}

// ---------------------------------------------------------------------------------------------
// QObject glue (implemented in ScriptObjectLuaProxy)

void ScriptEngineLua::pushQObject(QObject* object, ScriptEngine::ValueOwnership ownership,
                                  const ScriptEngine::QObjectWrapOptions& options) {
    ScriptObjectLuaProxy::pushQObject(this, object, ownership, options);
}

QObject* ScriptEngineLua::qobjectAt(int idx) {
    ScriptObjectLuaProxy* proxy = ScriptObjectLuaProxy::proxyAt(this, idx);
    return proxy ? proxy->object() : nullptr;
}

ScriptObjectLuaProxy* ScriptEngineLua::objectProxyAt(int idx) {
    return ScriptObjectLuaProxy::proxyAt(this, idx);
}

bool ScriptEngineLua::variantAt(int idx, QVariant& out) {
    return ScriptObjectLuaProxy::variantAt(this, idx, out);
}

void ScriptEngineLua::pushPrototypedVariant(const QVariant& value, int prototypeIndex) {
    ScriptObjectLuaProxy::pushVariant(this, value, prototypeIndex);
}

void ScriptEngineLua::registerSignalProxy(ScriptSignalLuaProxy* proxy) {
    _signalProxies.insert(proxy);
}

void ScriptEngineLua::unregisterSignalProxy(ScriptSignalLuaProxy* proxy) {
    _signalProxies.remove(proxy);
}

void ScriptEngineLua::disconnectSignalProxies() {
    LuaLock lock(_luaLock);
    for (ScriptSignalLuaProxy* proxy : QSet<ScriptSignalLuaProxy*>(_signalProxies)) {
        ScriptObjectLuaProxy::disconnectSignalProxy(proxy);
    }
}

// ---------------------------------------------------------------------------------------------
// calls, errors and contexts

void ScriptEngineLua::pushTraceback() {
    lua_pushcfunction(_L, luaTracebackHandler);
}

bool ScriptEngineLua::protectedCall(int nargs, const QString& what) {
    int handlerIdx = lua_gettop(_L) - nargs;  // the function's slot
    pushTraceback();
    lua_insert(_L, handlerIdx);
    ++_evaluatingCounter;
    int status = lua_pcall(_L, nargs, 1, handlerIdx);
    --_evaluatingCounter;
    lua_remove(_L, handlerIdx);
    if (status == LUA_OK) {
        return true;
    }
    QString message = luaValueToString(-1);
    lua_pop(_L, 1);
    auto exception = exceptionFromLuaError(message, what);
    reportScriptError(exception->errorMessage, exception->additionalInfo, exception->errorLine);
    setUncaughtException(exception);
    return false;
}

std::shared_ptr<ScriptException> ScriptEngineLua::exceptionFromLuaError(const QString& fullMessage, const QString& info) {
    QStringList lines = fullMessage.split('\n');
    QString first = lines.value(0);
    QStringList backtrace;
    int tracebackStart = lines.indexOf("stack traceback:");
    if (tracebackStart >= 0) {
        for (int i = tracebackStart + 1; i < lines.size(); ++i) {
            backtrace.append(lines[i].trimmed());
        }
    }
    QString fileName;
    int line = -1;
    static const QRegularExpression LOCATION("^(.*):(\\d+): (.*)$");
    auto match = LOCATION.match(first);
    if (match.hasMatch()) {
        fileName = match.captured(1);
        line = match.captured(2).toInt();
    }
    QString message = first;
    if (fileName.isEmpty()) {
        currentLocation(fileName, line);
    }
    return std::make_shared<ScriptRuntimeException>(message, fileName.isEmpty() ? info : fileName, line, 0, backtrace);
}

void ScriptEngineLua::reportScriptError(const QString& message, const QString& fileName, int lineNumber) {
    if (_manager) {
        _manager->scriptErrorMessage(message, fileName, lineNumber);
    } else {
        qCWarning(scriptengine) << "Lua error:" << message << fileName << lineNumber;
    }
}

void ScriptEngineLua::setUncaughtException(std::shared_ptr<ScriptException> exception) {
    _uncaughtException = exception;
}

std::shared_ptr<ScriptException> ScriptEngineLua::uncaughtException() const {
    return _uncaughtException ? _uncaughtException->clone() : std::shared_ptr<ScriptException>();
}

bool ScriptEngineLua::hasUncaughtException() const {
    return _uncaughtException != nullptr;
}

void ScriptEngineLua::clearExceptions() {
    _uncaughtException.reset();
}

QStringList ScriptEngineLua::luaBacktrace(int startLevel) const {
    QStringList result;
    if (!_L) {
        return result;
    }
    lua_Debug ar;
    for (int level = startLevel; lua_getstack(_L, level, &ar); ++level) {
        if (!lua_getinfo(_L, "Sln", &ar)) {
            continue;
        }
        if (ar.currentline < 0) {
            continue;  // C function
        }
        QString name = ar.name ? QString(ar.name) : QString(ar.what && QString(ar.what) == "main" ? "(main)" : "?");
        result.append(QString("%1 at %2:%3").arg(name, QString(ar.short_src)).arg(ar.currentline));
    }
    return result;
}

void ScriptEngineLua::currentLocation(QString& fileName, int& lineNumber) const {
    fileName = QString();
    lineNumber = -1;
    if (!_L) {
        return;
    }
    lua_Debug ar;
    for (int level = 0; lua_getstack(_L, level, &ar); ++level) {
        if (lua_getinfo(_L, "Sl", &ar) && ar.currentline >= 0) {
            QString source(ar.source);
            fileName = source.startsWith('@') || source.startsWith('=') ? source.mid(1) : QString(ar.short_src);
            lineNumber = ar.currentline;
            return;
        }
    }
}

ScriptContextLuaPointer ScriptEngineLua::pushContext(ScriptContextLuaPointer context) {
    _contexts.append(context);
    return context;
}

void ScriptEngineLua::popContext() {
    if (_contexts.size() > 1) {
        _contexts.removeLast();
    }
}

ScriptContextLuaPointer ScriptEngineLua::currentContextPointer() const {
    return _contexts.isEmpty() ? nullptr : _contexts.last();
}

ScriptContext* ScriptEngineLua::currentContext() const {
    return _contexts.isEmpty() ? nullptr : _contexts.last().get();
}

ScriptValue ScriptEngineLua::takePendingThrow() {
    ScriptValue value = _pendingThrow;
    _pendingThrow = ScriptValue();
    return value;
}

void ScriptEngineLua::setPendingThrow(const ScriptValue& value) {
    _pendingThrow = value.isValid() ? value : newValue("unknown error");
}

ScriptValue ScriptEngineLua::takeNativeThis() {
    ScriptValue value = _nativeThis;
    _nativeThis = ScriptValue();
    return value;
}

bool ScriptEngineLua::raiseException(const QString& exception, const QString& reason) {
    return raiseException(newValue(exception), reason);
}

bool ScriptEngineLua::raiseException(const ScriptValue& exception, const QString& reason) {
    if (_contexts.size() > 1) {
        // inside a native call made from Lua: thrown into the calling Lua code when the call returns
        setPendingThrow(exception);
        return true;
    }
    QString fileName;
    int line;
    currentLocation(fileName, line);
    auto scriptException = std::make_shared<ScriptRuntimeException>(exception.toString(), reason, line, 0, luaBacktrace());
    setUncaughtException(scriptException);
    return true;
}

ScriptValue ScriptEngineLua::makeError(const ScriptValue& other, const QString& type) {
    LuaLock lock(_luaLock);
    lua_newtable(_L);
    pushScriptValue(other);
    if (lua_type(_L, -1) == LUA_TTABLE) {
        lua_getfield(_L, -1, "message");
        lua_remove(_L, -2);
    } else {
        QByteArray text = luaValueToString(-1).toUtf8();
        lua_pop(_L, 1);
        lua_pushstring(_L, text.constData());
    }
    lua_setfield(_L, -2, "message");
    QByteArray typeName = type.toUtf8();
    lua_pushstring(_L, typeName.constData());
    lua_setfield(_L, -2, "name");
    QByteArray stack = luaBacktrace().join("\n").toUtf8();
    lua_pushstring(_L, stack.constData());
    lua_setfield(_L, -2, "stack");
    lua_rawgetp(_L, LUA_REGISTRYINDEX, &KEY_ERROR_METATABLE);
    lua_setmetatable(_L, -2);
    ScriptValue result = valueFromStack(-1);
    lua_pop(_L, 1);
    return result;
}

void ScriptEngineLua::logBacktrace(const QString& title) {
    LuaLock lock(_luaLock);
    qCDebug(scriptengine) << title;
    for (const QString& line : luaBacktrace()) {
        qCDebug(scriptengine) << line;
    }
}

QStringList ScriptEngineLua::getCurrentScriptURLs() const {
    QStringList urls;
    lua_Debug ar;
    if (!_L) {
        return urls;
    }
    for (int level = 0; lua_getstack(_L, level, &ar); ++level) {
        if (lua_getinfo(_L, "S", &ar) && ar.source && ar.source[0] == '@') {
            QString url = QString(ar.source).mid(1);
            if (!urls.contains(url)) {
                urls.append(url);
            }
        }
    }
    return urls;
}

// ---------------------------------------------------------------------------------------------
// evaluation

ScriptValue ScriptEngineLua::runChunk(const QString& sourceCode, const QString& fileName, const ScriptValue* locals) {
    if (QThread::currentThread() != QObject::thread()) {
        ScriptValue result;
        BLOCKING_INVOKE_METHOD(this, "evaluate", Q_RETURN_ARG(ScriptValue, result), Q_ARG(const QString&, sourceCode),
                               Q_ARG(const QString&, fileName));
        return result;
    }

    LuaLock lock(_luaLock);
    drainRefReleases();

    QByteArray source = sourceCode.toUtf8();
    QByteArray chunkName = ("@" + fileName).toUtf8();
    if (luaL_loadbuffer(_L, source.constData(), source.size(), chunkName.constData()) != LUA_OK) {
        QString message = luaValueToString(-1);
        lua_pop(_L, 1);
        auto exception = exceptionFromLuaError(message, fileName);
        reportScriptError(exception->errorMessage, fileName, exception->errorLine);
        setUncaughtException(exception);
        return undefinedValue();
    }

    if (locals && locals->isObject()) {
        // _ENV = locals, falling back to (and writing through to) the globals
        lua_newtable(_L);
        pushScriptValue(*locals);
        if (lua_type(_L, -1) == LUA_TTABLE) {
            lua_pushnil(_L);
            while (lua_next(_L, -2)) {
                lua_pushvalue(_L, -2);
                lua_insert(_L, -2);
                lua_rawset(_L, -5);
            }
        }
        lua_pop(_L, 1);
        lua_newtable(_L);
        lua_pushglobaltable(_L);
        lua_setfield(_L, -2, "__index");
        lua_pushglobaltable(_L);
        lua_setfield(_L, -2, "__newindex");
        lua_setmetatable(_L, -2);
        if (!lua_setupvalue(_L, -2, 1)) {
            lua_pop(_L, 1);
        }
    }

    if (!protectedCall(0, fileName)) {
        return undefinedValue();
    }
    ScriptValue result = valueFromStack(-1);
    lua_pop(_L, 1);
    return result;
}

ScriptValue ScriptEngineLua::evaluate(const QString& sourceCode, const QString& fileName) {
    return runChunk(sourceCode, fileName, nullptr);
}

ScriptValue ScriptEngineLua::evaluate(const ScriptProgramPointer& program) {
    if (!program) {
        return undefinedValue();
    }
    return runChunk(program->sourceCode(), program->fileName(), nullptr);
}

ScriptValue ScriptEngineLua::evaluateInClosure(const ScriptValue& locals, const ScriptProgramPointer& program) {
    if (!program) {
        return undefinedValue();
    }
    return runChunk(program->sourceCode(), program->fileName(), &locals);
}

ScriptValue ScriptEngineLua::checkScriptSyntax(ScriptProgramPointer program) {
    ScriptSyntaxCheckResultPointer syntaxCheck = program->checkSyntax();
    if (syntaxCheck->state() == ScriptSyntaxCheckResult::Valid) {
        return undefinedValue();
    }
    ScriptValue error = makeError(newValue(syntaxCheck->errorMessage()), "SyntaxError");
    error.setProperty("fileName", newValue(program->fileName()));
    error.setProperty("lineNumber", newValue(syntaxCheck->errorLineNumber()));
    return error;
}

ScriptProgramPointer ScriptEngineLua::newProgram(const QString& sourceCode, const QString& fileName) {
    return std::make_shared<ScriptProgramLua>(this, sourceCode, fileName);
}

bool ScriptEngineLua::isEvaluating() const {
    return _evaluatingCounter > 0;
}

void ScriptEngineLua::abortEvaluation() {
    _abortRequested = true;
}

// ---------------------------------------------------------------------------------------------
// value factories

ScriptValue ScriptEngineLua::globalObject() {
    LuaLock lock(_luaLock);
    lua_pushglobaltable(_L);
    ScriptValue result = valueFromStack(-1);
    lua_pop(_L, 1);
    return result;
}

ScriptValue ScriptEngineLua::newArray(uint length) {
    LuaLock lock(_luaLock);
    pushNewArray(static_cast<int>(length));
    ScriptValue result = valueFromStack(-1);
    lua_pop(_L, 1);
    return result;
}

ScriptValue ScriptEngineLua::newArrayBuffer(const QByteArray& message) {
    LuaLock lock(_luaLock);
    lua_pushlstring(_L, message.constData(), message.size());
    ScriptValue result = valueFromStack(-1);
    lua_pop(_L, 1);
    return result;
}

ScriptValue ScriptEngineLua::newObject() {
    LuaLock lock(_luaLock);
    lua_newtable(_L);
    ScriptValue result = valueFromStack(-1);
    lua_pop(_L, 1);
    return result;
}

ScriptValue ScriptEngineLua::newFunction(ScriptEngine::FunctionSignature fun, int length) {
    Q_UNUSED(length);
    LuaLock lock(_luaLock);
    lua_pushlightuserdata(_L, reinterpret_cast<void*>(fun));
    lua_pushcclosure(_L, nativeFunctionTrampoline, 1);
    ScriptValue result = valueFromStack(-1);
    lua_pop(_L, 1);
    return result;
}

ScriptValue ScriptEngineLua::newQObject(QObject* object, ScriptEngine::ValueOwnership ownership,
                                        const ScriptEngine::QObjectWrapOptions& options) {
    LuaLock lock(_luaLock);
    if (object) {
        pushQObject(object, ownership, options);
    } else {
        pushNull();
    }
    ScriptValue result = valueFromStack(-1);
    lua_pop(_L, 1);
    return result;
}

ScriptValue ScriptEngineLua::newValue(bool value) {
    LuaLock lock(_luaLock);
    lua_pushboolean(_L, value);
    ScriptValue result = valueFromStack(-1);
    lua_pop(_L, 1);
    return result;
}

ScriptValue ScriptEngineLua::newValue(int value) {
    LuaLock lock(_luaLock);
    lua_pushinteger(_L, value);
    ScriptValue result = valueFromStack(-1);
    lua_pop(_L, 1);
    return result;
}

ScriptValue ScriptEngineLua::newValue(uint value) {
    LuaLock lock(_luaLock);
    lua_pushinteger(_L, value);
    ScriptValue result = valueFromStack(-1);
    lua_pop(_L, 1);
    return result;
}

ScriptValue ScriptEngineLua::newValue(double value) {
    LuaLock lock(_luaLock);
    lua_pushnumber(_L, value);
    ScriptValue result = valueFromStack(-1);
    lua_pop(_L, 1);
    return result;
}

ScriptValue ScriptEngineLua::newValue(const QString& value) {
    LuaLock lock(_luaLock);
    QByteArray utf8 = value.toUtf8();
    lua_pushlstring(_L, utf8.constData(), utf8.size());
    ScriptValue result = valueFromStack(-1);
    lua_pop(_L, 1);
    return result;
}

ScriptValue ScriptEngineLua::newValue(const QLatin1String& value) {
    return newValue(QString(value));
}

ScriptValue ScriptEngineLua::newValue(const char* value) {
    return newValue(QString::fromUtf8(value));
}

ScriptValue ScriptEngineLua::newVariant(const QVariant& value) {
    LuaLock lock(_luaLock);
    pushVariant(value);
    ScriptValue result = valueFromStack(-1);
    lua_pop(_L, 1);
    return result;
}

ScriptValue ScriptEngineLua::nullValue() {
    LuaLock lock(_luaLock);
    pushNull();
    ScriptValue result = valueFromStack(-1);
    lua_pop(_L, 1);
    return result;
}

ScriptValue ScriptEngineLua::undefinedValue() {
    return ScriptValue(new ScriptValueLuaWrapper(this, LUA_REFNIL));
}

// ---------------------------------------------------------------------------------------------
// registration

bool ScriptEngineLua::resolveParent(const QString& path, bool create) {
    lua_pushglobaltable(_L);
    if (path.isEmpty()) {
        return true;
    }
    for (const QString& part : path.split('.')) {
        QByteArray key = part.toUtf8();
        if (lua_type(_L, -1) == LUA_TTABLE) {
            lua_getfield(_L, -1, key.constData());
            if (lua_isnil(_L, -1) && create) {
                lua_pop(_L, 1);
                lua_newtable(_L);
                lua_pushvalue(_L, -1);
                lua_setfield(_L, -3, key.constData());
            }
        } else if (ScriptObjectLuaProxy::proxyAt(this, -1)) {
            ScriptObjectLuaProxy::getExtraField(this, -1, part);
            if (lua_isnil(_L, -1) && create) {
                lua_pop(_L, 1);
                lua_newtable(_L);
                ScriptObjectLuaProxy::setExtraField(this, -2, part, -1);
            }
        } else {
            lua_pop(_L, 1);
            return false;
        }
        lua_remove(_L, -2);
        if (lua_isnil(_L, -1)) {
            lua_pop(_L, 1);
            return false;
        }
    }
    return true;
}

static void setFieldOnParent(ScriptEngineLua* engine, lua_State* L, const QString& name) {
    // stack: parent, value
    if (lua_type(L, -2) == LUA_TTABLE) {
        QByteArray key = name.toUtf8();
        lua_setfield(L, -2, key.constData());
    } else {
        ScriptObjectLuaProxy::setExtraField(engine, -2, name, -1);
        lua_pop(L, 1);
    }
}

void ScriptEngineLua::registerGlobalObject(ScriptEngineScopeGuard* scopeGuard, const QString& name, QObject* object,
                                           ScriptEngine::ValueOwnership ownership) {
    Q_UNUSED(scopeGuard);
    LuaLock lock(_luaLock);
    int dot = name.lastIndexOf('.');
    if (!resolveParent(dot < 0 ? QString() : name.left(dot), true)) {
        return;
    }
    QString key = dot < 0 ? name : name.mid(dot + 1);
    if (object) {
        pushQObject(object, ownership);
        // functions or enums registered under this name before the object was: keep them
        QByteArray utf8Key = key.toUtf8();
        if (lua_type(_L, -2) == LUA_TTABLE && lua_getfield(_L, -2, utf8Key.constData()) == LUA_TTABLE) {
            int placeholder = lua_gettop(_L);
            lua_pushnil(_L);
            while (lua_next(_L, placeholder)) {
                if (lua_type(_L, -2) == LUA_TSTRING) {
                    ScriptObjectLuaProxy::setExtraField(this, placeholder - 1, QString::fromUtf8(lua_tostring(_L, -2)), -1);
                }
                lua_pop(_L, 1);
            }
        }
        lua_pop(_L, 1);
    } else {
        lua_pushnil(_L);
    }
    setFieldOnParent(this, _L, key);
    lua_pop(_L, 1);
}

void ScriptEngineLua::registerFunction(ScriptEngineScopeGuard* scopeGuard, const QString& name,
                                       ScriptEngine::FunctionSignature fun, int numArguments) {
    registerFunction(scopeGuard, QString(), name, fun, numArguments);
}

void ScriptEngineLua::registerFunction(ScriptEngineScopeGuard* scopeGuard, const QString& parent, const QString& name,
                                       ScriptEngine::FunctionSignature fun, int numArguments) {
    Q_UNUSED(scopeGuard);
    Q_UNUSED(numArguments);
    LuaLock lock(_luaLock);
    if (!resolveParent(parent, true)) {
        qCWarning(scriptengine) << "ScriptEngineLua::registerFunction: no parent" << parent << "for" << name;
        return;
    }
    lua_pushlightuserdata(_L, reinterpret_cast<void*>(fun));
    lua_pushcclosure(_L, nativeFunctionTrampoline, 1);
    setFieldOnParent(this, _L, name);
    lua_pop(_L, 1);
}

void ScriptEngineLua::registerGetterSetter(ScriptEngineScopeGuard* scopeGuard, const QString& name,
                                           ScriptEngine::FunctionSignature getter, ScriptEngine::FunctionSignature setter,
                                           const QString& parent) {
    Q_UNUSED(scopeGuard);
    LuaLock lock(_luaLock);
    if (!resolveParent(parent, true) || lua_type(_L, -1) != LUA_TTABLE) {
        qCWarning(scriptengine) << "ScriptEngineLua::registerGetterSetter: unsupported parent" << parent << "for" << name;
        lua_settop(_L, 0);
        return;
    }
    int parentIdx = lua_gettop(_L);

    // accessor table for this parent: metatable.__accessors
    if (!lua_getmetatable(_L, parentIdx)) {
        lua_newtable(_L);
        lua_pushvalue(_L, -1);
        lua_setmetatable(_L, parentIdx);
    }
    int metaIdx = lua_gettop(_L);
    if (lua_getfield(_L, metaIdx, "__accessors") != LUA_TTABLE) {
        lua_pop(_L, 1);
        lua_newtable(_L);
        lua_pushvalue(_L, -1);
        lua_setfield(_L, metaIdx, "__accessors");
        lua_pushvalue(_L, -1);
        lua_pushcclosure(_L, accessorIndex, 1);
        lua_setfield(_L, metaIdx, "__index");
        lua_pushvalue(_L, -1);
        lua_pushcclosure(_L, accessorNewIndex, 1);
        lua_setfield(_L, metaIdx, "__newindex");
    }
    int accessorsIdx = lua_gettop(_L);

    lua_newtable(_L);
    lua_pushlightuserdata(_L, reinterpret_cast<void*>(getter));
    lua_pushcclosure(_L, nativeFunctionTrampoline, 1);
    lua_setfield(_L, -2, "get");
    if (setter) {
        lua_pushlightuserdata(_L, reinterpret_cast<void*>(setter));
        lua_pushcclosure(_L, nativeFunctionTrampoline, 1);
        lua_setfield(_L, -2, "set");
    }
    QByteArray key = name.toUtf8();
    lua_setfield(_L, accessorsIdx, key.constData());
    lua_settop(_L, parentIdx - 1);
}

void ScriptEngineLua::registerEnum(ScriptEngineScopeGuard* scopeGuard, const QString& enumName, QMetaEnum newEnum) {
    Q_UNUSED(scopeGuard);
    if (!newEnum.isValid()) {
        qCCritical(scriptengine) << "registerEnum called on invalid enum with name " << enumName;
        return;
    }
    LuaLock lock(_luaLock);
    int dot = enumName.lastIndexOf('.');
    if (!resolveParent(dot < 0 ? QString() : enumName.left(dot), true)) {
        return;
    }
    lua_newtable(_L);
    for (int i = 0; i < newEnum.keyCount(); ++i) {
        lua_pushinteger(_L, newEnum.value(i));
        lua_setfield(_L, -2, newEnum.key(i));
    }
    setFieldOnParent(this, _L, dot < 0 ? enumName : enumName.mid(dot + 1));
    lua_pop(_L, 1);
}

// ---------------------------------------------------------------------------------------------
// engine housekeeping

std::unique_ptr<ScriptEngine::ScriptEngineScopeGuard> ScriptEngineLua::getScopeGuard() {
    return std::make_unique<ScriptEngineScopeGuardLua>(_luaLock);
}

void ScriptEngineLua::enqueueRefRelease(int ref) {
    QMutexLocker locker(&_releaseQueueLock);
    _releaseQueue.enqueue(ref);
}

void ScriptEngineLua::drainRefReleases() {
    QQueue<int> refs;
    {
        QMutexLocker locker(&_releaseQueueLock);
        refs.swap(_releaseQueue);
    }
    for (int ref : refs) {
        luaL_unref(_L, LUA_REGISTRYINDEX, ref);
    }
}

void ScriptEngineLua::perManagerLoopIterationCleanup() {
    LuaLock lock(_luaLock);
    drainRefReleases();
}

void ScriptEngineLua::setObjectName(const QString& name) {
    QObject::setObjectName(name);
}

bool ScriptEngineLua::setProperty(const char* name, const QVariant& value) {
    LuaLock lock(_luaLock);
    pushVariant(value);
    lua_setglobal(_L, name);
    return true;
}

void ScriptEngineLua::setProcessEventsInterval(int interval) {
    Q_UNUSED(interval);
}

QThread* ScriptEngineLua::thread() const {
    return QObject::thread();
}

void ScriptEngineLua::setThread(QThread* thread) {
    Q_ASSERT(QObject::thread() == QThread::currentThread());
    moveToThread(thread);
}

void ScriptEngineLua::updateMemoryCost(const qint64& deltaSize) {
    Q_UNUSED(deltaSize);
}

void ScriptEngineLua::requestCollectGarbage() {
    LuaLock lock(_luaLock);
    lua_gc(_L, LUA_GCCOLLECT);
}

void ScriptEngineLua::processEvents() {
    // Lua has no background tasks to pump.
}

void ScriptEngineLua::compileTest() {
    LuaLock lock(_luaLock);
    if (luaL_loadstring(_L, "return 1 + 1") == LUA_OK) {
        lua_pop(_L, 1);
        qCDebug(scriptengine) << "ScriptEngineLua compile test passed";
    } else {
        qCWarning(scriptengine) << "ScriptEngineLua compile test failed:" << lua_tostring(_L, -1);
        lua_pop(_L, 1);
    }
}

QString ScriptEngineLua::scriptValueDebugDetails(const ScriptValue& value) {
    LuaLock lock(_luaLock);
    pushScriptValue(value);
    QString text = QString("%1: %2").arg(valueType(-1), luaValueToString(-1));
    lua_pop(_L, 1);
    return text;
}

QString ScriptEngineLua::scriptValueDebugListMembers(const ScriptValue& value) {
    return value.getPropertyNames().join(", ");
}

ScriptEngineMemoryStatistics ScriptEngineLua::getMemoryUsageStatistics() {
    LuaLock lock(_luaLock);
    ScriptEngineMemoryStatistics statistics {};
    size_t bytes = static_cast<size_t>(lua_gc(_L, LUA_GCCOUNT)) * 1024 + static_cast<size_t>(lua_gc(_L, LUA_GCCOUNTB));
    statistics.totalHeapSize = bytes;
    statistics.usedHeapSize = bytes;
    return statistics;
}
