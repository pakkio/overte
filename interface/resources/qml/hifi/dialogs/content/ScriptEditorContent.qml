//
//  ScriptEditorContent.qml
//
//  Created by Overte e.V. on 2026-12-05.
//  Copyright 2026 Overte e.V.
//
//  Script editor panel for JavaScript (V8) and Lua scripts, with syntax highlighting,
//  script status checking and reset (revert / restart) controls.
//  Shared by the desktop window (ScriptEditor.qml) and the tablet page (TabletScriptEditor.qml).
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

import QtQuick 2.14  // 2.14: Markdown text
import QtQuick.Controls 2.3 as QQC2

import stylesUit 1.0
import controlsUit 1.0 as HifiControls

import "markdown.js" as Markdown

Rectangle {
    id: editor
    color: hifi.colors.baseGray

    HifiConstants { id: hifi }

    // Current document.
    property string fileUrl: ""            // empty: new, unsaved script
    property string language: "javascript" // "javascript", "lua", "python" or "text"
    property bool writable: true
    property bool modified: false
    property string savedText: ""
    property bool loading: false

    // Word wrap is remembered separately for scripts and for text such as the guide lessons.
    property bool wrapScripts: false
    property bool wrapText: true
    readonly property bool wrapLines: isMarkdown || (language === "text" ? wrapText : wrapScripts)
    onWrapLinesChanged: flick.contentX = 0

    // Markdown files are shown formatted; the Source button gives the text to edit.
    readonly property bool isMarkdown: /\.(md|markdown)([?#]|$)/i.test(fileUrl)
    property bool showSource: false
    readonly property bool preview: isMarkdown && !showSource
    property string lastLesson: ""   // to come back from an example to its lesson
    property string lessonScript: "" // the example last started from a lesson

    // Status checker.
    property bool scriptRunning: false
    property string statusMessage: "Ready"
    property bool statusIsError: false

    // Action waiting for the user to confirm discarding unsaved changes.
    property var pendingAction: null
    property string pendingActionLabel: ""

    readonly property string fileName: fileUrl === "" ? "untitled." + (language === "lua" ? "lua" : (language === "python" ? "py" : "js"))
                                                      : decodeURIComponent(fileUrl.replace(/[#?].*$/, "").split("/").pop())
    readonly property string languageLabel: language === "lua" ? "Lua" : (language === "python" ? "Python" : (language === "javascript" ? "JavaScript" : "Plain text"))
    readonly property string monoFamily: Qt.platform.os === "windows" ? "Consolas"
                                                                     : (Qt.platform.os === "osx" ? "Menlo" : "DejaVu Sans Mono")

    // Emitted when the hosting window should update its title.
    signal titleRequested(string newTitle)

    function setStatus(message, isError) {
        statusMessage = message;
        statusIsError = !!isError;
    }

    function updateTitle() {
        titleRequested("Script Editor - " + fileName + (modified ? " *" : ""));
    }
    onModifiedChanged: updateTitle()
    onFileNameChanged: updateTitle()  // not onFileUrlChanged: fileName may not have been re-evaluated yet there

    function setLanguage(lang) {
        language = lang;
        ScriptEditorBackend.attachHighlighter(textArea.textDocument, language);
    }

    // Runs action now, or asks the user first if there are unsaved changes.
    function confirmDiscard(label, action) {
        if (!modified) {
            action();
            return;
        }
        pendingActionLabel = label;
        pendingAction = action;
    }

    function setDocument(url, contents, isWritable) {
        loading = true;
        fileUrl = url;
        writable = isWritable;
        setLanguage(url === "" ? language : ScriptEditorBackend.languageForUrl(url));
        textArea.text = contents;
        savedText = contents;
        textArea.cursorPosition = 0;
        flick.contentY = 0;
        showSource = false;
        previewFlick.contentY = 0;
        if (isMarkdown) {
            lastLesson = url;
        }
        modified = false;
        loading = false;
        urlField.text = url;
        checkStatus();
    }

    // --- Actions -------------------------------------------------------------------------------------------------

    // Starter contents for a new script, per language: a working skeleton with the usual lifecycle and event hooks.
    function skeletonFor(lang) {
        if (lang === "javascript") {
            return [
                "//",
                "//  untitled.js",
                "//",
                "//  Entity script skeleton: lifecycle, interaction events and cleanup.",
                "//  Put this file's URL in an entity's \"script\" property.",
                "//",
                "//  Distributed under the Apache License, Version 2.0.",
                "//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html",
                "//",
                "",
                "(function () {",
                "    \"use strict\";",
                "",
                "    var DEBUG = true;",
                "    var TICK_MS = 1000;",
                "",
                "    var entityID = null;",
                "    var tickTimer = null;",
                "    var touchCount = 0;",
                "",
                "    function log(message) {",
                "        if (DEBUG) {",
                "            print(\"[untitled] \" + message);",
                "        }",
                "    }",
                "",
                "    function onTick() {",
                "        var props = Entities.getEntityProperties(entityID, [\"position\", \"name\"]);",
                "        log(props.name + \" at \" + JSON.stringify(props.position));",
                "    }",
                "",
                "    function Skeleton() {}",
                "",
                "    Skeleton.prototype = {",
                "        // Called once when the entity script is loaded.",
                "        preload: function (id) {",
                "            entityID = id;",
                "            tickTimer = Script.setInterval(onTick, TICK_MS);",
                "            log(\"preload \" + id);",
                "        },",
                "",
                "        // Mouse / laser click on the entity.",
                "        clickDownOnEntity: function (id, event) {",
                "            touchCount++;",
                "            log(\"clicked \" + touchCount + \" time(s), button \" + event.button);",
                "        },",
                "",
                "        // Avatar enters / leaves the entity's bounds (needs the entity to be a trigger).",
                "        enterEntity: function (id) {",
                "            log(\"avatar entered\");",
                "        },",
                "        leaveEntity: function (id) {",
                "            log(\"avatar left\");",
                "        },",
                "",
                "        // Called when the entity is deleted or the script is stopped.",
                "        unload: function () {",
                "            if (tickTimer !== null) {",
                "                Script.clearInterval(tickTimer);",
                "                tickTimer = null;",
                "            }",
                "            log(\"unload\");",
                "        }",
                "    };",
                "",
                "    return new Skeleton();",
                "});",
                ""
            ].join("\n");
        }
        if (lang === "lua") {
            return [
                "-- untitled.lua",
                "--",
                "-- Entity script skeleton. Put this file's URL in an entity's \"script\" property.",
                "-- Run also starts it as a client script, where only load, update and unload happen.",
                "",
                "local overte = require(\"overte\")",
                "",
                "local Skeleton = overte.class(overte.Behaviour)",
                "",
                "function Skeleton:on_load()",
                "    self.touches = 0",
                "    print(\"[untitled] loaded\")",
                "end",
                "",
                "function Skeleton:on_touch(who)",
                "    self.touches = self.touches + 1",
                "    self.entity:say(\"Welcome, \" .. who .. \" (touch \" .. self.touches .. \")\")",
                "end",
                "",
                "function Skeleton:on_unload()",
                "    print(\"[untitled] unloaded\")",
                "end",
                "",
                "overte.run(Skeleton)",
                ""
            ].join("\n");
        }
        if (lang === "python") {
            return [
                "# untitled.py",
                "#",
                "# Entity script skeleton (Skulpt, a Python 3 subset).",
                "# Put this file's URL in an entity's \"script\" property.",
                "",
                "import overte",
                "",
                "DEBUG = True",
                "visitors = {}",
                "",
                "",
                "def log(message):",
                "    if DEBUG:",
                "        print(\"[untitled] \" + message)",
                "",
                "",
                "def greeting(who, times):",
                "    if times == 1:",
                "        return \"Welcome, \" + who + \"!\"",
                "    return \"Welcome back, \" + who + \" (visit \" + str(times) + \")\"",
                "",
                "",
                "@overte.on_touch",
                "def touched(entity, who):",
                "    visitors[who] = visitors.get(who, 0) + 1",
                "    log(who + \" touched, total touches: \" + str(overte.count()))",
                "    entity.say(greeting(who, visitors[who]))",
                ""
            ].join("\n");
        }
        return "";
    }

    function newScript(lang) {
        confirmDiscard("Create a new script", function () {
            language = lang || language;
            setDocument("", skeletonFor(language), true);
            // A skeleton is not user work: a fresh script should not prompt to discard it.
            modified = false;
            setStatus("New " + languageLabel + " script");
        });
    }

    function openUrl(url) {
        if (!url) {
            return;
        }
        confirmDiscard("Open " + url, function () {
            setStatus("Loading " + url + " ...");
            ScriptEditorBackend.load(url);
        });
    }

    // Guide lessons live in .../guides/<guide>/NN.md (00-introduzione.md is the intro).
    function lessonUrl(delta) {
        var m = /^(.*\/)(\d\d)(-[^\/]*)?\.md$/.exec(fileUrl);
        if (!m) {
            return "";
        }
        var n = (m[3] ? 0 : parseInt(m[2], 10)) + delta;
        if (n < 0) {
            return "";
        }
        if (n === 0) {
            return m[1] + "00-introduzione.md";
        }
        return m[1] + (n < 10 ? "0" : "") + n + ".md";
    }

    // The buttons of a lesson. Only lessons on this computer, in the guides folder, may start scripts,
    // and only the ones that sit next to them.
    function lessonAction(link) {
        var folder = fileUrl.replace(/[?#].*$/, "").replace(/[^\/]*$/, "");
        var run = /^run:([\w-]+\.(js|lua|py))$/.exec(link);
        if (link.indexOf("stop:") !== 0 && !(run && /^file:.*\/tutorials\/guides\//i.test(folder))) {
            setStatus("This document is not allowed to run scripts", true);
            return;
        }
        // One example at a time, so that their objects do not pile up.
        if (lessonScript !== "" && ScriptEditorBackend.isRunning(lessonScript)) {
            ScriptEditorBackend.stopScript(lessonScript);
        }
        if (run) {
            lessonScript = folder + run[1];
            ScriptEditorBackend.runScript(lessonScript);
            setStatus("Running " + run[1] + ": look in front of you");
        } else {
            lessonScript = "";
            setStatus("Stopped");
        }
    }

    function openDialog() {
        confirmDiscard("Open another script", function () {
            ScriptEditorBackend.openFileDialog();
        });
    }

    function save() {
        if (fileUrl === "" || !writable) {
            saveAs();
            return;
        }
        ScriptEditorBackend.save(fileUrl, textArea.text);
    }

    function saveAs() {
        ScriptEditorBackend.saveAsDialog(textArea.text, fileName);
    }

    // Reset: throw away the edits and go back to the last saved / loaded version.
    function revert() {
        confirmDiscard("Revert to the saved version", function () {
            if (fileUrl === "") {
                setDocument("", "", true);
            } else {
                // Re-read from disk / network so external changes are picked up too.
                ScriptEditorBackend.load(fileUrl);
            }
            setStatus("Reverted");
        });
    }

    // Run, or restart (reset) the script if it is already running. Saves local edits first.
    function run() {
        if (fileUrl === "") {
            setStatus("Save the script before running it", true);
            saveAs();
            return;
        }
        if (modified && writable) {
            if (ScriptEditorBackend.save(fileUrl, textArea.text) !== "") {
                return;
            }
        } else if (modified) {
            setStatus("Remote script is read-only: running the original. Use Save As to edit a local copy.", true);
        }
        var wasRunning = ScriptEditorBackend.isRunning(fileUrl);
        ScriptEditorBackend.runScript(fileUrl);
        setStatus(wasRunning ? "Restarting " + fileName : "Running " + fileName);
        statusTimer.restart();
    }

    function stop() {
        if (fileUrl !== "") {
            ScriptEditorBackend.stopScript(fileUrl);
            setStatus("Stopping " + fileName);
            statusTimer.restart();
        }
    }

    function checkStatus() {
        scriptRunning = fileUrl !== "" && ScriptEditorBackend.isRunning(fileUrl);
    }

    function find(backwards) {
        var needle = findField.text;
        if (needle === "") {
            return;
        }
        showSource = true;  // matches are selected in the source
        var haystack = textArea.text.toLowerCase();
        needle = needle.toLowerCase();
        var index;
        if (backwards) {
            var from = textArea.selectionStart - 1;
            index = from < 0 ? -1 : haystack.lastIndexOf(needle, from);
            if (index < 0) {
                index = haystack.lastIndexOf(needle);
            }
        } else {
            index = haystack.indexOf(needle, textArea.selectionEnd);
            if (index < 0) {
                index = haystack.indexOf(needle);
            }
        }
        if (index < 0) {
            setStatus("\"" + findField.text + "\" not found", true);
            return;
        }
        textArea.select(index, index + needle.length);
        setStatus("Found at line " + (textArea.text.substring(0, index).split("\n").length));
    }

    function gotoLine(line) {
        var lines = textArea.text.split("\n");
        line = Math.max(1, Math.min(line, lines.length));
        showSource = true;
        var pos = 0;
        for (var i = 0; i < line - 1; i++) {
            pos += lines[i].length + 1;
        }
        textArea.cursorPosition = pos;
        textArea.forceActiveFocus();
    }

    // --- Backend connections -----------------------------------------------------------------------------------

    Connections {
        target: ScriptEditorBackend
        function onLoaded(url, contents, isWritable, error) {
            if (error !== "") {
                setStatus(error, true);
                return;
            }
            setDocument(url, contents, isWritable);
            setStatus("Opened " + fileName + (isWritable ? "" : " (read-only)"));
        }
        function onSaved(url, error) {
            if (error !== "") {
                setStatus(error, true);
                return;
            }
            fileUrl = url;
            writable = true;
            savedText = textArea.text;
            modified = false;
            urlField.text = url;
            setLanguage(ScriptEditorBackend.languageForUrl(url));
            setStatus("Saved " + fileName);
            checkStatus();
        }
        function onOpenRequested(url) {
            var pending = ScriptEditorBackend.takePendingUrl();
            if (pending !== "") {
                openUrl(pending);
            }
        }
    }

    Connections {
        target: typeof ScriptDiscoveryService !== "undefined" ? ScriptDiscoveryService : null
        ignoreUnknownSignals: true
        function onScriptCountChanged() {
            statusTimer.restart();
        }
    }

    // Status checker: polls the running state of the open script.
    Timer {
        id: statusTimer
        interval: 1000
        repeat: true
        running: editor.visible
        triggeredOnStart: true
        onTriggered: checkStatus()
    }

    Component.onCompleted: {
        ScriptEditorBackend.attachHighlighter(textArea.textDocument, language);
        updateTitle();
        var pending = ScriptEditorBackend.takePendingUrl();
        if (pending !== "") {
            openUrl(pending);
        }
        textArea.forceActiveFocus();
    }

    // --- Layout --------------------------------------------------------------------------------------------------

    Column {
        id: header
        anchors { left: parent.left; right: parent.right; top: parent.top; margins: 8 }
        spacing: 6

        // Toolbar.
        Flow {
            width: parent.width
            spacing: 4

            HifiControls.Button {
                text: "New JS"; width: 84; height: 28; color: hifi.buttons.black; colorScheme: hifi.colorSchemes.dark
                onClicked: newScript("javascript")
            }
            HifiControls.Button {
                text: "New Lua"; width: 84; height: 28; color: hifi.buttons.black; colorScheme: hifi.colorSchemes.dark
                onClicked: newScript("lua")
            }
            HifiControls.Button {
                text: "New Py"; width: 84; height: 28; color: hifi.buttons.black; colorScheme: hifi.colorSchemes.dark
                onClicked: newScript("python")
            }
            HifiControls.Button {
                text: "Open"; width: 84; height: 28; color: hifi.buttons.black; colorScheme: hifi.colorSchemes.dark
                onClicked: openDialog()
            }
            HifiControls.Button {
                text: "Save"; width: 84; height: 28; color: hifi.buttons.blue; colorScheme: hifi.colorSchemes.dark
                enabled: modified || fileUrl === ""
                onClicked: save()
            }
            HifiControls.Button {
                text: "Save As"; width: 84; height: 28; color: hifi.buttons.black; colorScheme: hifi.colorSchemes.dark
                onClicked: saveAs()
            }
            HifiControls.Button {
                text: "Revert"; width: 84; height: 28; color: hifi.buttons.black; colorScheme: hifi.colorSchemes.dark
                enabled: modified
                onClicked: revert()
            }
            HifiControls.Button {
                text: scriptRunning ? "Restart" : "Run"; width: 84; height: 28
                color: hifi.buttons.blue; colorScheme: hifi.colorSchemes.dark
                onClicked: run()
            }
            HifiControls.Button {
                text: "Stop"; width: 84; height: 28; color: hifi.buttons.red; colorScheme: hifi.colorSchemes.dark
                enabled: scriptRunning
                onClicked: stop()
            }
            HifiControls.Button {
                text: wrapLines ? "Wrap: On" : "Wrap: Off"; width: 84; height: 28
                visible: !isMarkdown  // Markdown always wraps
                color: hifi.buttons.black; colorScheme: hifi.colorSchemes.dark
                onClicked: {
                    if (language === "text") {
                        wrapText = !wrapText;
                    } else {
                        wrapScripts = !wrapScripts;
                    }
                }
            }
            HifiControls.Button {
                text: "< Back to lesson"; width: 150; height: 28
                visible: !isMarkdown && lastLesson !== ""
                color: hifi.buttons.blue; colorScheme: hifi.colorSchemes.dark
                onClicked: openUrl(lastLesson)
            }
            HifiControls.Button {
                text: showSource ? "Preview" : "Source"; width: 84; height: 28
                visible: isMarkdown
                color: hifi.buttons.black; colorScheme: hifi.colorSchemes.dark
                onClicked: showSource = !showSource
            }
        }

        // Url / path bar and find bar.
        Row {
            width: parent.width
            spacing: 4

            HifiControls.TextField {
                id: urlField
                width: parent.width - prevLessonButton.width - nextLessonButton.width - loadButton.width - findField.width - findNextButton.width - 5 * parent.spacing
                height: 28
                colorScheme: hifi.colorSchemes.dark
                placeholderText: "Script path or URL (file:///, http://, atp:/)"
                onAccepted: openUrl(text)
            }
            HifiControls.Button {
                id: prevLessonButton
                text: "< Lesson"; height: 28; color: hifi.buttons.black; colorScheme: hifi.colorSchemes.dark
                visible: lessonUrl(0) !== ""
                width: visible ? 80 : 0
                enabled: lessonUrl(-1) !== ""
                onClicked: openUrl(lessonUrl(-1))
            }
            HifiControls.Button {
                id: nextLessonButton
                text: "Lesson >"; height: 28; color: hifi.buttons.black; colorScheme: hifi.colorSchemes.dark
                visible: lessonUrl(0) !== ""
                width: visible ? 80 : 0
                onClicked: openUrl(lessonUrl(1))
            }
            HifiControls.Button {
                id: loadButton
                text: "Load"; width: 60; height: 28; color: hifi.buttons.black; colorScheme: hifi.colorSchemes.dark
                onClicked: openUrl(urlField.text)
            }
            HifiControls.TextField {
                id: findField
                width: Math.min(180, parent.width * 0.25)
                height: 28
                colorScheme: hifi.colorSchemes.dark
                placeholderText: "Find (Ctrl+F)"
                onAccepted: find(false)
                Keys.onEscapePressed: textArea.forceActiveFocus()
            }
            HifiControls.Button {
                id: findNextButton
                text: "Next"; width: 56; height: 28; color: hifi.buttons.black; colorScheme: hifi.colorSchemes.dark
                onClicked: find(false)
            }
        }
    }

    // Editor area: line number gutter + highlighted text.
    Rectangle {
        id: editorFrame
        anchors { left: parent.left; right: parent.right; top: header.bottom; bottom: statusBar.top; margins: 8 }
        color: "#1E1E1E"
        border.color: textArea.activeFocus ? hifi.colors.primaryHighlight : "#3C3C3C"
        border.width: 1
        clip: true

        Flickable {
            id: flick
            visible: !editor.preview
            anchors.fill: parent
            anchors.margins: 1
            boundsBehavior: Flickable.StopAtBounds
            QQC2.ScrollBar.vertical: QQC2.ScrollBar { policy: QQC2.ScrollBar.AsNeeded }
            QQC2.ScrollBar.horizontal: QQC2.ScrollBar { policy: QQC2.ScrollBar.AsNeeded }

            QQC2.TextArea.flickable: QQC2.TextArea {
                id: textArea
                font.family: editor.monoFamily
                font.pixelSize: 14
                color: "#D4D4D4"
                selectionColor: "#264F78"
                selectedTextColor: "#FFFFFF"
                selectByMouse: true
                persistentSelection: true
                wrapMode: editor.wrapLines ? TextEdit.Wrap : TextEdit.NoWrap
                textFormat: TextEdit.PlainText
                readOnly: false
                tabStopDistance: fontMetrics.averageCharacterWidth * 4
                leftPadding: gutter.width + 6
                topPadding: 4
                bottomPadding: 4
                rightPadding: 8
                background: Item { }

                onTextChanged: {
                    if (!editor.loading) {
                        editor.modified = text !== editor.savedText;
                    }
                }

                // Current line highlight.
                Rectangle {
                    x: gutter.width
                    y: textArea.cursorRectangle.y
                    width: Math.max(textArea.width, flick.width) - gutter.width
                    height: textArea.cursorRectangle.height
                    color: "#2A2D2E"
                    z: -1
                    visible: textArea.activeFocus
                }

                // Line number gutter.
                Rectangle {
                    id: gutter
                    x: 0
                    y: 0
                    width: lineNumbers.implicitWidth + 16
                    height: Math.max(textArea.height, flick.height)
                    color: "#252526"

                    Text {
                        id: lineNumbers
                        x: 8
                        y: textArea.topPadding
                        font: textArea.font
                        color: "#858585"
                        horizontalAlignment: Text.AlignRight
                        width: implicitWidth
                        text: {
                            // Read these so the numbers are recomputed when the layout changes.
                            var layout = [textArea.width, textArea.contentHeight, textArea.lineCount];
                            var lines = textArea.text.split("\n");
                            var numbers = [];
                            var position = 0;
                            for (var i = 0; i < lines.length; i++) {
                                if (editor.wrapLines) {
                                    // Leave blank rows next to the continuation of a wrapped line.
                                    var r = textArea.positionToRectangle(position);
                                    var row = Math.round((r.y - textArea.topPadding) / Math.max(1, r.height));
                                    while (numbers.length < row) {
                                        numbers.push("");
                                    }
                                    position += lines[i].length + 1;
                                }
                                numbers.push(i + 1);
                            }
                            return numbers.join("\n");
                        }
                    }
                }

                Keys.onPressed: {
                    var ctrl = (event.modifiers & Qt.ControlModifier) !== 0;
                    var shift = (event.modifiers & Qt.ShiftModifier) !== 0;
                    if (ctrl && event.key === Qt.Key_S) {
                        shift ? saveAs() : save();
                        event.accepted = true;
                    } else if (ctrl && event.key === Qt.Key_O) {
                        openDialog();
                        event.accepted = true;
                    } else if ((ctrl && event.key === Qt.Key_R) || event.key === Qt.Key_F5) {
                        run();
                        event.accepted = true;
                    } else if (ctrl && event.key === Qt.Key_F) {
                        if (textArea.selectedText !== "" && textArea.selectedText.indexOf("\n") < 0) {
                            findField.text = textArea.selectedText;
                        }
                        findField.forceActiveFocus();
                        findField.selectAll();
                        event.accepted = true;
                    } else if (event.key === Qt.Key_F3) {
                        find(shift);
                        event.accepted = true;
                    } else if (event.key === Qt.Key_Tab && !ctrl) {
                        textArea.remove(textArea.selectionStart, textArea.selectionEnd);
                        textArea.insert(textArea.cursorPosition, "    ");
                        event.accepted = true;
                    } else if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter) && !ctrl) {
                        // Auto-indent: keep the current indentation, add a level after an opening block.
                        textArea.remove(textArea.selectionStart, textArea.selectionEnd);
                        var pos = textArea.cursorPosition;
                        var lineStart = textArea.text.lastIndexOf("\n", pos - 1) + 1;
                        var line = textArea.getText(lineStart, pos);
                        var indent = line.match(/^[ \t]*/)[0];
                        var trimmed = line.replace(/\s+$/, "");
                        var opens = /[{(\[]$/.test(trimmed);
                        if (editor.language === "lua") {
                            opens = opens || /\b(then|do|else|repeat)$/.test(trimmed) ||
                                    /\bfunction\b[^)]*\)$/.test(trimmed);
                        }
                        if (editor.language === "python") {
                            opens = /:$/.test(trimmed);
                        }
                        textArea.insert(pos, "\n" + indent + (opens ? "    " : ""));
                        event.accepted = true;
                    }
                }
            }
        }

        // Formatted Markdown.
        Rectangle {
            anchors.fill: parent
            anchors.margins: 1
            visible: editor.preview
            color: "#FAFAFA"

            Flickable {
                id: previewFlick
                anchors.fill: parent
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                contentWidth: width
                contentHeight: previewText.height
                QQC2.ScrollBar.vertical: QQC2.ScrollBar { policy: QQC2.ScrollBar.AsNeeded }

                TextEdit {
                    id: previewText
                    width: previewFlick.width
                    padding: 16
                    readOnly: true
                    selectByMouse: true
                    textFormat: TextEdit.RichText
                    wrapMode: TextEdit.Wrap
                    color: "#1E1E1E"
                    font.pixelSize: 16
                    text: editor.preview ? Markdown.toHtml(textArea.text) : ""
                    onLinkActivated: {
                        if (/^(run|stop):/.test(link)) {
                            lessonAction(link);
                            return;
                        }
                        var target = link;
                        if (!/^[a-z][a-z0-9+.-]*:/i.test(link)) {
                            target = editor.fileUrl.replace(/[?#].*$/, "").replace(/[^\/]*$/, "") + link;
                        }
                        // Only other documents open here; web pages are left alone.
                        if (/\.(md|markdown|js|lua|py|txt)([?#]|$)/i.test(target)) {
                            openUrl(target);
                        } else {
                            setStatus("Link: " + target);
                        }
                    }

                    // A hand over the links and buttons.
                    MouseArea {
                        anchors.fill: parent
                        acceptedButtons: Qt.NoButton
                        cursorShape: previewText.hoveredLink ? Qt.PointingHandCursor : Qt.IBeamCursor
                    }
                }
            }
        }

        // Interface passes wheel turns on without their timing, which the Flickable's own scrolling relies on,
        // so move a fixed distance for each notch. Clicks go through to the text below.
        MouseArea {
            anchors.fill: parent
            acceptedButtons: Qt.NoButton
            onWheel: {
                var view = editor.preview ? previewFlick : flick;
                var step = 80 / 120;  // pixels for each unit of wheel angle: 80 for a notch
                var sideways = (wheel.modifiers & Qt.ShiftModifier) !== 0;
                var x = sideways ? wheel.angleDelta.y : wheel.angleDelta.x;
                var y = sideways ? 0 : wheel.angleDelta.y;
                view.cancelFlick();
                view.contentX = Math.max(0, Math.min(view.contentX - x * step, view.contentWidth - view.width));
                view.contentY = Math.max(0, Math.min(view.contentY - y * step, view.contentHeight - view.height));
                wheel.accepted = true;
            }
        }

        FontMetrics {
            id: fontMetrics
            font: textArea.font
        }

        // Keep the cursor visible while typing / navigating.
        Connections {
            target: textArea
            function onCursorRectangleChanged() {
                var r = textArea.cursorRectangle;
                if (r.y < flick.contentY) {
                    flick.contentY = r.y;
                } else if (r.y + r.height > flick.contentY + flick.height) {
                    flick.contentY = r.y + r.height - flick.height;
                }
                if (r.x < flick.contentX + gutter.width) {
                    flick.contentX = Math.max(0, r.x - gutter.width - 20);
                } else if (r.x > flick.contentX + flick.width - 20) {
                    flick.contentX = r.x - flick.width + 20;
                }
            }
        }
    }

    // Status bar: status checker for the open script.
    Rectangle {
        id: statusBar
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
        height: 26
        color: "#2D2D30"

        Row {
            id: statusLeft
            anchors { left: parent.left; leftMargin: 8; verticalCenter: parent.verticalCenter }
            spacing: 10

            // Running indicator.
            Rectangle {
                width: 10; height: 10; radius: 5
                anchors.verticalCenter: parent.verticalCenter
                color: scriptRunning ? "#4EC94E" : (fileUrl === "" ? "#6E6E6E" : "#C94E4E")
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                color: hifi.colors.lightGrayText
                font.pixelSize: 12
                text: fileUrl === "" ? "Not saved" : (scriptRunning ? "Running" : "Stopped")
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                color: modified ? "#E5C07B" : hifi.colors.lightGrayText
                font.pixelSize: 12
                text: modified ? "Modified" : "Saved"
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                color: hifi.colors.lightGrayText
                font.pixelSize: 12
                text: (writable ? "" : "Read-only  ") + languageLabel
            }
        }

        Text {
            id: statusText
            anchors {
                left: statusLeft.right; leftMargin: 16
                right: cursorInfo.left; rightMargin: 16
                verticalCenter: parent.verticalCenter
            }
            elide: Text.ElideRight
            color: statusIsError ? "#F48771" : hifi.colors.lightGrayText
            font.pixelSize: 12
            text: statusMessage
        }

        Text {
            id: cursorInfo
            anchors { right: parent.right; rightMargin: 8; verticalCenter: parent.verticalCenter }
            color: hifi.colors.lightGrayText
            font.pixelSize: 12
            text: {
                var before = textArea.text.substring(0, textArea.cursorPosition);
                var line = before.split("\n").length;
                var col = textArea.cursorPosition - before.lastIndexOf("\n");
                return "Ln " + line + ", Col " + col;
            }
        }
    }

    // Confirmation for discarding unsaved changes.
    Rectangle {
        anchors.fill: parent
        color: "#B0000000"
        visible: pendingAction !== null
        z: 100

        MouseArea { anchors.fill: parent }  // block input to the editor

        Rectangle {
            anchors.centerIn: parent
            width: Math.min(parent.width - 40, 380)
            height: 130
            color: hifi.colors.baseGray
            border.color: hifi.colors.primaryHighlight
            radius: 4

            Text {
                anchors { left: parent.left; right: parent.right; top: parent.top; margins: 14 }
                wrapMode: Text.WordWrap
                color: hifi.colors.white
                font.pixelSize: 14
                text: fileName + " has unsaved changes.\n" + pendingActionLabel + " and discard them?"
            }
            Row {
                anchors { right: parent.right; bottom: parent.bottom; margins: 12 }
                spacing: 6
                HifiControls.Button {
                    text: "Cancel"; height: 28; color: hifi.buttons.black; colorScheme: hifi.colorSchemes.dark
                    onClicked: { pendingAction = null; }
                }
                HifiControls.Button {
                    text: "Discard"; height: 28; color: hifi.buttons.red; colorScheme: hifi.colorSchemes.dark
                    onClicked: {
                        var action = pendingAction;
                        pendingAction = null;
                        modified = false;
                        action();
                    }
                }
            }
        }
    }
}
