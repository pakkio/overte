//
//  ScriptEngineLua.h
//  libraries/script-engine/src/lua
//
//  Lua 5.4 implementation of the ScriptEngine interface. Scripts whose file name ends in
//  ".lua" run on this engine instead of V8, with the same scripting interfaces
//  (Entities, MyAvatar, Messages, Script, ...) exposed through Qt's meta-object system.
//
//  Copyright 2026 Overte e.V.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//  SPDX-License-Identifier: Apache-2.0
//

#ifndef hifi_ScriptEngineLua_h
#define hifi_ScriptEngineLua_h

#include <atomic>
#include <memory>

#include <QtCore/QHash>
#include <QtCore/QMetaEnum>
#include <QtCore/QMutex>
#include <QtCore/QQueue>
#include <QtCore/QReadWriteLock>
#include <QtCore/QRecursiveMutex>
#include <QtCore/QSet>

#include "../ScriptEngine.h"
#include "../ScriptException.h"
#include "LuaIncludes.h"

class ScriptContextLua;
class ScriptObjectLuaProxy;
class ScriptSignalLuaProxy;

using ScriptContextLuaPointer = std::shared_ptr<ScriptContextLua>;

// Holds the engine's Lua lock for a scope. Every access to the lua_State goes through one.
class LuaLock {
public:
    explicit LuaLock(QRecursiveMutex& mutex) : _mutex(mutex) { _mutex.lock(); }
    ~LuaLock() { _mutex.unlock(); }
private:
    QRecursiveMutex& _mutex;
    Q_DISABLE_COPY(LuaLock)
};

class ScriptEngineLua final : public ScriptEngine, public std::enable_shared_from_this<ScriptEngineLua> {
    Q_OBJECT

public:
    ScriptEngineLua(ScriptManager* manager = nullptr);
    virtual ~ScriptEngineLua();

    // True for script file names / URLs that should run on Lua (".lua", ignoring query and fragment).
    static bool isLuaScriptName(const QString& fileNameOrUrl);

public:  // ScriptEngine implementation
    virtual QString language() const override { return "lua"; }

