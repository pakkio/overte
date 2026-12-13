//
//  ScriptValueLua.cpp
//  libraries/script-engine/src/lua
//
//  Copyright 2026 Overte e.V.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//  SPDX-License-Identifier: Apache-2.0
//

#include "ScriptValueLua.h"

#include <cmath>

#include <QtCore/QThread>
#include <QtCore/QtNumeric>

#include "ScriptEngineLua.h"
#include "ScriptObjectLuaProxy.h"

// Lua array index for a JavaScript-style 0-based index, or -1 if `name` is not one.
static lua_Integer arrayIndexFromName(const QString& name) {
    bool ok = false;
    qulonglong index = name.toULongLong(&ok);
    return ok ? static_cast<lua_Integer>(index) + 1 : -1;
}

// ---------------------------------------------------------------------------------------------
// ScriptValueLuaWrapper

ScriptValueLuaWrapper::ScriptValueLuaWrapper(ScriptEngineLua* engine, int ref) :
    _engine(engine), _engineAlive(engine->aliveFlag()), _ref(ref) {
}

ScriptValueLuaWrapper::~ScriptValueLuaWrapper() {
}

ScriptValue ScriptValueLuaWrapper::fromStack(ScriptEngineLua* engine, int idx) {
    lua_State* L = engine->luaState();
    if (lua_isnoneornil(L, idx)) {
        return ScriptValue(new ScriptValueLuaWrapper(engine, LUA_REFNIL));
    }
    lua_pushvalue(L, idx);
    return ScriptValue(new ScriptValueLuaWrapper(engine, luaL_ref(L, LUA_REGISTRYINDEX)));
}

ScriptValueLuaWrapper* ScriptValueLuaWrapper::unwrap(const ScriptValue& value) {
    return dynamic_cast<ScriptValueLuaWrapper*>(value.ptr());
}

void ScriptValueLuaWrapper::push() const {
    lua_State* L = _engine->luaState();
    if (_ref == LUA_REFNIL || _ref == LUA_NOREF) {
        lua_pushnil(L);
    } else {
        lua_rawgeti(L, LUA_REGISTRYINDEX, _ref);
    }
}

void ScriptValueLuaWrapper::enqueueRelease() {
    if (*_engineAlive && _ref != LUA_REFNIL && _ref != LUA_NOREF) {
        if (QThread::currentThread() == _engine->thread()) {
            LuaLock lock(_engine->luaLock());
            luaL_unref(_engine->luaState(), LUA_REGISTRYINDEX, _ref);
        } else {
            _engine->enqueueRefRelease(_ref);
        }
    }
    delete this;
}

void ScriptValueLuaWrapper::release() {
    if (*_engineAlive && _ref != LUA_REFNIL && _ref != LUA_NOREF) {
        LuaLock lock(_engine->luaLock());
        luaL_unref(_engine->luaState(), LUA_REGISTRYINDEX, _ref);
    }
    delete this;
}

ScriptValueProxy* ScriptValueLuaWrapper::copy() const {
    if (_ref == LUA_REFNIL || _ref == LUA_NOREF || !*_engineAlive) {
        return new ScriptValueLuaWrapper(_engine, LUA_REFNIL);
    }
    LuaLock lock(_engine->luaLock());
    push();
    return new ScriptValueLuaWrapper(_engine, luaL_ref(_engine->luaState(), LUA_REGISTRYINDEX));
}

int ScriptValueLuaWrapper::luaType() const {
    if (_ref == LUA_REFNIL || _ref == LUA_NOREF || !*_engineAlive) {
        return LUA_TNIL;
    }
    LuaLock lock(_engine->luaLock());
    push();
    int type = lua_type(_engine->luaState(), -1);
    lua_pop(_engine->luaState(), 1);
    return type;
}

ScriptEnginePointer ScriptValueLuaWrapper::engine() const {
    if (!*_engineAlive) {
        return nullptr;
    }
    return _engine->shared_from_this();
}

// --- calls ---

