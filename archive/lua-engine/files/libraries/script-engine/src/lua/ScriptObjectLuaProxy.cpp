//
//  ScriptObjectLuaProxy.cpp
//  libraries/script-engine/src/lua
//
//  Copyright 2026 Overte e.V.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//  SPDX-License-Identifier: Apache-2.0
//

#include "ScriptObjectLuaProxy.h"

#include <QtCore/QMutex>
#include <QtCore/QVector>

#include "../ScriptContext.h"
#include "../ScriptEngineLogging.h"
#include "../ScriptManager.h"
#include "LuaStateSwitch.h"
#include "ScriptEngineLua.h"
#include "ScriptValueLua.h"

static const char* QOBJECT_METATABLE = "ov.QObject";
static const char* VARIANT_METATABLE = "ov.Variant";
static const char* SIGNAL_METATABLE = "ov.Signal";
static char KEY_QOBJECT_CACHE;

// uservalue slots of a QObject userdata (a table): cached method closures, signal objects, extra fields
enum UserValueSlot { METHODS = 1, SIGNALS = 2, EXTRAS = 3 };

struct QObjectBox {
    ScriptObjectLuaProxy* proxy;
};

struct VariantBox {
    QVariant* value;
    int metaTypeId;
};

struct SignalBox {
    ScriptSignalLuaProxy* proxy;
};

Q_DECLARE_METATYPE(ScriptValue);

// ---------------------------------------------------------------------------------------------
// class metadata, shared by every engine (pure Qt meta-object data)

static std::shared_ptr<LuaClassInfo> classInfoFor(const QMetaObject* metaObject,
                                                  const ScriptEngine::QObjectWrapOptions& options) {
    static QMutex cacheLock;
    static QHash<QPair<const QMetaObject*, int>, std::shared_ptr<LuaClassInfo>> cache;

    QPair<const QMetaObject*, int> key(metaObject, static_cast<int>(options));
    QMutexLocker locker(&cacheLock);
    auto found = cache.find(key);
    if (found != cache.end()) {
        return found.value();
    }

    auto info = std::make_shared<LuaClassInfo>();

    int startIdx = (options & ScriptEngine::ExcludeSuperClassProperties) ? metaObject->propertyOffset() : 0;
    for (int idx = startIdx; idx < metaObject->propertyCount(); ++idx) {
        QMetaProperty prop = metaObject->property(idx);
        if (!prop.isScriptable()) {
            continue;
        }
        int metaTypeId = prop.userType();
        if (metaTypeId != QMetaType::UnknownType && (QMetaType(metaTypeId).flags() & QMetaType::PointerToQObject)) {
            continue;  // child objects are not exposed (same as the V8 engine)
        }
        info->properties.insert(prop.name(), idx);
        info->names.append(prop.name());
    }

    startIdx = (options & ScriptEngine::ExcludeSuperClassMethods) ? metaObject->methodOffset() : 0;
    for (int idx = startIdx; idx < metaObject->methodCount(); ++idx) {
        QMetaMethod method = metaObject->method(idx);
        if (method.access() == QMetaMethod::Private) {
            continue;
        }
        QByteArray name = method.name();
        switch (method.methodType()) {
            case QMetaMethod::Constructor:
                continue;
            case QMetaMethod::Signal: {
                if (name == "destroyed" || name == "objectNameChanged") {
                    continue;
                }
                auto existing = info->signalDefs.find(name);
                if (existing == info->signalDefs.end()) {
                    if (!info->methods.contains(name)) {
                        info->signalDefs.insert(name, method);
                        info->names.append(name);
                    }
                } else if (existing.value().parameterCount() < method.parameterCount()) {
                    existing.value() = method;
                }
                continue;
            }
            case QMetaMethod::Slot:
                if ((options & ScriptEngine::ExcludeSlots) || name == "deleteLater") {
                    continue;
                }
                break;
            default:
                break;
        }
        if (info->signalDefs.contains(name)) {
            continue;
        }
        auto& def = info->methods[name];
        if (def.overloads.isEmpty()) {
            info->names.append(name);
        }
        def.overloads.append(method);
        def.maxParams = std::max(def.maxParams, method.parameterCount());
    }

    cache.insert(key, info);
    return info;
}

// ---------------------------------------------------------------------------------------------
// ScriptObjectLuaProxy

ScriptObjectLuaProxy::ScriptObjectLuaProxy(ScriptEngineLua* engine, QObject* object, bool ownsObject,
                                           const ScriptEngine::QObjectWrapOptions& options) :
    _engine(engine), _object(object), _ownsObject(ownsObject),
    _classInfo(classInfoFor(object->metaObject(), options)) {
}

ScriptObjectLuaProxy::~ScriptObjectLuaProxy() {
    for (ScriptSignalLuaProxy* signal : _signalProxies) {
        delete signal;
    }
    _signalProxies.clear();
    if (_ownsObject && _object) {
        _object->deleteLater();
    }
}

