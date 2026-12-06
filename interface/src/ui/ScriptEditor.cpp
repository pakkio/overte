//
//  ScriptEditor.cpp
//  interface/src/ui
//
//  Created by Overte e.V. on 2026-12-05.
//  Copyright 2026 Overte e.V.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#include "ScriptEditor.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QPointer>
#include <QQuickTextDocument>
#include <QSaveFile>
#include <QTextDocument>
#include <QUrl>

#ifndef SCRIPT_EDITOR_STANDALONE_TEST
#include <DependencyManager.h>
#include <OffscreenUi.h>
#include <ScriptCache.h>
#include <native/NativeScripting.h>
#include <ScriptEngines.h>

#include "Application.h"
#endif

// ---------------------------------------------------------------------------------------------------------------------
// Highlighter
// ---------------------------------------------------------------------------------------------------------------------

namespace {

const QSet<QString> JS_KEYWORDS {
    "class", "const", "debugger", "delete", "export", "extends", "function", "get", "import", "in", "instanceof",
    "let", "new", "of", "set", "static", "super", "this", "typeof", "var", "void", "with", "async",
    "true", "false", "null", "undefined", "NaN", "Infinity"
};

const QSet<QString> JS_CONTROL_KEYWORDS {
    "await", "break", "case", "catch", "continue", "default", "do", "else", "finally", "for", "if", "return",
    "switch", "throw", "try", "while", "yield"
};

const QSet<QString> JS_BUILTINS {
    "Array", "ArrayBuffer", "BigInt", "Boolean", "DataView", "Date", "Error", "EvalError", "Float32Array",
    "Float64Array", "Function", "Int8Array", "Int16Array", "Int32Array", "JSON", "Map", "Math", "Number", "Object",
    "Promise", "Proxy", "RangeError", "ReferenceError", "Reflect", "RegExp", "Set", "String", "Symbol",
    "SyntaxError", "TypeError", "Uint8Array", "Uint16Array", "Uint32Array", "WeakMap", "WeakSet",
    "arguments", "clearInterval", "clearTimeout", "console", "decodeURIComponent", "encodeURIComponent",
    "exports", "globalThis", "include", "isFinite", "isNaN", "module", "parseFloat", "parseInt", "print",
    "require", "setInterval", "setTimeout"
};

const QSet<QString> LUA_KEYWORDS {
    "function", "local", "true", "false", "nil", "and", "or", "not", "in"
};

const QSet<QString> LUA_CONTROL_KEYWORDS {
    "break", "do", "else", "elseif", "end", "for", "goto", "if", "repeat", "return", "then", "until", "while"
};

const QSet<QString> LUA_BUILTINS {
    "_ENV", "_G", "_VERSION", "assert", "collectgarbage", "coroutine", "debug", "dofile", "error", "getmetatable",
    "io", "ipairs", "load", "loadfile", "loadstring", "math", "next", "os", "package", "pairs", "pcall", "print",
    "rawequal", "rawget", "rawlen", "rawset", "require", "select", "self", "setmetatable", "string", "table",
    "tonumber", "tostring", "type", "unpack", "utf8", "xpcall"
};

const QSet<QString> PY_KEYWORDS {
    "True", "False", "None", "and", "or", "not", "in", "is", "lambda", "def", "class", "global", "nonlocal", "self", "cls"
};

const QSet<QString> PY_CONTROL_KEYWORDS {
    "as", "assert", "async", "await", "break", "continue", "del", "elif", "else", "except", "finally", "for", "from",
    "if", "import", "pass", "raise", "return", "try", "while", "with", "yield"
};

const QSet<QString> PY_BUILTINS {
    "abs", "all", "any", "bool", "dict", "dir", "enumerate", "filter", "float", "format", "getattr", "hasattr", "int",
    "isinstance", "len", "list", "map", "max", "min", "next", "object", "open", "print", "range", "repr", "reversed",
    "round", "set", "setattr", "sorted", "str", "sum", "super", "tuple", "type", "zip", "overte"
};

// Overte scripting API namespaces, shared by all languages.
const QSet<QString> OVERTE_API {
    "Account", "AccountServices", "AddressManager", "AnimationCache", "Assets", "Audio", "AudioStats",
    "AvatarBookmarks", "AvatarList", "AvatarManager", "Camera", "Clipboard", "ContextOverlay", "Controller",
    "DebugDraw", "Desktop", "DialogsManager", "Entities", "EntityViewer", "File", "GlobalServices", "Graphics",
    "HMD", "Keyboard", "LODManager", "LocationBookmarks", "Mat4", "Menu", "Messages", "ModelCache", "MyAvatar",
    "OffscreenFlags", "Overlays", "Paths", "Picks", "PlatformInfo", "Pointers", "Quat", "Recording", "Render",
    "Reticle", "Scene", "Script", "ScriptDiscoveryService", "Selection", "Settings", "SoundCache", "Stats",
    "Tablet", "TextureCache", "Toolbars", "Users", "Uuid", "Vec3", "Window", "location"
};

QTextCharFormat makeFormat(const QColor& color, bool bold = false, bool italic = false) {
    QTextCharFormat format;
    format.setForeground(color);
    if (bold) {
        format.setFontWeight(QFont::Bold);
    }
    format.setFontItalic(italic);
    return format;
}

inline bool isIdentifierStart(QChar c) {
    return c.isLetter() || c == '_' || c == '$';
}

inline bool isIdentifierPart(QChar c) {
    return c.isLetterOrNumber() || c == '_' || c == '$';
}

}  // namespace

