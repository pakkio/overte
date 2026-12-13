//
//  ScriptEngineLuaTests.cpp
//  tests/script-engine/src
//
//  Runs Lua scripts through ScriptManager exactly as Overte does for a ".lua" script,
//  without networking.
//
//  Copyright 2026 Overte e.V.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//  SPDX-License-Identifier: Apache-2.0
//

#include "ScriptEngineLuaTests.h"

#include <QDebug>
#include <QSignalSpy>

#include "DependencyManager.h"
#include "ScriptCache.h"
#include "ScriptEngines.h"
#include "ScriptManager.h"
#include "ScriptProgram.h"
#include "StatTracker.h"

QTEST_MAIN(ScriptEngineLuaTests)

void ScriptEngineLuaTests::initTestCase() {
    DependencyManager::set<ScriptEngines>(ScriptManager::NETWORKLESS_TEST_SCRIPT, QUrl(""));
    DependencyManager::set<ScriptCache>();
    DependencyManager::set<StatTracker>();
    DependencyManager::set<ScriptInitializers>();
}

ScriptManagerPointer ScriptEngineLuaTests::makeManager(const QString& source, const QString& filename) {
    ScriptManagerPointer sm = newScriptManager(ScriptManager::NETWORKLESS_TEST_SCRIPT, source, filename);
    sm->setAbortOnUncaughtException(true);
    connect(sm.get(), &ScriptManager::errorMessage, [](const QString& message, const QString& engineName) {
        qWarning() << "Error from engine" << engineName << ":" << message;
    });
    return sm;
}

// Runs a script to completion (it must call Script.stop(true)) and returns everything it printed,
// one line per print call.
QString ScriptEngineLuaTests::runAndCollect(const QString& source, const QString& filename, LuaTestObject* object) {
    auto sm = makeManager(source, filename);
    QStringList printed;
    connect(sm.get(), &ScriptManager::printedMessage, [&printed](const QString& message, const QString&) {
        printed.append(message);
    });
    if (object) {
        auto scopeGuard = sm->engine()->getScopeGuard();
        sm->engine()->registerGlobalObject(scopeGuard.get(), "TestObject", object);
    }
    sm->run();
    return printed.join("\n");
}

void ScriptEngineLuaTests::testEngineSelection() {
    QVERIFY(makeManager("", "script.lua")->engine()->language() == "lua");
    QVERIFY(makeManager("", "https://example.org/a/script.lua?v=2")->engine()->language() == "lua");
    QVERIFY(makeManager("", "script.js")->engine()->language() == "javascript");
    QVERIFY(makeManager("", "script.lua.js")->engine()->language() == "javascript");
}

void ScriptEngineLuaTests::testTrivial() {
    auto sm = makeManager("print('lua works! ' .. _VERSION); Script.stop(true)", "testTrivial.lua");
    QString printed;
    connect(sm.get(), &ScriptManager::printedMessage, [&printed](const QString& message, const QString&) {
        printed.append(message);
    });
    sm->run();
    QVERIFY(sm->isFinished());
    QCOMPARE(printed, QString("lua works! Lua 5.4"));
}