ScriptValue ScriptValueLuaWrapper::callWithList(const ScriptValue& thisObject, const ScriptValueList& args) {
    if (!*_engineAlive) {
        return ScriptValue();
    }
    LuaLock lock(_engine->luaLock());
    lua_State* L = _engine->luaState();
    push();
    if (lua_type(L, -1) != LUA_TFUNCTION) {
        lua_pop(L, 1);
        return _engine->undefinedValue();
    }
    int nargs = 0;
    bool native = lua_iscfunction(L, -1);
    if (native) {
        // native functions read `this` from the engine (see nativeFunctionTrampoline)
        _engine->setNativeThis(thisObject);
    } else if (thisObject.isObject()) {
        // Lua functions get `this` as their first argument, i.e. `self` for methods
        _engine->pushScriptValue(thisObject);
        ++nargs;
    }
    for (const ScriptValue& arg : args) {
        _engine->pushScriptValue(arg);
        ++nargs;
    }
    bool ok = _engine->protectedCall(nargs, "function call");
    if (native) {
        _engine->takeNativeThis();
    }
    if (!ok) {
        return _engine->undefinedValue();
    }
    ScriptValue result = fromStack(_engine, -1);
    lua_pop(L, 1);
    return result;
}

ScriptValue ScriptValueLuaWrapper::call(const ScriptValue& thisObject, const ScriptValueList& args) {
    return callWithList(thisObject, args);
}

ScriptValue ScriptValueLuaWrapper::call(const ScriptValue& thisObject, const ScriptValue& arguments) {
    ScriptValueList args;
    if (arguments.isArray()) {
        int length = arguments.property("length").toInt32();
        for (int i = 0; i < length; ++i) {
            args.append(arguments.property(i));
        }
    } else if (arguments.isValid() && !arguments.isUndefined()) {
        args.append(arguments);
    }
    return callWithList(thisObject, args);
}

ScriptValue ScriptValueLuaWrapper::construct(const ScriptValueList& args) {
    // Lua has no constructors: a function is called, anything else (e.g. a table of
    // entity script handlers) is the instance itself.
    int type = luaType();
    if (type == LUA_TFUNCTION) {
        return callWithList(ScriptValue(), args);
    }
    return ScriptValue(copy());
}

ScriptValue ScriptValueLuaWrapper::construct(const ScriptValue& arguments) {
    ScriptValueList args;
    if (arguments.isArray()) {
        int length = arguments.property("length").toInt32();
        for (int i = 0; i < length; ++i) {
            args.append(arguments.property(i));
        }
    }
    return construct(args);
}

// --- data / prototype ---

ScriptValue ScriptValueLuaWrapper::data() const {
    if (!*_engineAlive) {
        return ScriptValue();
    }
    LuaLock lock(_engine->luaLock());
    lua_State* L = _engine->luaState();
    _engine->pushDataTable();
    push();
    if (lua_isnil(L, -1)) {
        lua_pop(L, 2);
        return _engine->undefinedValue();
    }
    lua_rawget(L, -2);
    ScriptValue result = fromStack(_engine, -1);
    lua_pop(L, 2);
    return result;
}

void ScriptValueLuaWrapper::setData(const ScriptValue& val) {
    if (!*_engineAlive) {
        return;
    }
    LuaLock lock(_engine->luaLock());
    lua_State* L = _engine->luaState();
    _engine->pushDataTable();
    push();
    int type = lua_type(L, -1);
    if (type != LUA_TTABLE && type != LUA_TFUNCTION && type != LUA_TUSERDATA) {
        lua_pop(L, 2);
        return;
    }
    _engine->pushScriptValue(val);
    lua_rawset(L, -3);
    lua_pop(L, 1);
}

ScriptValue ScriptValueLuaWrapper::prototype() const {
    if (!*_engineAlive) {
        return ScriptValue();
    }
    LuaLock lock(_engine->luaLock());
    lua_State* L = _engine->luaState();
    push();
    if (lua_type(L, -1) == LUA_TTABLE && lua_getmetatable(L, -1)) {
        lua_getfield(L, -1, "__index");
        ScriptValue result = lua_type(L, -1) == LUA_TTABLE ? fromStack(_engine, -1) : _engine->undefinedValue();
        lua_pop(L, 3);
        return result;
    }
    lua_pop(L, 1);
    return _engine->undefinedValue();
}

