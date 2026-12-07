//
//  NativeScripting.cpp
//  libraries/script-engine/src/native
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#include "NativeScripting.h"

#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QMutex>
#include <QtCore/QSet>
#include <QtCore/QUrl>

#include "../ScriptEngine.h"
#include "../ScriptManager.h"

namespace {

QMutex trustMutex;
QSet<QString> trustedScripts;

// The canonical path of an existing .py file on this computer, or an empty string.
// Network shares are refused: someone else controls their contents.
QString localPythonPath(const QString& path) {
    const QString canonical = QFileInfo(path).canonicalFilePath();
    if (canonical.startsWith("//") || !canonical.endsWith(".py", Qt::CaseInsensitive)) {
        return QString();
    }
    return canonical;
}

}

NativeScripting::NativeScripting(ScriptManager* manager) : _manager(manager) {
}

void NativeScripting::trustLocalScript(const QString& path) {
    const QString canonical = localPythonPath(path);
    if (!canonical.isEmpty()) {
        QMutexLocker locker(&trustMutex);
        trustedScripts.insert(canonical);
    }
}

QString NativeScripting::trustedScriptPath() const {
    // Never for entity or avatar scripts, whatever their URL.
    if (!_manager->isClientScript()) {
        return QString();
    }
    const QUrl url(_manager->getAbsoluteFilename());
    if (!url.isLocalFile() || !url.host().isEmpty()) {
        return QString();
    }
    const QString canonical = localPythonPath(url.toLocalFile());
    QMutexLocker locker(&trustMutex);
    return trustedScripts.contains(canonical) ? canonical : QString();
}

NativeVM::Invoke NativeScripting::makeInvoke(const std::shared_ptr<Session>& session) {
    std::weak_ptr<Session> weak = session;
    return [weak](const std::string& name, const std::string& arguments) -> std::string {
        auto current = weak.lock();
        if (!current) {
            return R"({"e": "the script is closing"})";
        }
        ScriptValue function = current->invoke;
        auto engine = function.engine();
        const ScriptValueList values { engine->newValue(QString::fromStdString(name)),
                                       engine->newValue(QString::fromStdString(arguments)) };
        return function.call(ScriptValue(), values).toString().toStdString();
    };
}

int NativeScripting::createLua(const ScriptValue& invoke) {
    if (!invoke.isFunction()) {
        return 0;
    }
    auto session = std::make_shared<Session>();
    session->invoke = invoke;
    ScriptManager* manager = _manager;
    session->vm = createNativeLua(makeInvoke(session), [manager] { return manager->isStopping(); });
    _sessions[++_nextId] = session;
    return _nextId;
}

int NativeScripting::createPython(const ScriptValue& invoke) {
    if (!invoke.isFunction() || trustedScriptPath().isEmpty()) {
        return 0;
    }
    auto session = std::make_shared<Session>();
    session->invoke = invoke;
    session->vm = createNativePython(makeInvoke(session));
    if (!session->vm) {
        return 0;
    }
    session->isPython = true;
    _sessions[++_nextId] = session;
    return _nextId;
}

std::shared_ptr<NativeScripting::Session> NativeScripting::find(int id) const {
    const auto found = _sessions.find(id);
    return found == _sessions.end() ? nullptr : found->second;
}

// Destroys a closed session once no code of its virtual machine is running any more.
void NativeScripting::release(int id, const std::shared_ptr<Session>& session) {
    if (--session->depth == 0 && session->closing) {
        _sessions.erase(id);
    }
}

QString NativeScripting::loadLua(int id, const QString& library, const QString& source, const QString& name) {
    auto session = find(id);
    if (!session || session->isPython) {
        return "no such Lua script";
    }
    session->depth++;
    const std::string error = session->vm->load(library.toStdString(), source.toStdString(), name.toStdString());
    release(id, session);
    return QString::fromStdString(error);
}

QString NativeScripting::loadPython(int id, const QString& library) {
    auto session = find(id);
    const QString path = trustedScriptPath();
    if (!session || !session->isPython || path.isEmpty()) {
        return "native Python is not allowed here";
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return "could not read " + path;
    }
    session->depth++;
    const std::string error = session->vm->load(library.toStdString(), file.readAll().toStdString(), path.toStdString());
    release(id, session);
    return QString::fromStdString(error);
}

QString NativeScripting::dispatch(int id, const QString& arguments) {
    auto session = find(id);
    if (!session) {
        return QString();
    }
    session->depth++;
    const std::string error = session->vm->dispatch(arguments.toStdString());
    release(id, session);
    return QString::fromStdString(error);
}

void NativeScripting::close(int id) {
    auto session = find(id);
    if (!session) {
        return;
    }
    if (session->depth == 0) {
        _sessions.erase(id);
    } else {
        session->closing = true;
    }
}
