//
//  ScriptValueLua.h
//  libraries/script-engine/src/lua
//
//  ScriptValue, ScriptContext, ScriptProgram and ScriptValueIterator for the Lua engine.
//
//  Copyright 2026 Overte e.V.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//  SPDX-License-Identifier: Apache-2.0
//

#ifndef hifi_ScriptValueLua_h
#define hifi_ScriptValueLua_h

#include <atomic>
#include <memory>

#include <QtCore/QStringList>
#include <QtCore/QVector>

#include "../ScriptContext.h"
#include "../ScriptProgram.h"
#include "../ScriptValue.h"
#include "../ScriptValueIterator.h"

class ScriptEngineLua;

// A Lua value held through a registry reference. `nil` (JS undefined) needs no reference.
class ScriptValueLuaWrapper final : public ScriptValueProxy {
public:
    // Takes ownership of `ref` (from luaL_ref); LUA_NOREF / LUA_REFNIL mean nil.
    ScriptValueLuaWrapper(ScriptEngineLua* engine, int ref);
    virtual ~ScriptValueLuaWrapper();

    // Wraps a copy of the value at stack index `idx` (caller holds the Lua lock).
    static ScriptValue fromStack(ScriptEngineLua* engine, int idx);
    static ScriptValueLuaWrapper* unwrap(const ScriptValue& value);

    // Pushes the value onto the engine's stack (caller holds the Lua lock).
    void push() const;
    ScriptEngineLua* luaEngine() const { return _engine; }

public:  // ScriptValueProxy implementation
    virtual void enqueueRelease() override;
    virtual void release() override;
    virtual ScriptValueProxy* copy() const override;

    virtual ScriptValue call(const ScriptValue& thisObject = ScriptValue(),
                             const ScriptValueList& args = ScriptValueList()) override;
    virtual ScriptValue call(const ScriptValue& thisObject, const ScriptValue& arguments) override;
    virtual ScriptValue construct(const ScriptValueList& args = ScriptValueList()) override;
    virtual ScriptValue construct(const ScriptValue& arguments) override;
    virtual ScriptValue data() const override;
    virtual ScriptEnginePointer engine() const override;
    virtual bool equals(const ScriptValue& other) const override;
    virtual bool isArray() const override;
    virtual bool isBool() const override;
    virtual bool isError() const override;
    virtual bool isFunction() const override;
    virtual bool isNumber() const override;
    virtual bool isNull() const override;
    virtual bool isObject() const override;
    virtual bool isString() const override;
    virtual bool isUndefined() const override;
    virtual bool isValid() const override;
    virtual bool isVariant() const override;
    virtual ScriptValueIteratorPointer newIterator() const override;
    virtual ScriptValue property(const QString& name,
                                 const ScriptValue::ResolveFlags& mode = ScriptValue::ResolvePrototype) const override;
    virtual ScriptValue property(quint32 arrayIndex,
                                 const ScriptValue::ResolveFlags& mode = ScriptValue::ResolvePrototype) const override;
    virtual ScriptValue prototype() const override;
    virtual void setData(const ScriptValue& val) override;
    virtual bool hasProperty(const QString& name) const override;
    virtual void setProperty(const QString& name, const ScriptValue& value,
                             const ScriptValue::PropertyFlags& flags = ScriptValue::KeepExistingFlags) override;
    virtual void setProperty(quint32 arrayIndex, const ScriptValue& value,
                             const ScriptValue::PropertyFlags& flags = ScriptValue::KeepExistingFlags) override;
    virtual void setPrototype(const ScriptValue& prototype) override;
    virtual bool strictlyEquals(const ScriptValue& other) const override;
    virtual QList<QString> getPropertyNames() const override;

    virtual bool toBool() const override;
    virtual qint32 toInt32() const override;
    virtual double toInteger() const override;
    virtual double toNumber() const override;
    virtual QString toString() const override;
    virtual quint16 toUInt16() const override;
    virtual quint32 toUInt32() const override;
    virtual QVariant toVariant() const override;
    virtual QObject* toQObject() const override;
    virtual QString repr() const override;

private:
    int luaType() const;  // LUA_T* of the referenced value
    ScriptValue callWithList(const ScriptValue& thisObject, const ScriptValueList& args);

