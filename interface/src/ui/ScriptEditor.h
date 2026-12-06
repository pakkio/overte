//
//  ScriptEditor.h
//  interface/src/ui
//
//  Created by Overte e.V. on 2026-12-05.
//  Copyright 2026 Overte e.V.
//
//  Script editor panel backend: syntax highlighting for JavaScript (V8) and Lua
//  scripts, plus loading, saving and (re)running of scripts from the editor.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#ifndef hifi_ScriptEditor_h
#define hifi_ScriptEditor_h

#include <QObject>
#include <QSet>
#include <QSyntaxHighlighter>
#include <QTextCharFormat>

#ifndef SCRIPT_EDITOR_STANDALONE_TEST
#include <DependencyManager.h>
#endif

class QQuickTextDocument;

/// Lexer based highlighter for JavaScript and Lua source code.
class ScriptSyntaxHighlighter : public QSyntaxHighlighter {
    Q_OBJECT
public:
    enum class Language { JavaScript, Lua, Python, PlainText };

    ScriptSyntaxHighlighter(QTextDocument* document, Language language);

    void setLanguage(Language language);
    Language getLanguage() const { return _language; }

    static Language languageFromName(const QString& name);
    static QString languageName(Language language);

protected:
    void highlightBlock(const QString& text) override;

private:
    // Multi-line token states saved with each block: low byte = kind, next bits = Lua long bracket level.
    enum State {
        Normal = 0,
        BlockComment = 1,   // JS /* ... */ or Lua --[==[ ... ]==]
        TemplateString = 2, // JS `...`
        LongString = 3,     // Lua [==[ ... ]==] or Python triple quotes (level 1 = single, 2 = double)
    };

    int scanString(const QString& text, int start, QChar quote) const;
    int findLuaLongClose(const QString& text, int from, int level) const;
    int luaLongBracketLevel(const QString& text, int at) const;

    Language _language;
    const QSet<QString>* _keywords { nullptr };
    const QSet<QString>* _controlKeywords { nullptr };
    const QSet<QString>* _builtins { nullptr };

    QTextCharFormat _keywordFormat;
    QTextCharFormat _controlFormat;
    QTextCharFormat _builtinFormat;
    QTextCharFormat _apiFormat;
    QTextCharFormat _functionFormat;
    QTextCharFormat _stringFormat;
    QTextCharFormat _numberFormat;
    QTextCharFormat _commentFormat;
    QTextCharFormat _operatorFormat;
};

/*@jsdoc
 * Backend of the Script Editor panel. Only available to the Script Editor and Running Scripts QML dialogs.
 * @namespace ScriptEditor
 * @hifi-interface
 */
class ScriptEditorBackend : public QObject
#ifndef SCRIPT_EDITOR_STANDALONE_TEST
    , public Dependency
#endif
{
    Q_OBJECT
#ifndef SCRIPT_EDITOR_STANDALONE_TEST
    SINGLETON_DEPENDENCY
#endif
public:
    ScriptEditorBackend(QObject* parent = nullptr);

    /// Asks the editor panel to open the given script, showing the panel if needed.
    void requestOpen(const QString& url);

    /// Attaches a syntax highlighter to the QML TextEdit/TextArea document. language: "javascript", "lua", "text" or "auto".
    Q_INVOKABLE void attachHighlighter(QQuickTextDocument* document, const QString& language);

    /// Returns "javascript", "lua" or "text" depending on the file extension of the url.
    Q_INVOKABLE QString languageForUrl(const QString& url) const;

    /// Returns the url queued by requestOpen() and clears it.
    Q_INVOKABLE QString takePendingUrl();

    /// Returns true if the url (or path) refers to a local file that the editor can write to.
    Q_INVOKABLE bool isWritable(const QString& url) const;

    /// Loads the script asynchronously. Emits loaded().
    Q_INVOKABLE void load(const QString& url);

    /// Shows an open file dialog, then loads the chosen file.
    Q_INVOKABLE void openFileDialog();

    /// Saves contents to a local file. Returns an empty string on success, else an error message. Emits saved().
    Q_INVOKABLE QString save(const QString& url, const QString& contents);

    /// Shows a save file dialog, then saves the contents to the chosen file. Emits saved().
    Q_INVOKABLE void saveAsDialog(const QString& contents, const QString& suggestedName);

    /// Runs the script, or reloads it if it is already running.
    Q_INVOKABLE void runScript(const QString& url);

    /// Stops the script if it is running.
    Q_INVOKABLE void stopScript(const QString& url);

    /// Returns true if the script is currently running.
    Q_INVOKABLE bool isRunning(const QString& url) const;

    /// Shows the Script Editor panel (desktop window or tablet), optionally opening the url.
    Q_INVOKABLE void show(const QString& url = QString());

signals:
    void openRequested(const QString& url);
    void loaded(const QString& url, const QString& contents, bool writable, const QString& error);
    void saved(const QString& url, const QString& error);

private:
    QString _pendingUrl;
    QString _lastDirectory;
};

#endif  // hifi_ScriptEditor_h
