//
//  NativeScripting.h
//  libraries/script-engine/src/native
//
//  The "NativeScripting" object that lua.js and python.js use to run code natively.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#ifndef overte_NativeScripting_h
#define overte_NativeScripting_h

#include <memory>
#include <unordered_map>

#include <QtCore/QObject>
#include <QtCore/QString>

#include "../ScriptValue.h"
#include "NativeVM.h"

class ScriptManager;

class NativeScripting : public QObject {
    Q_OBJECT
public:
    explicit NativeScripting(ScriptManager* manager);

    // Records that the user asked to run this local file. Not callable from scripts.
    static void trustLocalScript(const QString& path);

    // "invoke(name, argumentsJSON)" is the JavaScript function that reaches the bridge.
    // Both return 0 on failure.
    Q_INVOKABLE int createLua(const ScriptValue& invoke);
    // Only succeeds for the trusted local .py file that this script engine is running.
    Q_INVOKABLE int createPython(const ScriptValue& invoke);

    // These return an empty string on success, or the error to print.
    Q_INVOKABLE QString loadLua(int id, const QString& library, const QString& source, const QString& name);
    // Reads the script from disk itself, so that no other code can be passed in.
    Q_INVOKABLE QString loadPython(int id, const QString& library);
    Q_INVOKABLE QString dispatch(int id, const QString& arguments);

    Q_INVOKABLE void close(int id);

private:
    struct Session {
        ScriptValue invoke;
        std::unique_ptr<NativeVM> vm;
        int depth { 0 };
        bool closing { false };
        bool isPython { false };
    };

    QString trustedScriptPath() const;
    NativeVM::Invoke makeInvoke(const std::shared_ptr<Session>& session);
    std::shared_ptr<Session> find(int id) const;
    void release(int id, const std::shared_ptr<Session>& session);

    ScriptManager* _manager;
    std::unordered_map<int, std::shared_ptr<Session>> _sessions;
    int _nextId { 0 };
};

#endif // overte_NativeScripting_h