void ScriptValueLuaWrapper::setPrototype(const ScriptValue& prototype) {
    if (!*_engineAlive) {
        return;
    }
    LuaLock lock(_engine->luaLock());
    lua_State* L = _engine->luaState();
    push();
    if (lua_type(L, -1) != LUA_TTABLE) {
        lua_pop(L, 1);
        return;
    }
    _engine->pushScriptValue(prototype);
    bool isInstanceMetatable = false;
    if (lua_type(L, -1) == LUA_TTABLE) {
        lua_getfield(L, -1, "__instance_metatable");
        isInstanceMetatable = lua_toboolean(L, -1);
        lua_pop(L, 1);
    }
    if (isInstanceMetatable) {
        // a prototype written as a metatable (e.g. __hifi_vec3__): use it directly
        lua_setmetatable(L, -2);
        lua_pop(L, 1);
        return;
    }
    lua_pop(L, 1);
    if (!lua_getmetatable(L, -1)) {
        lua_newtable(L);
        lua_pushvalue(L, -1);
        lua_setmetatable(L, -3);
    } else if (_engine->isArrayAt(-2)) {
        // don't modify the shared array metatable
        lua_pop(L, 1);
        lua_newtable(L);
        lua_pushvalue(L, -1);
        lua_setmetatable(L, -3);
    }
    _engine->pushScriptValue(prototype);
    lua_setfield(L, -2, "__index");
    lua_pop(L, 2);
}

// --- type checks ---

bool ScriptValueLuaWrapper::equals(const ScriptValue& other) const {
    return strictlyEquals(other);
}

bool ScriptValueLuaWrapper::strictlyEquals(const ScriptValue& other) const {
    if (!*_engineAlive) {
        return false;
    }
    LuaLock lock(_engine->luaLock());
    lua_State* L = _engine->luaState();
    push();
    _engine->pushScriptValue(other);
    bool equal = lua_rawequal(L, -1, -2);
    lua_pop(L, 2);
    return equal;
}

bool ScriptValueLuaWrapper::isArray() const {
    if (!*_engineAlive) {
        return false;
    }
    LuaLock lock(_engine->luaLock());
    push();
    bool result = _engine->isArrayAt(-1);
    lua_pop(_engine->luaState(), 1);
    return result;
}

bool ScriptValueLuaWrapper::isBool() const {
    return luaType() == LUA_TBOOLEAN;
}

bool ScriptValueLuaWrapper::isError() const {
    if (!*_engineAlive) {
        return false;
    }
    LuaLock lock(_engine->luaLock());
    push();
    bool result = _engine->isErrorAt(-1);
    lua_pop(_engine->luaState(), 1);
    return result;
}

bool ScriptValueLuaWrapper::isFunction() const {
    return luaType() == LUA_TFUNCTION;
}

bool ScriptValueLuaWrapper::isNumber() const {
    return luaType() == LUA_TNUMBER;
}

bool ScriptValueLuaWrapper::isNull() const {
    if (!*_engineAlive || luaType() != LUA_TLIGHTUSERDATA) {
        return false;
    }
    LuaLock lock(_engine->luaLock());
    push();
    bool result = _engine->isNullAt(-1);
    lua_pop(_engine->luaState(), 1);
    return result;
}

bool ScriptValueLuaWrapper::isObject() const {
    int type = luaType();
    return type == LUA_TTABLE || type == LUA_TUSERDATA || type == LUA_TFUNCTION;
}

bool ScriptValueLuaWrapper::isString() const {
    return luaType() == LUA_TSTRING;
}

bool ScriptValueLuaWrapper::isUndefined() const {
    return luaType() == LUA_TNIL;
}

bool ScriptValueLuaWrapper::isValid() const {
    // Same meaning as in the V8 engine: undefined (nil) and null are not valid values.
    // Converters rely on it, e.g. `property("x").isValid()` before falling back to "red".
    if (!*_engineAlive) {
        return false;
    }
    int type = luaType();
    if (type == LUA_TNIL) {
        return false;
    }
    if (type == LUA_TLIGHTUSERDATA) {
        LuaLock lock(_engine->luaLock());
        push();
        bool isNull = _engine->isNullAt(-1);
        lua_pop(_engine->luaState(), 1);
        return !isNull;
    }
    return true;
}

bool ScriptValueLuaWrapper::isVariant() const {
    if (!*_engineAlive || luaType() != LUA_TUSERDATA) {
        return false;
    }
    LuaLock lock(_engine->luaLock());
    push();
    QVariant variant;
    bool result = _engine->variantAt(-1, variant);
    lua_pop(_engine->luaState(), 1);
    return result;
}

