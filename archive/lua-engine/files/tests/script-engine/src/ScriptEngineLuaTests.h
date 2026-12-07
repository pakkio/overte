//
//  ScriptEngineLuaTests.h
//  tests/script-engine/src
//
//  Copyright 2026 Overte e.V.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//  SPDX-License-Identifier: Apache-2.0
//

#ifndef overte_ScriptEngineLuaTests_h
#define overte_ScriptEngineLuaTests_h

#include <QtTest/QtTest>
#include "ScriptManager.h"
#include "ScriptEngine.h"

using ScriptManagerPointer = std::shared_ptr<ScriptManager>;

class LuaTestObject : public QObject {
    Q_OBJECT
    Q_PROPERTY(int counter MEMBER _counter NOTIFY counterChanged)
    Q_PROPERTY(QString label READ label CONSTANT)

public:
    QString label() const { return "lua-test"; }

    Q_INVOKABLE int add(int a, int b) { return a + b; }
    Q_INVOKABLE QString describe(const QVariantMap& map) const {
        QStringList keys = map.keys();
        keys.sort();
        return keys.join(",");
    }
    Q_INVOKABLE QVariantList range(int count) const {
        QVariantList list;
        for (int i = 0; i < count; ++i) {
            list.append(i * 10);
        }
        return list;
    }
    Q_INVOKABLE void fire(const QString& text) { emit fired(text, text.length()); }

signals:
    void counterChanged();
    void fired(const QString& text, int length);

private:
    int _counter { 0 };
};

class ScriptEngineLuaTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void testEngineSelection();
    void testTrivial();
    void testValues();
    void testQObjectBinding();
    void testOverteTypes();
    void testSignals();
    void testTimers();
    void testRuntimeError();
    void testSyntaxError();
    void testSandbox();

private:
    ScriptManagerPointer makeManager(const QString& source, const QString& filename);
    QString runAndCollect(const QString& source, const QString& filename, LuaTestObject* object = nullptr);
};

#endif  // overte_ScriptEngineLuaTests_h