QString ScriptObjectLuaProxy::fullName(const QByteArray& member) const {
    if (!_object) {
        return QString(member);
    }
    QString objectName = _object->objectName();
    if (!objectName.isEmpty()) {
        return QString("%1.%2").arg(objectName, QString(member));
    }
    return QString("%1::%2").arg(_object->metaObject()->className(), QString(member));
}

void ScriptObjectLuaProxy::registerMetatables(ScriptEngineLua* engine) {
    lua_State* L = engine->luaState();

    luaL_newmetatable(L, QOBJECT_METATABLE);
    lua_pushcfunction(L, luaIndex);
    lua_setfield(L, -2, "__index");
    lua_pushcfunction(L, luaNewIndex);
    lua_setfield(L, -2, "__newindex");
    lua_pushcfunction(L, luaToString);
    lua_setfield(L, -2, "__tostring");
    lua_pushcfunction(L, luaGC);
    lua_setfield(L, -2, "__gc");
    lua_pushcfunction(L, luaEq);
    lua_setfield(L, -2, "__eq");
    lua_pop(L, 1);

    luaL_newmetatable(L, VARIANT_METATABLE);
    lua_pushcfunction(L, luaVariantIndex);
    lua_setfield(L, -2, "__index");
    lua_pushcfunction(L, luaVariantToString);
    lua_setfield(L, -2, "__tostring");
    lua_pushcfunction(L, luaVariantGC);
    lua_setfield(L, -2, "__gc");
    lua_pop(L, 1);

    luaL_newmetatable(L, SIGNAL_METATABLE);
    lua_pushcfunction(L, luaSignalIndex);
    lua_setfield(L, -2, "__index");
    lua_pop(L, 1);

    // QObject* -> userdata, weak values so wrappers are collected when Lua drops them
    lua_newtable(L);
    lua_newtable(L);
    lua_pushstring(L, "v");
    lua_setfield(L, -2, "__mode");
    lua_setmetatable(L, -2);
    lua_rawsetp(L, LUA_REGISTRYINDEX, &KEY_QOBJECT_CACHE);
}

void ScriptObjectLuaProxy::pushQObject(ScriptEngineLua* engine, QObject* object, ScriptEngine::ValueOwnership ownership,
                                       const ScriptEngine::QObjectWrapOptions& options) {
    lua_State* L = engine->luaState();
    if (!object) {
        engine->pushNull();
        return;
    }

    lua_rawgetp(L, LUA_REGISTRYINDEX, &KEY_QOBJECT_CACHE);
    if (lua_rawgetp(L, -1, object) == LUA_TUSERDATA) {
        ScriptObjectLuaProxy* existing = proxyAt(engine, -1);
        if (existing && existing->object() == object) {
            lua_remove(L, -2);
            return;
        }
    }
    lua_pop(L, 1);

    bool owns = ownership == ScriptEngine::ScriptOwnership ||
                (ownership == ScriptEngine::AutoOwnership && object->parent() == nullptr);
    auto box = static_cast<QObjectBox*>(lua_newuserdatauv(L, sizeof(QObjectBox), 1));
    box->proxy = new ScriptObjectLuaProxy(engine, object, owns, options);
    luaL_setmetatable(L, QOBJECT_METATABLE);
    lua_createtable(L, 3, 0);
    for (int slot = METHODS; slot <= EXTRAS; ++slot) {
        lua_newtable(L);
        lua_rawseti(L, -2, slot);
    }
    lua_setiuservalue(L, -2, 1);

    lua_pushvalue(L, -1);
    lua_rawsetp(L, -3, object);  // cache[object] = userdata
    lua_remove(L, -2);
}

ScriptObjectLuaProxy* ScriptObjectLuaProxy::proxyAt(ScriptEngineLua* engine, int idx) {
    auto box = static_cast<QObjectBox*>(luaL_testudata(engine->luaState(), idx, QOBJECT_METATABLE));
    return box ? box->proxy : nullptr;
}

// pushes uservalue[slot] of the QObject userdata at idx
static void pushUserValueSlot(lua_State* L, int idx, int slot) {
    lua_getiuservalue(L, idx, 1);
    lua_rawgeti(L, -1, slot);
    lua_remove(L, -2);
}

void ScriptObjectLuaProxy::getExtraField(ScriptEngineLua* engine, int idx, const QString& name) {
    lua_State* L = engine->luaState();
    idx = lua_absindex(L, idx);
    pushUserValueSlot(L, idx, EXTRAS);
    QByteArray key = name.toUtf8();
    lua_getfield(L, -1, key.constData());
    lua_remove(L, -2);
}

void ScriptObjectLuaProxy::setExtraField(ScriptEngineLua* engine, int idx, const QString& name, int valueIdx) {
    lua_State* L = engine->luaState();
    idx = lua_absindex(L, idx);
    valueIdx = lua_absindex(L, valueIdx);
    pushUserValueSlot(L, idx, EXTRAS);
    lua_pushvalue(L, valueIdx);
    QByteArray key = name.toUtf8();
    lua_setfield(L, -2, key.constData());
    lua_pop(L, 1);
}