// --- properties ---

ScriptValueIteratorPointer ScriptValueLuaWrapper::newIterator() const {
    return std::make_shared<ScriptValueIteratorLua>(ScriptValue(copy()), getPropertyNames());
}

ScriptValue ScriptValueLuaWrapper::property(const QString& name, const ScriptValue::ResolveFlags& mode) const {
    if (!*_engineAlive) {
        return ScriptValue();
    }
    LuaLock lock(_engine->luaLock());
    lua_State* L = _engine->luaState();
    push();
    int objIdx = lua_gettop(L);
    switch (lua_type(L, objIdx)) {
        case LUA_TTABLE: {
            if (_engine->isArrayAt(objIdx)) {
                if (name == "length") {
                    lua_pushinteger(L, static_cast<lua_Integer>(lua_rawlen(L, objIdx)));
                    break;
                }
                lua_Integer index = arrayIndexFromName(name);
                if (index > 0) {
                    lua_rawgeti(L, objIdx, index);
                    break;
                }
            }
            QByteArray key = name.toUtf8();
            lua_pushvalue(L, objIdx);
            // walk the prototype chain (metatable __index tables) unless only local lookup was asked for
            for (int depth = 0; depth < 32; ++depth) {
                lua_getfield(L, -1, key.constData());  // tables here have no __index functions that can error
                if (!lua_isnil(L, -1) || !(mode & ScriptValue::ResolvePrototype)) {
                    break;
                }
                lua_pop(L, 1);
                if (!lua_getmetatable(L, -1)) {
                    lua_pushnil(L);
                    break;
                }
                lua_getfield(L, -1, "__index");
                lua_remove(L, -2);
                if (lua_type(L, -1) != LUA_TTABLE) {
                    lua_pop(L, 1);
                    lua_pushnil(L);
                    break;
                }
                lua_remove(L, -2);
            }
            lua_remove(L, -2);
            break;
        }
        case LUA_TUSERDATA:
            ScriptObjectLuaProxy::getProperty(_engine, objIdx, name);
            break;
        case LUA_TSTRING:
            if (name == "length") {
                lua_pushinteger(L, _engine->luaValueToString(objIdx).length());
            } else {
                lua_pushnil(L);
            }
            break;
        default:
            lua_pushnil(L);
            break;
    }
    ScriptValue result = fromStack(_engine, -1);
    lua_settop(L, objIdx - 1);
    return result;
}

ScriptValue ScriptValueLuaWrapper::property(quint32 arrayIndex, const ScriptValue::ResolveFlags& mode) const {
    Q_UNUSED(mode);
    if (!*_engineAlive) {
        return ScriptValue();
    }
    LuaLock lock(_engine->luaLock());
    lua_State* L = _engine->luaState();
    push();
    if (lua_type(L, -1) == LUA_TTABLE) {
        lua_rawgeti(L, -1, static_cast<lua_Integer>(arrayIndex) + 1);
    } else {
        lua_pushnil(L);
    }
    ScriptValue result = fromStack(_engine, -1);
    lua_pop(L, 2);
    return result;
}

bool ScriptValueLuaWrapper::hasProperty(const QString& name) const {
    return !property(name).isUndefined();
}

void ScriptValueLuaWrapper::setProperty(const QString& name, const ScriptValue& value, const ScriptValue::PropertyFlags& flags) {
    Q_UNUSED(flags);
    if (!*_engineAlive) {
        return;
    }
    LuaLock lock(_engine->luaLock());
    lua_State* L = _engine->luaState();
    push();
    int objIdx = lua_gettop(L);
    if (lua_type(L, objIdx) == LUA_TTABLE) {
        lua_Integer index = _engine->isArrayAt(objIdx) ? arrayIndexFromName(name) : -1;
        _engine->pushScriptValue(value);
        if (index > 0) {
            lua_rawseti(L, objIdx, index);
        } else {
            QByteArray key = name.toUtf8();
            lua_pushstring(L, key.constData());
            lua_insert(L, -2);
            lua_rawset(L, objIdx);
        }
    } else if (lua_type(L, objIdx) == LUA_TUSERDATA) {
        _engine->pushScriptValue(value);
        ScriptObjectLuaProxy::setProperty(_engine, objIdx, name, -1);
    }
    lua_settop(L, objIdx - 1);
}