ScriptSyntaxHighlighter::ScriptSyntaxHighlighter(QTextDocument* document, Language language) :
    QSyntaxHighlighter(document) {
    // Colors chosen to read well on the dark Overte UI background.
    _keywordFormat = makeFormat(QColor("#569CD6"), true);
    _controlFormat = makeFormat(QColor("#C586C0"), true);
    _builtinFormat = makeFormat(QColor("#4EC9B0"));
    _apiFormat = makeFormat(QColor("#4FC1FF"), true);
    _functionFormat = makeFormat(QColor("#DCDCAA"));
    _stringFormat = makeFormat(QColor("#CE9178"));
    _numberFormat = makeFormat(QColor("#B5CEA8"));
    _commentFormat = makeFormat(QColor("#6A9955"), false, true);
    _operatorFormat = makeFormat(QColor("#D4D4D4"));
    setLanguage(language);
}

void ScriptSyntaxHighlighter::setLanguage(Language language) {
    _language = language;
    switch (language) {
        case Language::JavaScript:
            _keywords = &JS_KEYWORDS;
            _controlKeywords = &JS_CONTROL_KEYWORDS;
            _builtins = &JS_BUILTINS;
            break;
        case Language::Lua:
            _keywords = &LUA_KEYWORDS;
            _controlKeywords = &LUA_CONTROL_KEYWORDS;
            _builtins = &LUA_BUILTINS;
            break;
        case Language::Python:
            _keywords = &PY_KEYWORDS;
            _controlKeywords = &PY_CONTROL_KEYWORDS;
            _builtins = &PY_BUILTINS;
            break;
        default:
            _keywords = nullptr;
            _controlKeywords = nullptr;
            _builtins = nullptr;
            break;
    }
    rehighlight();
}

ScriptSyntaxHighlighter::Language ScriptSyntaxHighlighter::languageFromName(const QString& name) {
    const QString lower = name.toLower();
    if (lower == "lua") {
        return Language::Lua;
    }
    if (lower == "python" || lower == "py") {
        return Language::Python;
    }
    if (lower == "javascript" || lower == "js") {
        return Language::JavaScript;
    }
    return Language::PlainText;
}

QString ScriptSyntaxHighlighter::languageName(Language language) {
    switch (language) {
        case Language::JavaScript:
            return "javascript";
        case Language::Lua:
            return "lua";
        case Language::Python:
            return "python";
        default:
            return "text";
    }
}

// Returns the index just past the closing quote, or text.length() if the string is unterminated on this line.
int ScriptSyntaxHighlighter::scanString(const QString& text, int start, QChar quote) const {
    int i = start + 1;
    while (i < text.length()) {
        QChar c = text.at(i);
        if (c == '\\') {
            i += 2;
            continue;
        }
        if (c == quote) {
            return i + 1;
        }
        i++;
    }
    return text.length();
}