void ScriptObjectLuaProxy::pushMember(ScriptEngineLua* engine, int udIdx, const QString& name) {
    lua_State* L = engine->luaState();
    udIdx = lua_absindex(L, udIdx);
    ScriptObjectLuaProxy* proxy = proxyAt(engine, udIdx);
    if (!proxy || !proxy->_object) {
        lua_pushnil(L);
        return;
    }
    QByteArray key = name.toUtf8();

    // fields assigned from script or registered natively (e.g. console.log) take precedence
    getExtraField(engine, udIdx, name);
    if (!lua_isnil(L, -1)) {
        return;
    }
    lua_pop(L, 1);

    const LuaClassInfo& info = proxy->classInfo();
    auto prop = info.properties.find(key);
    if (prop != info.properties.end()) {
        proxy->readProperty(prop.value(), udIdx);
        return;
    }

    if (info.methods.contains(key)) {
        pushUserValueSlot(L, udIdx, METHODS);
        if (lua_getfield(L, -1, key.constData()) != LUA_TFUNCTION) {
            lua_pop(L, 1);
            lua_pushvalue(L, udIdx);
            lua_pushstring(L, key.constData());
            lua_pushcclosure(L, luaMethodTrampoline, 2);
            lua_pushvalue(L, -1);
            lua_setfield(L, -3, key.constData());
        }
        lua_remove(L, -2);
        return;
    }

    if (info.signalDefs.contains(key)) {
        pushUserValueSlot(L, udIdx, SIGNALS);
        if (lua_getfield(L, -1, key.constData()) != LUA_TUSERDATA) {
            lua_pop(L, 1);
            auto box = static_cast<SignalBox*>(lua_newuserdatauv(L, sizeof(SignalBox), 1));
            box->proxy = proxy->signalProxy(key);
            luaL_setmetatable(L, SIGNAL_METATABLE);
            lua_pushvalue(L, udIdx);
            lua_setiuservalue(L, -2, 1);  // the signal keeps its object alive
            lua_pushvalue(L, -1);
            lua_setfield(L, -3, key.constData());
        }
        lua_remove(L, -2);
        return;
    }

    QVariant dynamicProperty = proxy->_object->property(key.constData());
    if (dynamicProperty.isValid()) {
        engine->pushVariant(dynamicProperty);
        return;
    }
    lua_pushnil(L);
}

void ScriptObjectLuaProxy::getProperty(ScriptEngineLua* engine, int idx, const QString& name) {
    lua_State* L = engine->luaState();
    idx = lua_absindex(L, idx);
    if (proxyAt(engine, idx)) {
        pushMember(engine, idx, name);
        return;
    }
    auto variantBox = static_cast<VariantBox*>(luaL_testudata(L, idx, VARIANT_METATABLE));
    if (variantBox) {
        engine->pushPrototypeObject(variantBox->metaTypeId);
        int protoIdx = lua_gettop(L);
        ScriptObjectLuaProxy* proto = proxyAt(engine, protoIdx);
        int propertyIndex = proto ? proto->classInfo().properties.value(name.toUtf8(), -1) : -1;
        if (propertyIndex >= 0) {
            proto->readProperty(propertyIndex, idx);  // `this` is the variant
        } else {
            pushMember(engine, protoIdx, name);
        }
        lua_remove(L, protoIdx);
        return;
    }
    lua_pushnil(L);
}

void ScriptObjectLuaProxy::setProperty(ScriptEngineLua* engine, int idx, const QString& name, int valueIdx) {
    lua_State* L = engine->luaState();
    idx = lua_absindex(L, idx);
    valueIdx = lua_absindex(L, valueIdx);
    ScriptObjectLuaProxy* proxy = proxyAt(engine, idx);
    if (!proxy || !proxy->_object) {
        return;
    }
    auto prop = proxy->classInfo().properties.find(name.toUtf8());
    if (prop != proxy->classInfo().properties.end()) {
        proxy->writeProperty(prop.value(), valueIdx);
        return;
    }
    setExtraField(engine, idx, name, valueIdx);
}

QStringList ScriptObjectLuaProxy::propertyNames(ScriptEngineLua* engine, int idx) {
    QStringList names;
    lua_State* L = engine->luaState();
    idx = lua_absindex(L, idx);
    ScriptObjectLuaProxy* proxy = proxyAt(engine, idx);
    if (!proxy) {
        return names;
    }
    for (const QByteArray& name : proxy->classInfo().names) {
        names.append(QString(name));
    }
    pushUserValueSlot(L, idx, EXTRAS);
    lua_pushnil(L);
    while (lua_next(L, -2)) {
        lua_pop(L, 1);
        if (lua_type(L, -1) == LUA_TSTRING) {
            QString name = QString::fromUtf8(lua_tostring(L, -1));
            if (!names.contains(name)) {
                names.append(name);
            }
        }
    }
    lua_pop(L, 1);
    return names;
}

