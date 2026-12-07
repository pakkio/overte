//
//  ScriptObjectLuaProxy.h
//  libraries/script-engine/src/lua
//
//  Exposes QObjects to Lua through Qt's meta-object system: properties, invokable methods and
//  slots (with overload resolution), and signals with connect/disconnect.
//
//  Copyright 2026 Overte e.V.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//  SPDX-License-Identifier: Apache-2.0
//

#ifndef hifi_ScriptObjectLuaProxy_h
#define hifi_ScriptObjectLuaProxy_h

#include <memory>

#include <QtCore/QHash>
#include <QtCore/QList>
#include <QtCore/QMetaMethod>
#include <QtCore/QPointer>
#include <QtCore/QString>

#include "../ScriptEngine.h"
#include "LuaIncludes.h"

class ScriptEngineLua;
class ScriptSignalLuaProxy;

// What Lua can reach on one QObject class (cached per class and wrap options).
struct LuaClassInfo {
    struct MethodDef {
        QList<QMetaMethod> overloads;
        int maxParams { 0 };
    };
    QHash<QByteArray, int> properties;      // name -> property index
    QHash<QByteArray, MethodDef> methods;   // name -> overloads
    QHash<QByteArray, QMetaMethod> signalDefs;  // name -> signal with the most parameters
    QList<QByteArray> names;                 // enumeration order
};

// Lives inside a Lua full userdata; owns nothing in Lua except through the userdata itself.
class ScriptObjectLuaProxy final {
public:
    ScriptObjectLuaProxy(ScriptEngineLua* engine, QObject* object, bool ownsObject,
                         const ScriptEngine::QObjectWrapOptions& options);
    ~ScriptObjectLuaProxy();

    QObject* object() const { return _object; }
    ScriptEngineLua* engine() const { return _engine; }
    const LuaClassInfo& classInfo() const { return *_classInfo; }
    QString fullName(const QByteArray& member) const;

    // --- entry points used by ScriptEngineLua / ScriptValueLuaWrapper (caller holds the Lua lock) ---
    static void registerMetatables(ScriptEngineLua* engine);
    static void pushQObject(ScriptEngineLua* engine, QObject* object, ScriptEngine::ValueOwnership ownership,
                            const ScriptEngine::QObjectWrapOptions& options);
    static ScriptObjectLuaProxy* proxyAt(ScriptEngineLua* engine, int idx);
    static void pushVariant(ScriptEngineLua* engine, const QVariant& value, int metaTypeId);
    static bool variantAt(ScriptEngineLua* engine, int idx, QVariant& out);

    // Pushes the member `name` of the QObject (or prototyped variant) userdata at idx; nil if none.
    static void getProperty(ScriptEngineLua* engine, int idx, const QString& name);
    // Assigns the value at valueIdx to member `name` of the userdata at idx.
    static void setProperty(ScriptEngineLua* engine, int idx, const QString& name, int valueIdx);
    static QStringList propertyNames(ScriptEngineLua* engine, int idx);

    // Extra (script-assigned) fields of a QObject userdata, e.g. functions registered on "console".
    static void getExtraField(ScriptEngineLua* engine, int idx, const QString& name);
    static void setExtraField(ScriptEngineLua* engine, int idx, const QString& name, int valueIdx);

    static void disconnectSignalProxy(ScriptSignalLuaProxy* proxy);

    // Invokes the best overload of `method` with the Lua values at [firstArg, lastArg].
    // On success pushes the result and returns true; on failure pushes an error message and returns false.
    bool invoke(const LuaClassInfo::MethodDef& method, const QByteArray& name, int firstArg, int lastArg,
                int thisIdx);

    // Reads property `name` (by index) with `thisIdx` as Scriptable::thisObject(); pushes the value.
    bool readProperty(int propertyIndex, int thisIdx);
    bool writeProperty(int propertyIndex, int valueIdx);

    ScriptSignalLuaProxy* signalProxy(const QByteArray& name);

private:
    static int luaIndex(lua_State* L);
    static int luaNewIndex(lua_State* L);
    static int luaToString(lua_State* L);
    static int luaGC(lua_State* L);
    static int luaEq(lua_State* L);
    static int luaMethodTrampoline(lua_State* L);
    static int luaVariantIndex(lua_State* L);
    static int luaVariantGC(lua_State* L);
    static int luaVariantToString(lua_State* L);
    static int luaSignalIndex(lua_State* L);
    static int luaSignalConnect(lua_State* L);
    static int luaSignalDisconnect(lua_State* L);

    static void pushMember(ScriptEngineLua* engine, int udIdx, const QString& name);

    ScriptEngineLua* _engine;
    QPointer<QObject> _object;
    const bool _ownsObject;
    std::shared_ptr<LuaClassInfo> _classInfo;
    QHash<QByteArray, ScriptSignalLuaProxy*> _signalProxies;

    Q_DISABLE_COPY(ScriptObjectLuaProxy)
};

class ScriptSignalLuaProxyBase : public QObject {
    Q_OBJECT
};

// A dynamic slot connected to one signal; calls every Lua function connected to it.
class ScriptSignalLuaProxy final : public ScriptSignalLuaProxyBase {
public:
    ScriptSignalLuaProxy(ScriptEngineLua* engine, QObject* object, const QMetaMethod& meta);
    ~ScriptSignalLuaProxy();

    // Connection management; Lua values are given as stack indices (thisIdx may be 0 for none).
    bool connectLua(int thisIdx, int callbackIdx, int lifetimeIdx);
    bool disconnectLua(int thisIdx, int callbackIdx);
    void disconnectAll();
    QString fullName() const;
    int connectionCount() const { return _connections.size(); }

    virtual int qt_metacall(QMetaObject::Call call, int id, void** arguments) override;

private:
    struct Connection {
        int thisRef;      // LUA_NOREF when no `this`
        int callbackRef;
    };
    int findConnection(int thisIdx, int callbackIdx) const;
    void releaseConnection(const Connection& connection);

    ScriptEngineLua* _engine;
    QPointer<QObject> _object;
    const QMetaMethod _meta;
    const int _metaCallId;
    QList<Connection> _connections;
    int _lifetimeRef;  // keeps the object's userdata alive while something is connected
    bool _isConnected { false };
};

#endif  // hifi_ScriptObjectLuaProxy_h