void ScriptValueLuaWrapper::setProperty(quint32 arrayIndex, const ScriptValue& value, const ScriptValue::PropertyFlags& flags) {
    Q_UNUSED(flags);
    if (!*_engineAlive) {
        return;
    }
    LuaLock lock(_engine->luaLock());
    lua_State* L = _engine->luaState();
    push();
    if (lua_type(L, -1) == LUA_TTABLE) {
        _engine->pushScriptValue(value);
        lua_rawseti(L, -2, static_cast<lua_Integer>(arrayIndex) + 1);
    }
    lua_pop(L, 1);
}

QList<QString> ScriptValueLuaWrapper::getPropertyNames() const {
    QList<QString> names;
    if (!*_engineAlive) {
        return names;
    }
    LuaLock lock(_engine->luaLock());
    lua_State* L = _engine->luaState();
    push();
    int objIdx = lua_gettop(L);
    if (lua_type(L, objIdx) == LUA_TTABLE) {
        if (_engine->isArrayAt(objIdx)) {
            lua_Unsigned length = lua_rawlen(L, objIdx);
            for (lua_Unsigned i = 0; i < length; ++i) {
                names.append(QString::number(i));
            }
        } else {
            lua_pushnil(L);
            while (lua_next(L, objIdx)) {
                lua_pop(L, 1);
                if (lua_type(L, -1) == LUA_TSTRING || lua_type(L, -1) == LUA_TNUMBER) {
                    lua_pushvalue(L, -1);
                    names.append(_engine->luaValueToString(-1));
                    lua_pop(L, 1);
                }
            }
        }
    } else if (lua_type(L, objIdx) == LUA_TUSERDATA) {
        names = ScriptObjectLuaProxy::propertyNames(_engine, objIdx);
    }
    lua_settop(L, objIdx - 1);
    return names;
}

// --- conversions ---

bool ScriptValueLuaWrapper::toBool() const {
    if (!*_engineAlive) {
        return false;
    }
    LuaLock lock(_engine->luaLock());
    lua_State* L = _engine->luaState();
    push();
    bool result;
    switch (lua_type(L, -1)) {
        case LUA_TNIL:
            result = false;
            break;
        case LUA_TBOOLEAN:
            result = lua_toboolean(L, -1);
            break;
        case LUA_TNUMBER: {
            double value = lua_tonumber(L, -1);
            result = value != 0.0 && !std::isnan(value);
            break;
        }
        case LUA_TSTRING:
            result = lua_rawlen(L, -1) > 0;
            break;
        case LUA_TLIGHTUSERDATA:
            result = !_engine->isNullAt(-1);
            break;
        default:
            result = true;
            break;
    }
    lua_pop(L, 1);
    return result;
}

double ScriptValueLuaWrapper::toNumber() const {
    if (!*_engineAlive) {
        return qQNaN();
    }
    LuaLock lock(_engine->luaLock());
    lua_State* L = _engine->luaState();
    push();
    double result;
    switch (lua_type(L, -1)) {
        case LUA_TNUMBER:
            result = lua_tonumber(L, -1);
            break;
        case LUA_TBOOLEAN:
            result = lua_toboolean(L, -1) ? 1.0 : 0.0;
            break;
        case LUA_TSTRING: {
            bool ok = false;
            result = _engine->luaValueToString(-1).trimmed().toDouble(&ok);
            if (!ok) {
                result = qQNaN();
            }
            break;
        }
        case LUA_TLIGHTUSERDATA:
            result = _engine->isNullAt(-1) ? 0.0 : qQNaN();
            break;
        default:
            result = qQNaN();
            break;
    }
    lua_pop(L, 1);
    return result;
}

double ScriptValueLuaWrapper::toInteger() const {
    double value = toNumber();
    return std::isnan(value) ? 0.0 : std::trunc(value);
}

qint32 ScriptValueLuaWrapper::toInt32() const {
    double value = toInteger();
    return static_cast<qint32>(static_cast<qint64>(value));
}

quint32 ScriptValueLuaWrapper::toUInt32() const {
    double value = toInteger();
    return static_cast<quint32>(static_cast<qint64>(value));
}

quint16 ScriptValueLuaWrapper::toUInt16() const {
    return static_cast<quint16>(toUInt32());
}