bool ScriptObjectLuaProxy::readProperty(int propertyIndex, int thisIdx) {
    lua_State* L = _engine->luaState();
    thisIdx = lua_absindex(L, thisIdx);
    QObject* object = _object;
    if (!object) {
        lua_pushnil(L);
        return false;
    }
    QMetaProperty prop = object->metaObject()->property(propertyIndex);
    QVariant value;
    {
        auto context = std::make_shared<ScriptContextLua>(_engine, ScriptValueList(),
                                                          ScriptValueLuaWrapper::fromStack(_engine, thisIdx),
                                                          _engine->currentContextPointer(), prop.name(),
                                                          ScriptFunctionContext::QtPropertyFunction);
        _engine->pushContext(context);
        ScriptContextGuard guard(context.get());
        value = prop.read(object);
        _engine->popContext();
    }
    _engine->pushVariant(value);
    return true;
}

bool ScriptObjectLuaProxy::writeProperty(int propertyIndex, int valueIdx) {
    QObject* object = _object;
    if (!object) {
        return false;
    }
    QMetaProperty prop = object->metaObject()->property(propertyIndex);
    if (!prop.isWritable()) {
        qCDebug(scriptengine) << "ScriptEngineLua: property" << fullName(prop.name()) << "is read-only";
        return false;
    }
    QVariant value;
    if (!_engine->castValueToVariant(valueIdx, value, prop.userType())) {
        qCDebug(scriptengine) << "ScriptEngineLua: cannot convert" << _engine->valueType(valueIdx) << "for property"
                              << fullName(prop.name());
        return false;
    }
    return prop.write(object, value);
}

ScriptSignalLuaProxy* ScriptObjectLuaProxy::signalProxy(const QByteArray& name) {
    auto found = _signalProxies.find(name);
    if (found != _signalProxies.end()) {
        return found.value();
    }
    auto proxy = new ScriptSignalLuaProxy(_engine, _object, _classInfo->signalDefs.value(name));
    _signalProxies.insert(name, proxy);
    return proxy;
}

void ScriptObjectLuaProxy::disconnectSignalProxy(ScriptSignalLuaProxy* proxy) {
    proxy->disconnectAll();
}

// --- method calls ---