    class ScriptEngineScopeGuardLua final : public ScriptEngineScopeGuard {
    public:
        explicit ScriptEngineScopeGuardLua(QRecursiveMutex& mutex) : _lock(mutex) {}
        ~ScriptEngineScopeGuardLua() override = default;
    private:
        LuaLock _lock;
    };
    std::unique_ptr<ScriptEngineScopeGuard> getScopeGuard() override;
    virtual void abortEvaluation() override;
    virtual void clearExceptions() override;
    virtual ScriptContext* currentContext() const override;
    Q_INVOKABLE virtual ScriptValue evaluate(const QString& program, const QString& fileName = QString()) override;
    Q_INVOKABLE virtual ScriptValue evaluate(const ScriptProgramPointer& program) override;
    Q_INVOKABLE virtual ScriptValue evaluateInClosure(const ScriptValue& locals, const ScriptProgramPointer& program) override;
    virtual ScriptValue globalObject() override;
    virtual bool hasUncaughtException() const override;
    virtual bool isEvaluating() const override;
    virtual ScriptValue checkScriptSyntax(ScriptProgramPointer program) override;
    virtual ScriptValue newArray(uint length = 0) override;
    virtual ScriptValue newArrayBuffer(const QByteArray& message) override;
    virtual ScriptValue newFunction(ScriptEngine::FunctionSignature fun, int length = 0) override;
    virtual ScriptValue newObject() override;
    virtual ScriptProgramPointer newProgram(const QString& sourceCode, const QString& fileName) override;
    virtual ScriptValue newQObject(QObject* object, ScriptEngine::ValueOwnership ownership = ScriptEngine::QtOwnership,
                                   const ScriptEngine::QObjectWrapOptions& options = ScriptEngine::QObjectWrapOptions()) override;
    virtual ScriptValue newValue(bool value) override;
    virtual ScriptValue newValue(int value) override;
    virtual ScriptValue newValue(uint value) override;
    virtual ScriptValue newValue(double value) override;
    virtual ScriptValue newValue(const QString& value) override;
    virtual ScriptValue newValue(const QLatin1String& value) override;
    virtual ScriptValue newValue(const char* value) override;
    virtual ScriptValue newVariant(const QVariant& value) override;
    virtual ScriptValue nullValue() override;
    virtual ScriptValue makeError(const ScriptValue& other, const QString& type = "Error") override;
    virtual bool raiseException(const QString& exception, const QString& reason = QString()) override;
    virtual bool raiseException(const ScriptValue& exception, const QString& reason = QString()) override;
    Q_INVOKABLE virtual void registerEnum(ScriptEngineScopeGuard* scopeGuard, const QString& enumName, QMetaEnum newEnum) override;
    Q_INVOKABLE virtual void registerFunction(ScriptEngineScopeGuard* scopeGuard, const QString& name,
                                              ScriptEngine::FunctionSignature fun, int numArguments = -1) override;
    Q_INVOKABLE virtual void registerFunction(ScriptEngineScopeGuard* scopeGuard, const QString& parent, const QString& name,
                                              ScriptEngine::FunctionSignature fun, int numArguments = -1) override;
    Q_INVOKABLE virtual void registerGetterSetter(ScriptEngineScopeGuard* scopeGuard, const QString& name,
                                                  ScriptEngine::FunctionSignature getter, ScriptEngine::FunctionSignature setter,
                                                  const QString& parent = QString("")) override;
    Q_INVOKABLE virtual void registerGlobalObject(ScriptEngineScopeGuard* scopeGuard, const QString& name, QObject* object,
                                                  ScriptEngine::ValueOwnership = ScriptEngine::QtOwnership) override;
    virtual void setDefaultPrototype(int metaTypeId, const ScriptValue& prototype) override;
    virtual void setObjectName(const QString& name) override;
    virtual bool setProperty(const char* name, const QVariant& value) override;
    virtual void setProcessEventsInterval(int interval) override;
    virtual QThread* thread() const override;
    virtual void setThread(QThread* thread) override;
    virtual ScriptValue undefinedValue() override;
    virtual std::shared_ptr<ScriptException> uncaughtException() const override;
    virtual void updateMemoryCost(const qint64& deltaSize) override;
    virtual void requestCollectGarbage() override;
    virtual void processEvents() override;
    virtual void compileTest() override;
    virtual QString scriptValueDebugDetails(const ScriptValue& value) override;
    virtual QString scriptValueDebugListMembers(const ScriptValue& value) override;
    virtual void logBacktrace(const QString& title = QString("")) override;
    virtual ScriptEngineMemoryStatistics getMemoryUsageStatistics() override;
    virtual void startCollectingObjectStatistics() override {}
    virtual void dumpHeapObjectStatistics() override {}
    virtual void startProfiling() override {}
    virtual void stopProfilingAndSave() override {}
    virtual void perManagerLoopIterationCleanup() override;
    virtual void disconnectSignalProxies() override;
    virtual ScriptValue create(int type, const void* ptr) override;
    virtual QVariant convert(const ScriptValue& value, int typeId) override;
    virtual void registerCustomType(int type, ScriptEngine::MarshalFunction marshalFunc,
                                    ScriptEngine::DemarshalFunction demarshalFunc) override;
    virtual QStringList getCurrentScriptURLs() const override;

public:  // Lua-side API used by the wrapper and proxy classes. Callers must hold luaLock().
    lua_State* luaState() const { return _L; }
    QRecursiveMutex& luaLock() { return _luaLock; }
    const std::shared_ptr<std::atomic<bool>>& aliveFlag() const { return _alive; }

    // values <-> Lua stack
    void pushScriptValue(const ScriptValue& value);
    ScriptValue valueFromStack(int idx);
    void pushVariant(const QVariant& value);  // castVariantToValue
    bool castValueToVariant(int idx, QVariant& dest, int destTypeId);
    int computeCastPenalty(int idx, int destTypeId);
    QString valueType(int idx);
    void pushNull();
    bool isNullAt(int idx);
    bool isArrayAt(int idx);
    bool isErrorAt(int idx);
    void pushErrorMetatable();
    void pushNewArray(int sizeHint = 0);
    void pushDataTable();  // weak-keyed side table for ScriptValue::data()
    QString luaValueToString(int idx);