QString ScriptValueLuaWrapper::toString() const {
    if (!*_engineAlive) {
        return QString();
    }
    LuaLock lock(_engine->luaLock());
    push();
    QString result = _engine->luaValueToString(-1);
    lua_pop(_engine->luaState(), 1);
    return result;
}

QString ScriptValueLuaWrapper::repr() const {
    return toString();
}

QVariant ScriptValueLuaWrapper::toVariant() const {
    if (!*_engineAlive) {
        return QVariant();
    }
    LuaLock lock(_engine->luaLock());
    push();
    QVariant dest;
    _engine->castValueToVariant(-1, dest, QMetaType::UnknownType);
    lua_pop(_engine->luaState(), 1);
    return dest;
}

QObject* ScriptValueLuaWrapper::toQObject() const {
    if (!*_engineAlive) {
        return nullptr;
    }
    LuaLock lock(_engine->luaLock());
    push();
    QObject* object = _engine->qobjectAt(-1);
    lua_pop(_engine->luaState(), 1);
    return object;
}

// ---------------------------------------------------------------------------------------------
// ScriptContextLua

ScriptContextLua::ScriptContextLua(ScriptEngineLua* engine, const ScriptValueList& arguments, const ScriptValue& thisObject,
                                   std::shared_ptr<ScriptContextLua> parent, const QString& functionName,
                                   ScriptFunctionContext::FunctionType type) :
    _engine(engine), _arguments(arguments), _thisObject(thisObject), _parent(parent), _functionName(functionName),
    _functionType(type) {
}

ScriptValue ScriptContextLua::argument(int index) const {
    if (index < 0 || index >= _arguments.size()) {
        return _engine->undefinedValue();
    }
    return _arguments[index];
}

QStringList ScriptContextLua::backtrace() const {
    LuaLock lock(_engine->luaLock());
    return _engine->luaBacktrace();
}

int ScriptContextLua::currentLineNumber() const {
    LuaLock lock(_engine->luaLock());
    QString fileName;
    int line;
    _engine->currentLocation(fileName, line);
    return line;
}

QString ScriptContextLua::currentFileName() const {
    LuaLock lock(_engine->luaLock());
    QString fileName;
    int line;
    _engine->currentLocation(fileName, line);
    return fileName;
}

ScriptValue ScriptContextLua::callee() const {
    return _engine->undefinedValue();
}

ScriptEnginePointer ScriptContextLua::engine() const {
    return _engine->shared_from_this();
}

ScriptFunctionContextPointer ScriptContextLua::functionContext() const {
    return std::const_pointer_cast<ScriptContextLua>(shared_from_this());
}

ScriptContextPointer ScriptContextLua::parentContext() const {
    return _parent.lock();
}

ScriptValue ScriptContextLua::throwError(const QString& text) {
    ScriptValue error = _engine->makeError(_engine->newValue(text));
    _engine->setPendingThrow(error);
    return error;
}

ScriptValue ScriptContextLua::throwValue(const ScriptValue& value) {
    _engine->setPendingThrow(value);
    return value;
}

// ---------------------------------------------------------------------------------------------
// ScriptProgramLua

ScriptProgramLua* ScriptProgramLua::unwrap(const ScriptProgramPointer& program) {
    return dynamic_cast<ScriptProgramLua*>(program.get());
}

ScriptSyntaxCheckResultPointer ScriptProgramLua::checkSyntax() {
    LuaLock lock(_engine->luaLock());
    lua_State* L = _engine->luaState();
    QByteArray source = _sourceCode.toUtf8();
    QByteArray chunkName = ("@" + _fileName).toUtf8();
    if (luaL_loadbuffer(L, source.constData(), source.size(), chunkName.constData()) == LUA_OK) {
        lua_pop(L, 1);
        return std::make_shared<ScriptSyntaxCheckResultLua>(ScriptSyntaxCheckResult::Valid);
    }
    QString message = QString::fromUtf8(lua_tostring(L, -1));
    lua_pop(L, 1);
    auto error = _engine->exceptionFromLuaError(message, _fileName);
    // "<eof>" errors mean the source is incomplete rather than wrong (useful for consoles)
    auto state = message.contains("<eof>") ? ScriptSyntaxCheckResult::Intermediate : ScriptSyntaxCheckResult::Error;
    return std::make_shared<ScriptSyntaxCheckResultLua>(state, error->errorMessage, error->errorLine);
}