bool ScriptObjectLuaProxy::invoke(const LuaClassInfo::MethodDef& method, const QByteArray& name, int firstArg, int lastArg,
                                  int thisIdx) {
    lua_State* L = _engine->luaState();
    thisIdx = lua_absindex(L, thisIdx);
    QObject* qobject = _object;
    if (!qobject) {
        lua_pushstring(L, "Referencing deleted native object");
        return false;
    }

    const int scriptNumArgs = std::max(0, lastArg - firstArg + 1);
    const int numArgs = std::min(scriptNumArgs, method.maxParams);
    const int scriptValueTypeId = qMetaTypeId<ScriptValue>();
    const int numMetas = method.overloads.size();

    QVector<QList<ScriptValue>> scriptArgLists(numMetas);
    QVector<QVector<QGenericArgument>> genArgs(numMetas);
    QVector<QList<QVariant>> varArgLists(numMetas);
    bool isValidMetaSelected = false;
    int bestMeta = 0;
    int bestPenalty = 0;
    int failureMeta = -1;
    int failureCount = 0;

    for (int i = 0; i < numMetas; ++i) {
        const QMetaMethod& meta = method.overloads[i];
        if (meta.parameterCount() != numArgs) {
            continue;
        }
        genArgs[i].resize(10);
        int penalty = 0;
        int failures = 0;
        for (int arg = 0; arg < numArgs; ++arg) {
            int argIdx = firstArg + arg;
            int typeId = meta.parameterType(arg);
            if (typeId == scriptValueTypeId) {
                scriptArgLists[i].append(ScriptValueLuaWrapper::fromStack(_engine, argIdx));
                genArgs[i][arg] = Q_ARG(ScriptValue, scriptArgLists[i].back());
            } else if (typeId == QMetaType::QVariant) {
                QVariant value;
                if (!_engine->castValueToVariant(argIdx, value, typeId)) {
                    ++failures;
                } else {
                    varArgLists[i].append(value);
                    genArgs[i][arg] = Q_ARG(QVariant, varArgLists[i].back());
                }
            } else {
                QVariant value;
                if (!_engine->castValueToVariant(argIdx, value, typeId)) {
                    ++failures;
                } else {
                    varArgLists[i].append(value);
                    const QVariant& converted = varArgLists[i].back();
                    penalty += _engine->computeCastPenalty(argIdx, typeId);
                    genArgs[i][arg] = QGenericArgument(QMetaType::typeName(converted.userType()),
                                                       const_cast<void*>(converted.constData()));
                }
            }
        }
        if (failures) {
            if (!failureCount || failures < failureCount) {
                failureCount = failures;
                failureMeta = i;
            }
            continue;
        }
        if (!isValidMetaSelected || penalty < bestPenalty) {
            isValidMetaSelected = true;
            bestMeta = i;
            bestPenalty = penalty;
        }
    }

    if (!isValidMetaSelected) {
        QString message;
        if (failureMeta < 0) {
            message = QString("Native call of %1 failed: unexpected parameter count (%2 given)")
                          .arg(fullName(name)).arg(scriptNumArgs);
        } else {
            const QMetaMethod& meta = method.overloads[failureMeta];
            message = QString("Native call of %1 failed: could not convert the arguments").arg(fullName(name));
            for (int arg = 0; arg < numArgs; ++arg) {
                QVariant value;
                int typeId = meta.parameterType(arg);
                if (typeId != scriptValueTypeId && !_engine->castValueToVariant(firstArg + arg, value, typeId)) {
                    message = QString("Native call of %1 failed: cannot convert parameter %2 from %3 to %4")
                                  .arg(fullName(name)).arg(arg + 1)
                                  .arg(_engine->valueType(firstArg + arg), QString(QMetaType::typeName(typeId)));
                    break;
                }
            }
        }
        QByteArray utf8 = message.toUtf8();
        lua_pushstring(L, utf8.constData());
        return false;
    }

    const QMetaMethod& meta = method.overloads[bestMeta];
    QVector<QGenericArgument>& args = genArgs[bestMeta];
    int returnTypeId = meta.returnType();
    if (returnTypeId == QMetaType::UnknownType) {
        QByteArray utf8 = QString("Cannot call native function %1, its return value has not been registered with Qt")
                              .arg(fullName(name)).toUtf8();
        lua_pushstring(L, utf8.constData());
        return false;
    }

    ScriptValueList contextArgs;
    for (int arg = 0; arg < scriptNumArgs; ++arg) {
        contextArgs.append(ScriptValueLuaWrapper::fromStack(_engine, firstArg + arg));
    }
    auto context = std::make_shared<ScriptContextLua>(_engine, contextArgs, ScriptValueLuaWrapper::fromStack(_engine, thisIdx),
                                                      _engine->currentContextPointer(), QString(name),
                                                      ScriptFunctionContext::QtFunction);
    bool success;
    QVariant returnValue;
    ScriptValue scriptReturnValue;
    _engine->pushContext(context);
    {
        ScriptContextGuard guard(context.get());
        if (returnTypeId == QMetaType::Void) {
            success = meta.invoke(qobject, Qt::DirectConnection, args[0], args[1], args[2], args[3], args[4], args[5],
                                  args[6], args[7], args[8], args[9]);
        } else if (returnTypeId == scriptValueTypeId) {
            success = meta.invoke(qobject, Qt::DirectConnection, Q_RETURN_ARG(ScriptValue, scriptReturnValue), args[0],
                                  args[1], args[2], args[3], args[4], args[5], args[6], args[7], args[8], args[9]);
        } else {
            returnValue = QVariant(returnTypeId, static_cast<void*>(nullptr));
            QGenericReturnArgument returnArg(meta.typeName(), const_cast<void*>(returnValue.constData()));
            success = meta.invoke(qobject, Qt::DirectConnection, returnArg, args[0], args[1], args[2], args[3], args[4],
                                  args[5], args[6], args[7], args[8], args[9]);
        }
    }
    _engine->popContext();

    if (_engine->hasPendingThrow()) {
        _engine->pushScriptValue(_engine->takePendingThrow());
        return false;
    }
    if (!success) {
        QByteArray utf8 = QString("Unexpected: Native call of %1 failed").arg(fullName(name)).toUtf8();
        lua_pushstring(L, utf8.constData());
        return false;
    }
    if (returnTypeId == QMetaType::Void) {
        lua_pushnil(L);
    } else if (returnTypeId == scriptValueTypeId) {
        _engine->pushScriptValue(scriptReturnValue);
    } else {
        _engine->pushVariant(returnValue);
    }
    return true;
}

// ---------------------------------------------------------------------------------------------
// Lua metamethods. Each one does its work inside a scope and calls lua_error() only after that
// scope has closed, so no C++ destructor is skipped even if Lua was compiled as C (longjmp).

int ScriptObjectLuaProxy::luaIndex(lua_State* L) {
    ScriptEngineLua* engine = ScriptEngineLua::fromState(L);
    {
        LuaStateSwitch stateSwitch(engine, L);
        if (lua_type(L, 2) != LUA_TSTRING) {
            lua_pushnil(L);
            return 1;
        }
        pushMember(engine, 1, QString::fromUtf8(lua_tostring(L, 2)));
    }
    return 1;
}