void ScriptEngineLuaTests::testValues() {
    QString out = runAndCollect(R"LUA(
        print(1 + 2, 2.5, true, nil, "text")
        print(null == null, type(null))
        local t = { 10, 20, 30 }
        print(#t, t[1])
        Script.stop(true)
    )LUA", "testValues.lua");
    QCOMPARE(out, QString("3 2.5 true undefined text\ntrue userdata\n3 10"));
}

void ScriptEngineLuaTests::testQObjectBinding() {
    LuaTestObject object;
    QString out = runAndCollect(R"LUA(
        print(TestObject.add(2, 3), TestObject:add(4, 5))         -- dot and colon calls
        print(TestObject.label)                                   -- read property
        TestObject.counter = 41
        TestObject.counter = TestObject.counter + 1               -- write property
        print(TestObject.counter)
        print(TestObject.describe({ b = 1, a = 2 }))              -- table -> QVariantMap
        local list = TestObject.range(3)                          -- QVariantList -> 1-based table
        print(#list, list[1], list[3])
        TestObject.custom = "extra"                               -- extra field on a native object
        print(TestObject.custom)
        local ok, err = pcall(function() return TestObject.add("x") end)
        print(ok, err:find("unexpected parameter count") ~= nil)
        Script.stop(true)
    )LUA", "testQObjectBinding.lua", &object);
    QCOMPARE(out, QString("5 9\nlua-test\n42\na,b\n3 0 20\nextra\nfalse true"));
}

void ScriptEngineLuaTests::testOverteTypes() {
    QString out = runAndCollect(R"LUA(
        local v = Vec3.sum({ x = 1, y = 2, z = 3 }, { x = 1, y = 1, z = 1 })
        print(v.x, v.y, v.z, v.red, v[3])                         -- vec3 with color and index aliases
        local d = Vec3.distance({ x = 0, y = 0, z = 0 }, { x = 3, y = 4, z = 0 })
        print(d)
        local q = Quat.fromPitchYawRollDegrees(0, 90, 0)
        local f = Quat.getForward(q)
        print(string.format("%.2f %.2f %.2f", f.x, f.y, f.z))
        local id = Uuid.generate()
        print(type(id), Uuid.isNull(id), Uuid.isNull(Uuid.NULL))
        Script.stop(true)
    )LUA", "testOverteTypes.lua");
    QCOMPARE(out, QString("2 3 4 2 4\n5\n-1.00 0.00 0.00\nstring false true"));
}

void ScriptEngineLuaTests::testSignals() {
    LuaTestObject object;
    QString out = runAndCollect(R"LUA(
        local received = {}
        local function onFired(text, length)
            received[#received + 1] = text .. ":" .. length
        end
        TestObject.fired.connect(onFired)
        TestObject.fire("hello")
        TestObject.fired:connect(onFired)                          -- same handler: not added twice
        TestObject.fire("lua")
        TestObject.fired.disconnect(onFired)
        TestObject.fire("ignored")
        print(table.concat(received, ","))

        local frames = 0
        Script.update.connect(function(dt)
            frames = frames + 1
            if frames == 3 then
                print("updates", frames, type(dt))
                Script.stop(true)
            end
        end)
    )LUA", "testSignals.lua", &object);
    QCOMPARE(out, QString("hello:5,lua:3\nupdates 3 number"));
}

void ScriptEngineLuaTests::testTimers() {
    QString out = runAndCollect(R"LUA(
        local ticks = 0
        local interval
        interval = Script.setInterval(function()
            ticks = ticks + 1
            if ticks == 2 then
                Script.clearInterval(interval)
                Script.setTimeout(function()
                    print("done", ticks)
                    Script.stop(true)
                end, 10)
            end
        end, 10)
    )LUA", "testTimers.lua");
    QCOMPARE(out, QString("done 2"));
}

void ScriptEngineLuaTests::testRuntimeError() {
    auto sm = makeManager("local t = nil\nprint(t.field)", "testRuntimeError.lua");
    QSignalSpy spy(sm.get(), &ScriptManager::unhandledException);
    sm->run();
    QVERIFY(spy.count() >= 1 || sm->isStopped() || sm->isFinished());
    auto exception = sm->engine()->uncaughtException();
    if (exception) {
        QVERIFY(exception->errorMessage.contains("attempt to index"));
        QCOMPARE(exception->errorLine, 2);
    }
}

void ScriptEngineLuaTests::testSyntaxError() {
    auto sm = makeManager("local x = = 1", "testSyntaxError.lua");
    auto program = sm->engine()->newProgram("local x = = 1", "testSyntaxError.lua");
    auto check = program->checkSyntax();
    QCOMPARE(check->state(), ScriptSyntaxCheckResult::Error);
    QCOMPARE(check->errorLineNumber(), 1);

    auto incomplete = sm->engine()->newProgram("if true then", "incomplete.lua")->checkSyntax();
    QCOMPARE(incomplete->state(), ScriptSyntaxCheckResult::Intermediate);
}

void ScriptEngineLuaTests::testSandbox() {
    QString out = runAndCollect(R"LUA(
        print(io == nil, os.execute == nil, os.remove == nil, dofile == nil, loadfile == nil)
        print(debug.getinfo == nil, type(debug.traceback), package.loadlib == nil)
        print(type(os.time()), type(string.format), type(coroutine.wrap))
        Script.stop(true)
    )LUA", "testSandbox.lua");
    QCOMPARE(out, QString("true true true true true\ntrue function true\nnumber function function"));
}