    // QObject userdata
    void pushQObject(QObject* object, ScriptEngine::ValueOwnership ownership = ScriptEngine::QtOwnership,
                     const ScriptEngine::QObjectWrapOptions& options = ScriptEngine::QObjectWrapOptions());
    QObject* qobjectAt(int idx);
    ScriptObjectLuaProxy* objectProxyAt(int idx);
    bool variantAt(int idx, QVariant& out);  // prototyped QVariant userdata
    void pushPrototypedVariant(const QVariant& value, int prototypeIndex);
    bool prototypeFor(int metaTypeId) const;
    void pushPrototypeObject(int metaTypeId);

    // calls and errors
    // Calls the function pushed below its `nargs` arguments, with a traceback message handler.
    // On success leaves one result on the stack and returns true; on failure leaves nothing,
    // reports the error to the ScriptManager, records it as the uncaught exception and returns false.
    bool protectedCall(int nargs, const QString& what);
    void pushTraceback();  // pushes the message handler used by protectedCall
    void reportScriptError(const QString& message, const QString& fileName, int lineNumber);
    void setUncaughtException(std::shared_ptr<ScriptException> exception);
    std::shared_ptr<ScriptException> exceptionFromLuaError(const QString& message, const QString& info);
    QStringList luaBacktrace(int startLevel = 0) const;
    void currentLocation(QString& fileName, int& lineNumber) const;

    // native-call contexts (for Scriptable::context())
    ScriptContextLuaPointer pushContext(ScriptContextLuaPointer context);
    void popContext();
    ScriptContextLuaPointer currentContextPointer() const;

    // pending exception raised by native code (ScriptContext::throwError, raiseException)
    bool hasPendingThrow() const { return _pendingThrow.isValid(); }
    ScriptValue takePendingThrow();
    void setPendingThrow(const ScriptValue& value);

    // ScriptValue::call support: `this` for the next native trampoline invocation
    ScriptValue takeNativeThis();
    void setNativeThis(const ScriptValue& value) { _nativeThis = value; }

    // registry references released from other threads, drained on the engine thread
    void enqueueRefRelease(int ref);
    void drainRefReleases();

    void registerSignalProxy(ScriptSignalLuaProxy* proxy);
    void unregisterSignalProxy(ScriptSignalLuaProxy* proxy);

    ScriptEngine::DemarshalFunction demarshalFor(int typeId) const;
    ScriptEngine::MarshalFunction marshalFor(int typeId) const;

    static ScriptEngineLua* fromState(lua_State* L);

private:
    void openLibraries();
    void installGlobals();
    void registerSystemTypes();
    void pinCustomTypes();
    void installJson();
    bool resolveParent(const QString& path, bool create);  // pushes the parent object or returns false
    ScriptValue runChunk(const QString& sourceCode, const QString& fileName, const ScriptValue* locals);

    lua_State* _L { nullptr };
    QRecursiveMutex _luaLock;
    std::shared_ptr<std::atomic<bool>> _alive { std::make_shared<std::atomic<bool>>(true) };

    struct CustomMarshal {
        ScriptEngine::MarshalFunction marshalFunc;
        ScriptEngine::DemarshalFunction demarshalFunc;
    };
    mutable QReadWriteLock _customTypeProtect { QReadWriteLock::Recursive };
    QHash<int, CustomMarshal> _customTypes;
    QHash<int, int> _customPrototypes;  // metaTypeId -> registry ref of prototype QObject value
    QSet<int> _pinnedTypes;             // converters owned by this engine (see pinCustomTypes)

    std::shared_ptr<ScriptException> _uncaughtException;
    ScriptValue _pendingThrow;
    ScriptValue _nativeThis;

    QList<ScriptContextLuaPointer> _contexts;
    int _evaluatingCounter { 0 };
    bool _abortRequested { false };

    QMutex _releaseQueueLock;
    QQueue<int> _releaseQueue;

    QSet<ScriptSignalLuaProxy*> _signalProxies;

    friend class ScriptObjectLuaProxy;
    friend class LuaStateSwitch;
};

#endif  // hifi_ScriptEngineLua_h