int ScriptObjectLuaProxy::luaNewIndex(lua_State* L) {
    ScriptEngineLua* engine = ScriptEngineLua::fromState(L);
    bool failed = false;
    {
        LuaStateSwitch stateSwitch(engine, L);
        ScriptObjectLuaProxy* proxy = proxyAt(engine, 1);
        if (!proxy || !proxy->_object) {
            lua_pushstring(L, "Referencing deleted native object");
            failed = true;
        } else if (lua_type(L, 2) != LUA_TSTRING) {
            lua_pushstring(L, "native object fields must have string names");
            failed = true;
        } else {
            QByteArray key = lua_tostring(L, 2);
            auto prop = proxy->classInfo().properties.find(key);
            if (prop != proxy->classInfo().properties.end()) {
                if (!proxy->writeProperty(prop.value(), 3)) {
                    QByteArray message = QString("cannot set %1 to a %2")
                                             .arg(proxy->fullName(key), engine->valueType(3)).toUtf8();
                    lua_pushstring(L, message.constData());
                    failed = true;
                }
            } else {
                setExtraField(engine, 1, QString::fromUtf8(key), 3);
            }
        }
    }
    if (failed) {
        return lua_error(L);
    }
    return 0;
}

int ScriptObjectLuaProxy::luaToString(lua_State* L) {
    ScriptEngineLua* engine = ScriptEngineLua::fromState(L);
    {
        LuaStateSwitch stateSwitch(engine, L);
        ScriptObjectLuaProxy* proxy = proxyAt(engine, 1);
        QByteArray text;
        if (!proxy || !proxy->_object) {
            text = "[deleted native object]";
        } else {
            QString name = proxy->_object->objectName();
            text = QString("[%1%2]").arg(proxy->_object->metaObject()->className(),
                                         name.isEmpty() ? QString() : " " + name).toUtf8();
        }
        lua_pushstring(L, text.constData());
    }
    return 1;
}

int ScriptObjectLuaProxy::luaGC(lua_State* L) {
    auto box = static_cast<QObjectBox*>(lua_touserdata(L, 1));
    if (box && box->proxy) {
        delete box->proxy;
        box->proxy = nullptr;
    }
    return 0;
}

int ScriptObjectLuaProxy::luaEq(lua_State* L) {
    ScriptEngineLua* engine = ScriptEngineLua::fromState(L);
    ScriptObjectLuaProxy* a = proxyAt(engine, 1);
    ScriptObjectLuaProxy* b = proxyAt(engine, 2);
    lua_pushboolean(L, a && b && a->_object == b->_object);
    return 1;
}

int ScriptObjectLuaProxy::luaMethodTrampoline(lua_State* L) {
    ScriptEngineLua* engine = ScriptEngineLua::fromState(L);
    bool ok = false;
    {
        LuaStateSwitch stateSwitch(engine, L);
        engine->takeNativeThis();  // methods are bound to their object
        const int top = lua_gettop(L);
        const int boundIdx = lua_upvalueindex(1);
        int firstArg = 1;
        int thisIdx = boundIdx;
        QVariant variant;
        if (top >= 1 && (lua_rawequal(L, 1, boundIdx) || engine->variantAt(1, variant))) {
            // obj:method(...) passes the object itself first; a prototyped variant is `this`
            thisIdx = 1;
            firstArg = 2;
        }
        ScriptObjectLuaProxy* proxy = proxyAt(engine, boundIdx);
        QByteArray name = lua_tostring(L, lua_upvalueindex(2));
        if (!proxy || !proxy->_object) {
            lua_pushstring(L, "Referencing deleted native object");
        } else {
            auto method = proxy->classInfo().methods.find(name);
            if (method == proxy->classInfo().methods.end()) {
                lua_pushstring(L, "unknown native method");
            } else {
                ok = proxy->invoke(method.value(), name, firstArg, top, thisIdx);
            }
        }
    }
    if (!ok) {
        return lua_error(L);
    }
    return 1;
}

// --- prototyped variants (e.g. AnimationPointer with an AnimationObject prototype) ---

void ScriptObjectLuaProxy::pushVariant(ScriptEngineLua* engine, const QVariant& value, int metaTypeId) {
    lua_State* L = engine->luaState();
    auto box = static_cast<VariantBox*>(lua_newuserdatauv(L, sizeof(VariantBox), 0));
    box->value = new QVariant(value);
    box->metaTypeId = metaTypeId;
    luaL_setmetatable(L, VARIANT_METATABLE);
}

bool ScriptObjectLuaProxy::variantAt(ScriptEngineLua* engine, int idx, QVariant& out) {
    auto box = static_cast<VariantBox*>(luaL_testudata(engine->luaState(), idx, VARIANT_METATABLE));
    if (!box || !box->value) {
        return false;
    }
    out = *box->value;
    return true;
}

int ScriptObjectLuaProxy::luaVariantIndex(lua_State* L) {
    ScriptEngineLua* engine = ScriptEngineLua::fromState(L);
    {
        LuaStateSwitch stateSwitch(engine, L);
        if (lua_type(L, 2) != LUA_TSTRING) {
            lua_pushnil(L);
            return 1;
        }
        getProperty(engine, 1, QString::fromUtf8(lua_tostring(L, 2)));
    }
    return 1;
}

int ScriptObjectLuaProxy::luaVariantGC(lua_State* L) {
    auto box = static_cast<VariantBox*>(lua_touserdata(L, 1));
    if (box && box->value) {
        delete box->value;
        box->value = nullptr;
    }
    return 0;
}