// For a Lua long bracket starting at `at` ("[", "[=[", "[==[" ...), returns its level, or -1 if it is not one.
int ScriptSyntaxHighlighter::luaLongBracketLevel(const QString& text, int at) const {
    if (at >= text.length() || text.at(at) != '[') {
        return -1;
    }
    int i = at + 1;
    int level = 0;
    while (i < text.length() && text.at(i) == '=') {
        level++;
        i++;
    }
    if (i < text.length() && text.at(i) == '[') {
        return level;
    }
    return -1;
}

// Returns the index just past the closing "]==]" of the given level, or -1 if not found.
int ScriptSyntaxHighlighter::findLuaLongClose(const QString& text, int from, int level) const {
    const QString closing = "]" + QString(level, '=') + "]";
    int index = text.indexOf(closing, from);
    return index < 0 ? -1 : index + closing.length();
}

void ScriptSyntaxHighlighter::highlightBlock(const QString& text) {
    setCurrentBlockState(Normal);
    if (_language == Language::PlainText) {
        return;
    }

    const bool isLua = _language == Language::Lua;
    const bool isPy = _language == Language::Python;
    const int length = text.length();
    int i = 0;

    // Continue a multi-line token from the previous block.
    int previous = previousBlockState();
    if (previous > 0) {
        int kind = previous & 0xff;
        int level = previous >> 8;
        int end = -1;
        if (kind == BlockComment) {
            if (isLua) {
                end = findLuaLongClose(text, 0, level);
            } else {
                int index = text.indexOf("*/");
                end = index < 0 ? -1 : index + 2;
            }
            setFormat(0, end < 0 ? length : end, _commentFormat);
        } else if (kind == TemplateString || kind == LongString) {
            if (isLua) {
                end = findLuaLongClose(text, 0, level);
            } else if (isPy) {
                int index = text.indexOf(QString(3, level == 1 ? QChar('\'') : QChar('"')));
                end = index < 0 ? -1 : index + 3;
            } else {
                // Find an unescaped backtick.
                for (int j = 0; j < length; j++) {
                    if (text.at(j) == '\\') {
                        j++;
                    } else if (text.at(j) == '`') {
                        end = j + 1;
                        break;
                    }
                }
            }
            setFormat(0, end < 0 ? length : end, _stringFormat);
        }
        if (end < 0) {
            setCurrentBlockState(previous);
            return;
        }
        i = end;
    }

    while (i < length) {
        const QChar c = text.at(i);
        const QChar next = i + 1 < length ? text.at(i + 1) : QChar();

        if (c.isSpace()) {
            i++;
            continue;
        }

        // Comments.
        if (isPy && c == '#') {
            setFormat(i, length - i, _commentFormat);
            return;
        }
        if (!isLua && !isPy && c == '/' && next == '/') {
            setFormat(i, length - i, _commentFormat);
            return;
        }
        if (!isLua && !isPy && c == '/' && next == '*') {
            int index = text.indexOf("*/", i + 2);
            if (index < 0) {
                setFormat(i, length - i, _commentFormat);
                setCurrentBlockState(BlockComment);
                return;
            }
            setFormat(i, index + 2 - i, _commentFormat);
            i = index + 2;
            continue;
        }
        if (isLua && c == '-' && next == '-') {
            int level = luaLongBracketLevel(text, i + 2);
            if (level < 0) {
                setFormat(i, length - i, _commentFormat);
                return;
            }
            int end = findLuaLongClose(text, i + 4 + level, level);
            if (end < 0) {
                setFormat(i, length - i, _commentFormat);
                setCurrentBlockState(BlockComment | (level << 8));
                return;
            }
            setFormat(i, end - i, _commentFormat);
            i = end;
            continue;
        }

        // Strings.
        if (isPy && (c == '"' || c == '\'') && next == c && i + 2 < length && text.at(i + 2) == c) {
            // Triple-quoted string; may continue on following lines.
            const int quoteLevel = c == '\'' ? 1 : 2;
            int end = text.indexOf(QString(3, c), i + 3);
            if (end < 0) {
                setFormat(i, length - i, _stringFormat);
                setCurrentBlockState(LongString | (quoteLevel << 8));
                return;
            }
            setFormat(i, end + 3 - i, _stringFormat);
            i = end + 3;
            continue;
        }
        if (c == '"' || c == '\'') {
            int end = scanString(text, i, c);
            setFormat(i, end - i, _stringFormat);
            i = end;
            continue;
        }
        if (!isLua && !isPy && c == '`') {
            int end = -1;
            for (int j = i + 1; j < length; j++) {
                if (text.at(j) == '\\') {
                    j++;
                } else if (text.at(j) == '`') {
                    end = j + 1;
                    break;
                }
            }
            if (end < 0) {
                setFormat(i, length - i, _stringFormat);
                setCurrentBlockState(TemplateString);
                return;
            }
            setFormat(i, end - i, _stringFormat);
            i = end;
            continue;
        }
        if (isLua && c == '[') {
            int level = luaLongBracketLevel(text, i);
            if (level >= 0) {
                int end = findLuaLongClose(text, i + 2 + level, level);
                if (end < 0) {
                    setFormat(i, length - i, _stringFormat);
                    setCurrentBlockState(LongString | (level << 8));
                    return;
                }
                setFormat(i, end - i, _stringFormat);
                i = end;
                continue;
            }
        }

        // Numbers.
        if (c.isDigit() || (c == '.' && next.isDigit())) {
            int start = i;
            if (c == '0' && (next == 'x' || next == 'X' || next == 'b' || next == 'B' || next == 'o' || next == 'O')) {
                i += 2;
                while (i < length && (text.at(i).isLetterOrNumber() || text.at(i) == '_')) {
                    i++;
                }
            } else {
                while (i < length) {
                    QChar d = text.at(i);
                    if (d.isDigit() || d == '.' || d == '_') {
                        i++;
                    } else if ((d == 'e' || d == 'E') && i + 1 < length) {
                        i++;
                        if (text.at(i) == '+' || text.at(i) == '-') {
                            i++;
                        }
                    } else {
                        break;
                    }
                }
                if (i < length && text.at(i) == 'n' && !isLua && !isPy) {
                    i++;  // BigInt suffix
                }
            }
            setFormat(start, i - start, _numberFormat);
            continue;
        }

        // Identifiers and keywords.
        if (isIdentifierStart(c)) {
            int start = i;
            while (i < length && isIdentifierPart(text.at(i))) {
                i++;
            }
            const QString word = text.mid(start, i - start);
            // Property accesses ("foo.for") are not keywords.
            bool isMember = start > 0 && text.at(start - 1) == '.' && !(start > 1 && text.at(start - 2) == '.');
            if (!isMember && _controlKeywords->contains(word)) {
                setFormat(start, i - start, _controlFormat);
            } else if (!isMember && _keywords->contains(word)) {
                setFormat(start, i - start, _keywordFormat);
            } else if (!isMember && OVERTE_API.contains(word)) {
                setFormat(start, i - start, _apiFormat);
            } else if (!isMember && _builtins->contains(word)) {
                setFormat(start, i - start, _builtinFormat);
            } else {
                int j = i;
                while (j < length && text.at(j).isSpace()) {
                    j++;
                }
                if (j < length && (text.at(j) == '(' || (isLua && (text.at(j) == '"' || text.at(j) == '{')))) {
                    setFormat(start, i - start, _functionFormat);
                }
            }
            continue;
        }

        if (QString("+-*/%=<>!&|^~?:#").contains(c)) {
            setFormat(i, 1, _operatorFormat);
        }
        i++;
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// Backend
// ---------------------------------------------------------------------------------------------------------------------

namespace {

// Accepts both URLs and plain local paths (including Windows "C:/..." paths).
QUrl toUrl(const QString& urlOrPath) {
    QUrl url(urlOrPath);
    if (url.scheme().isEmpty() || url.scheme().length() == 1) {
        return QUrl::fromLocalFile(urlOrPath);
    }
    return url;
}

// The Running Scripts list reports system scripts as file:///~/..., where "~" stands for the scripts folder.
// Resolve that to the real local path for file access; the url itself stays unchanged so it keeps matching
// the running script.
QString localFilePath(const QUrl& url) {
#ifndef SCRIPT_EDITOR_STANDALONE_TEST
    if (url.isLocalFile() && url.path().startsWith("/~/")) {
        QUrl expanded = expandScriptUrl(url);
        if (expanded.isLocalFile()) {
            return expanded.toLocalFile();
        }
    }
#endif
    return url.toLocalFile();
}

}  // namespace

ScriptEditorBackend::ScriptEditorBackend(QObject* parent) : QObject(parent) {
}

void ScriptEditorBackend::requestOpen(const QString& url) {
    if (url.isEmpty()) {
        return;
    }
    _pendingUrl = url;
    emit openRequested(url);
}

QString ScriptEditorBackend::takePendingUrl() {
    QString url = _pendingUrl;
    _pendingUrl.clear();
    return url;
}

void ScriptEditorBackend::attachHighlighter(QQuickTextDocument* document, const QString& language) {
    if (!document || !document->textDocument()) {
        return;
    }
    QTextDocument* textDocument = document->textDocument();
    auto lang = ScriptSyntaxHighlighter::languageFromName(language);
    auto existing = textDocument->findChild<ScriptSyntaxHighlighter*>(QString(), Qt::FindDirectChildrenOnly);
    if (existing) {
        if (existing->getLanguage() != lang) {
            existing->setLanguage(lang);
        }
        return;
    }
    new ScriptSyntaxHighlighter(textDocument, lang);
}

QString ScriptEditorBackend::languageForUrl(const QString& url) const {
    QString path = toUrl(url).path().toLower();
    if (path.endsWith(".lua")) {
        return "lua";
    }
    if (path.endsWith(".py")) {
        return "python";
    }
    if (path.endsWith(".js") || path.endsWith(".mjs") || path.endsWith(".cjs") || path.endsWith(".json")) {
        return "javascript";
    }
    return "text";
}

bool ScriptEditorBackend::isWritable(const QString& url) const {
    QUrl qurl = toUrl(url);
    if (!qurl.isLocalFile()) {
        return false;
    }
    QFileInfo info(localFilePath(qurl));
    if (info.exists()) {
        return info.isFile() && info.isWritable();
    }
    QFileInfo dir(info.absolutePath());
    return dir.isDir() && dir.isWritable();
}

void ScriptEditorBackend::load(const QString& urlOrPath) {
    QUrl url = toUrl(urlOrPath);
    QString urlString = url.toString();

    if (url.isLocalFile()) {
        QFile file(localFilePath(url));
        if (!file.open(QIODevice::ReadOnly)) {
            emit loaded(urlString, QString(), false, "Could not open file: " + file.errorString());
            return;
        }
        QString contents = QString::fromUtf8(file.readAll());
        _lastDirectory = QFileInfo(file).absolutePath();
        emit loaded(urlString, contents, isWritable(urlString), QString());
        return;
    }

#ifndef SCRIPT_EDITOR_STANDALONE_TEST
    QPointer<ScriptEditorBackend> self(this);
    DependencyManager::get<ScriptCache>()->getScriptContents(urlString,
        [self, urlString](const QString&, const QString& contents, bool, bool success, const QString& status) {
            if (!self) {
                return;
            }
            QMetaObject::invokeMethod(self.data(), [self, urlString, contents, success, status] {
                if (!self) {
                    return;
                }
                emit self->loaded(urlString, success ? contents : QString(), false,
                                  success ? QString() : "Could not download script: " + status);
            }, Qt::QueuedConnection);
        }, true);
#else
    emit loaded(urlString, QString(), false, "Remote scripts are not supported in tests");
#endif
}

void ScriptEditorBackend::openFileDialog() {
#ifndef SCRIPT_EDITOR_STANDALONE_TEST
    QString directory = _lastDirectory.isEmpty() ? qApp->getPreviousScriptLocation() : _lastDirectory;
    ModalDialogListener* dialog = OffscreenUi::getOpenFileNameAsync(nullptr, tr("Open Script"), directory,
        tr("Scripts (*.js *.lua *.py);;JavaScript (*.js);;Lua (*.lua);;Python (*.py);;All Files (*)"));
    connect(dialog, &ModalDialogListener::response, this, [this, dialog](QVariant answer) {
        disconnect(dialog, &ModalDialogListener::response, this, nullptr);
        const QString path = answer.toString();
        if (!path.isEmpty()) {
            load(path);
        }
    });
#endif
}

QString ScriptEditorBackend::save(const QString& urlOrPath, const QString& contents) {
    QUrl url = toUrl(urlOrPath);
    QString urlString = url.toString();
    QString error;

    if (!url.isLocalFile()) {
        error = "Only local files can be saved. Use \"Save As\" to save a local copy.";
    } else {
        QSaveFile file(localFilePath(url));
        if (!file.open(QIODevice::WriteOnly)) {
            error = "Could not save file: " + file.errorString();
        } else {
            file.write(contents.toUtf8());
            if (!file.commit()) {
                error = "Could not save file: " + file.errorString();
            }
        }
    }

    if (error.isEmpty()) {
        _lastDirectory = QFileInfo(localFilePath(url)).absolutePath();
#ifndef SCRIPT_EDITOR_STANDALONE_TEST
        // Make sure the next (re)load of the script doesn't use a stale cached copy.
        DependencyManager::get<ScriptCache>()->deleteScript(url);
#endif
    }
    emit saved(urlString, error);
    return error;
}

void ScriptEditorBackend::saveAsDialog(const QString& contents, const QString& suggestedName) {
#ifndef SCRIPT_EDITOR_STANDALONE_TEST
    QString directory = _lastDirectory.isEmpty() ? qApp->getPreviousScriptLocation() : _lastDirectory;
    if (!suggestedName.isEmpty()) {
        directory = QDir(directory).filePath(suggestedName);
    }
    ModalDialogListener* dialog = OffscreenUi::getSaveFileNameAsync(nullptr, tr("Save Script As"), directory,
        tr("Scripts (*.js *.lua *.py);;JavaScript (*.js);;Lua (*.lua);;Python (*.py);;All Files (*)"));
    connect(dialog, &ModalDialogListener::response, this, [this, dialog, contents](QVariant answer) {
        disconnect(dialog, &ModalDialogListener::response, this, nullptr);
        QString path = answer.toString();
        if (path.isEmpty()) {
            return;
        }
        // The QML file dialog may hand back a file:// URL rather than a path.
        QUrl url(path);
        if (url.isLocalFile()) {
            path = url.toLocalFile();
        }
        save(path, contents);
    });
#endif
}

void ScriptEditorBackend::runScript(const QString& urlOrPath) {
#ifndef SCRIPT_EDITOR_STANDALONE_TEST
    QUrl url = toUrl(urlOrPath);
    auto scriptEngines = DependencyManager::get<ScriptEngines>();
    // Delete the cached copy so the edited version is what runs.
    DependencyManager::get<ScriptCache>()->deleteScript(url);
    // The user pressed Run, so a local .py file may use the native Python.
    if (url.isLocalFile() && url.host().isEmpty()) {
        NativeScripting::trustLocalScript(url.toLocalFile());
    }
    if (!scriptEngines->stopScript(url.toString(), true)) {
        scriptEngines->loadScript(url, true, false, false, true);
    }
#endif
}

void ScriptEditorBackend::stopScript(const QString& urlOrPath) {
#ifndef SCRIPT_EDITOR_STANDALONE_TEST
    DependencyManager::get<ScriptEngines>()->stopScript(toUrl(urlOrPath).toString());
#endif
}

bool ScriptEditorBackend::isRunning(const QString& urlOrPath) const {
#ifndef SCRIPT_EDITOR_STANDALONE_TEST
    QUrl url = normalizeScriptURL(toUrl(urlOrPath));
    auto running = DependencyManager::get<ScriptEngines>()->getRunningScripts();
    for (const auto& runningUrl : running) {
        if (normalizeScriptURL(QUrl(runningUrl)) == url) {
            return true;
        }
    }
#endif
    return false;
}

void ScriptEditorBackend::show(const QString& url) {
#ifndef SCRIPT_EDITOR_STANDALONE_TEST
    static const QUrl widgetUrl("hifi/dialogs/ScriptEditor.qml");
    static const QUrl tabletUrl("hifi/dialogs/TabletScriptEditor.qml");
    static const QString name("ScriptEditor");
    if (!url.isEmpty()) {
        _pendingUrl = url;
    }
    qApp->showDialog(widgetUrl, tabletUrl, name);
    if (!url.isEmpty()) {
        // If the panel was already open it won't re-read the pending url on creation.
        emit openRequested(url);
    }
#else
    requestOpen(url);
#endif
}