    ScriptEngineLua* _engine;
    std::shared_ptr<std::atomic<bool>> _engineAlive;
    int _ref;
};

// Context of a native (C++) function called from Lua: its arguments and `this`.
class ScriptContextLua final : public ScriptContext,
                               public ScriptFunctionContext,
                               public std::enable_shared_from_this<ScriptContextLua> {
public:
    ScriptContextLua(ScriptEngineLua* engine, const ScriptValueList& arguments, const ScriptValue& thisObject,
                     std::shared_ptr<ScriptContextLua> parent, const QString& functionName = QString(),
                     ScriptFunctionContext::FunctionType type = ScriptFunctionContext::NativeFunction);

public:  // ScriptContext
    virtual int argumentCount() const override { return _arguments.size(); }
    virtual ScriptValue argument(int index) const override;
    virtual QStringList backtrace() const override;
    virtual int currentLineNumber() const override;
    virtual QString currentFileName() const override;
    virtual ScriptValue callee() const override;
    virtual ScriptEnginePointer engine() const override;
    virtual ScriptFunctionContextPointer functionContext() const override;
    virtual ScriptContextPointer parentContext() const override;
    virtual ScriptValue thisObject() const override { return _thisObject; }
    virtual ScriptValue throwError(const QString& text) override;
    virtual ScriptValue throwValue(const ScriptValue& value) override;

public:  // ScriptFunctionContext
    virtual QString fileName() const override { return currentFileName(); }
    virtual QString functionName() const override { return _functionName; }
    virtual FunctionType functionType() const override { return _functionType; }
    virtual int lineNumber() const override { return currentLineNumber(); }

private:
    ScriptEngineLua* _engine;
    ScriptValueList _arguments;
    ScriptValue _thisObject;
    std::weak_ptr<ScriptContextLua> _parent;
    QString _functionName;
    ScriptFunctionContext::FunctionType _functionType;
};

class ScriptSyntaxCheckResultLua final : public ScriptSyntaxCheckResult {
public:
    ScriptSyntaxCheckResultLua(State state, const QString& message = QString(), int line = -1) :
        _state(state), _message(message), _line(line) {}
    virtual int errorColumnNumber() const override { return -1; }
    virtual int errorLineNumber() const override { return _line; }
    virtual QString errorMessage() const override { return _message; }
    virtual QString errorBacktrace() const override { return QString(); }
    virtual State state() const override { return _state; }
private:
    State _state;
    QString _message;
    int _line;
};

class ScriptProgramLua final : public ScriptProgram {
public:
    ScriptProgramLua(ScriptEngineLua* engine, const QString& sourceCode, const QString& fileName) :
        _engine(engine), _sourceCode(sourceCode), _fileName(fileName) {}
    virtual ScriptSyntaxCheckResultPointer checkSyntax() override;
    virtual QString fileName() const override { return _fileName; }
    virtual QString sourceCode() const override { return _sourceCode; }
    static ScriptProgramLua* unwrap(const ScriptProgramPointer& program);
private:
    ScriptEngineLua* _engine;
    QString _sourceCode;
    QString _fileName;
};

// Iterates over a snapshot of the property names taken when the iterator is created.
class ScriptValueIteratorLua final : public ScriptValueIterator {
public:
    ScriptValueIteratorLua(const ScriptValue& object, const QStringList& names) : _object(object), _names(names) {}
    virtual ScriptValue::PropertyFlags flags() const override { return ScriptValue::PropertyFlags(); }
    virtual bool hasNext() const override { return _index + 1 < _names.size(); }
    virtual QString name() const override { return _names.value(_index); }
    virtual void next() override { ++_index; }
    virtual ScriptValue value() const override { return _object.property(name()); }
private:
    ScriptValue _object;
    QStringList _names;
    int _index { -1 };
};

#endif  // hifi_ScriptValueLua_h