int ScriptObjectLuaProxy::luaVariantToString(lua_State* L) {
    auto box = static_cast<VariantBox*>(lua_touserdata(L, 1));
    QByteArray text = box && box->value ? QByteArray("[") + box->value->typeName() + "]" : QByteArray("[variant]");
    lua_pushstring(L, text.constData());
    return 1;
}

// --- signals ---

int ScriptObjectLuaProxy::luaSignalIndex(lua_State* L) {
    const char* key = lua_tostring(L, 2);
    if (key && (strcmp(key, "connect") == 0 || strcmp(key, "disconnect") == 0)) {
        lua_pushvalue(L, 1);
        lua_pushcclosure(L, strcmp(key, "connect") == 0 ? luaSignalConnect : luaSignalDisconnect, 1);
        return 1;
    }
    lua_pushnil(L);
    return 1;
}

// signal.connect(fn) / signal:connect(fn) / signal.connect(thisObject, fn)
static bool signalArguments(lua_State* L, int& thisIdx, int& callbackIdx) {
    int first = 1;
    if (lua_gettop(L) >= 1 && lua_rawequal(L, 1, lua_upvalueindex(1))) {
        first = 2;
    }
    int count = lua_gettop(L) - first + 1;
    if (count >= 2 && lua_type(L, first + 1) == LUA_TFUNCTION) {
        thisIdx = first;
        callbackIdx = first + 1;
    } else {
        thisIdx = 0;
        callbackIdx = first;
    }
    return lua_type(L, callbackIdx) == LUA_TFUNCTION;
}

int ScriptObjectLuaProxy::luaSignalConnect(lua_State* L) {
    ScriptEngineLua* engine = ScriptEngineLua::fromState(L);
    bool failed = false;
    {
        LuaStateSwitch stateSwitch(engine, L);
        auto box = static_cast<SignalBox*>(luaL_testudata(L, lua_upvalueindex(1), SIGNAL_METATABLE));
        int thisIdx = 0;
        int callbackIdx = 0;
        if (!box || !box->proxy) {
            lua_pushstring(L, "Referencing deleted native object");
            failed = true;
        } else if (!signalArguments(L, thisIdx, callbackIdx)) {
            lua_pushstring(L, "Function expected as argument to 'connect'");
            failed = true;
        } else {
            lua_getiuservalue(L, lua_upvalueindex(1), 1);  // the object's userdata
            int lifetimeIdx = lua_gettop(L);
            if (!box->proxy->connectLua(thisIdx, callbackIdx, lifetimeIdx)) {
                lua_pushstring(L, "Referencing deleted native object");
                failed = true;
            }
        }
    }
    if (failed) {
        return lua_error(L);
    }
    return 0;
}

int ScriptObjectLuaProxy::luaSignalDisconnect(lua_State* L) {
    ScriptEngineLua* engine = ScriptEngineLua::fromState(L);
    bool failed = false;
    {
        LuaStateSwitch stateSwitch(engine, L);
        auto box = static_cast<SignalBox*>(luaL_testudata(L, lua_upvalueindex(1), SIGNAL_METATABLE));
        int thisIdx = 0;
        int callbackIdx = 0;
        if (!box || !box->proxy) {
            lua_pushstring(L, "Referencing deleted native object");
            failed = true;
        } else if (!signalArguments(L, thisIdx, callbackIdx)) {
            lua_pushstring(L, "Function expected as argument to 'disconnect'");
            failed = true;
        } else {
            box->proxy->disconnectLua(thisIdx, callbackIdx);
        }
    }
    if (failed) {
        return lua_error(L);
    }
    return 0;
}

// ---------------------------------------------------------------------------------------------
// ScriptSignalLuaProxy

ScriptSignalLuaProxy::ScriptSignalLuaProxy(ScriptEngineLua* engine, QObject* object, const QMetaMethod& meta) :
    _engine(engine), _object(object), _meta(meta), _metaCallId(metaObject()->methodCount()), _lifetimeRef(LUA_NOREF) {
    _engine->registerSignalProxy(this);
}

ScriptSignalLuaProxy::~ScriptSignalLuaProxy() {
    disconnectAll();
    _engine->unregisterSignalProxy(this);
}

QString ScriptSignalLuaProxy::fullName() const {
    if (!_object) {
        return QString(_meta.name());
    }
    QString objectName = _object->objectName();
    if (!objectName.isEmpty()) {
        return QString("%1.%2").arg(objectName, QString(_meta.name()));
    }
    return QString("%1::%2").arg(_object->metaObject()->className(), QString(_meta.name()));
}

