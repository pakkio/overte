//
//  TabletScriptEditor.qml
//
//  Created by Overte e.V. on 2026-12-05.
//  Copyright 2026 Overte e.V.
//
//  Tablet page hosting the script editor.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

import QtQuick 2.7

import stylesUit 1.0
import "content"

Rectangle {
    id: root
    objectName: "ScriptEditor"
    property string title: "Script Editor"
    signal sendToScript(var message);

    HifiConstants { id: hifi }
    color: hifi.colors.baseGray

    property bool keyboardEnabled: HMD.active
    property bool keyboardRaised: false

    ScriptEditorContent {
        anchors.fill: parent
        onTitleRequested: root.title = newTitle
    }
}