int ScriptSignalLuaProxy::findConnection(int thisIdx, int callbackIdx) const {
    lua_State* L = _engine->luaState();
    for (int i = 0; i < _connections.size(); ++i) {
        const Connection& connection = _connections[i];
        lua_rawgeti(L, LUA_REGISTRYINDEX, connection.callbackRef);
        bool sameCallback = lua_rawequal(L, -1, callbackIdx);
        lua_pop(L, 1);
        if (!sameCallback) {
            continue;
        }
        bool sameThis;
        if (connection.thisRef == LUA_NOREF) {
            sameThis = thisIdx == 0;
        } else {
            lua_rawgeti(L, LUA_REGISTRYINDEX, connection.thisRef);
            sameThis = thisIdx != 0 && lua_rawequal(L, -1, thisIdx);
            lua_pop(L, 1);
        }
        if (sameThis) {
            return i;
        }
    }
    return -1;
}

bool ScriptSignalLuaProxy::connectLua(int thisIdx, int callbackIdx, int lifetimeIdx) {
    lua_State* L = _engine->luaState();
    if (!_object) {
        return false;
    }
    thisIdx = thisIdx ? lua_absindex(L, thisIdx) : 0;
    callbackIdx = lua_absindex(L, callbackIdx);
    if (findConnection(thisIdx, callbackIdx) >= 0) {
        return true;  // already connected
    }
    Connection connection;
    if (thisIdx) {
        lua_pushvalue(L, thisIdx);
        connection.thisRef = luaL_ref(L, LUA_REGISTRYINDEX);
    } else {
        connection.thisRef = LUA_NOREF;
    }
    lua_pushvalue(L, callbackIdx);
    connection.callbackRef = luaL_ref(L, LUA_REGISTRYINDEX);
    _connections.append(connection);

    if (!_isConnected) {
        lua_pushvalue(L, lifetimeIdx);
        _lifetimeRef = luaL_ref(L, LUA_REGISTRYINDEX);
        _isConnected = QMetaObject::connect(_object, _meta.methodIndex(), this, _metaCallId);
        if (!_isConnected) {
            qCWarning(scriptengine) << "ScriptEngineLua: could not connect to" << fullName();
        }
    }
    return true;
}

void ScriptSignalLuaProxy::releaseConnection(const Connection& connection) {
    lua_State* L = _engine->luaState();
    if (!L) {
        return;
    }
    if (connection.thisRef != LUA_NOREF) {
        luaL_unref(L, LUA_REGISTRYINDEX, connection.thisRef);
    }
    luaL_unref(L, LUA_REGISTRYINDEX, connection.callbackRef);
}

bool ScriptSignalLuaProxy::disconnectLua(int thisIdx, int callbackIdx) {
    lua_State* L = _engine->luaState();
    thisIdx = thisIdx ? lua_absindex(L, thisIdx) : 0;
    callbackIdx = lua_absindex(L, callbackIdx);
    int found = findConnection(thisIdx, callbackIdx);
    if (found < 0) {
        return false;
    }
    releaseConnection(_connections[found]);
    _connections.removeAt(found);
    if (_connections.isEmpty()) {
        disconnectAll();
    }
    return true;
}

void ScriptSignalLuaProxy::disconnectAll() {
    for (const Connection& connection : _connections) {
        releaseConnection(connection);
    }
    _connections.clear();
    if (_isConnected) {
        if (_object) {
            QMetaObject::disconnect(_object, _meta.methodIndex(), this, _metaCallId);
        }
        _isConnected = false;
    }
    if (_lifetimeRef != LUA_NOREF && _engine->luaState()) {
        luaL_unref(_engine->luaState(), LUA_REGISTRYINDEX, _lifetimeRef);
    }
    _lifetimeRef = LUA_NOREF;
}

// Adapted from https://doc.qt.io/archives/qq/qq16-dynamicqobject.html (as in the V8 engine): a slot
// without a compile-time definition, receiving the signal's arguments as void* pointers.
int ScriptSignalLuaProxy::qt_metacall(QMetaObject::Call call, int id, void** arguments) {
    id = ScriptSignalLuaProxyBase::qt_metacall(call, id, arguments);
    if (id != 0 || call != QMetaObject::InvokeMetaMethod) {
        return id;
    }
    if (!*_engine->aliveFlag()) {
        return -1;
    }

    LuaLock lock(_engine->luaLock());
    lua_State* L = _engine->luaState();
    QList<Connection> connections = _connections;  // a handler may connect or disconnect
    const int numArgs = _meta.parameterCount();
    QList<QVariant> args;
    for (int arg = 0; arg < numArgs; ++arg) {
        args.append(QVariant(_meta.parameterType(arg), arguments[arg + 1]));
    }
    for (const Connection& connection : connections) {
        int top = lua_gettop(L);
        lua_rawgeti(L, LUA_REGISTRYINDEX, connection.callbackRef);
        int nargs = 0;
        if (connection.thisRef != LUA_NOREF) {
            lua_rawgeti(L, LUA_REGISTRYINDEX, connection.thisRef);
            ++nargs;
        }
        for (const QVariant& arg : args) {
            _engine->pushVariant(arg);
            ++nargs;
        }
        if (_engine->protectedCall(nargs, "Signal proxy " + fullName())) {
            lua_pop(L, 1);
        }
        lua_settop(L, top);
    }
    return -1;
}
