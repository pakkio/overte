//
//  ScriptEditor.qml
//
//  Created by Overte e.V. on 2026-12-05.
//  Copyright 2026 Overte e.V.
//
//  Desktop window hosting the script editor (Edit > Script Editor...).
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

import QtQuick 2.7
import Qt.labs.settings 1.0

import stylesUit 1.0
import "../../windows" as Windows
import "content"

Windows.Window {
    id: root
    objectName: "ScriptEditor"
    title: "Script Editor"
    resizable: true
    destroyOnHidden: false
    destroyOnCloseButton: false
    width: 900
    height: 640
    minSize: Qt.vector2d(560, 320)
    maxSize: Qt.vector2d(3840, 2160)

    HifiConstants { id: hifi }

    Settings {
        category: "Overlay.ScriptEditor"
        property alias x: root.x
        property alias y: root.y
        property alias width: root.width
        property alias height: root.height
    }

    Item {
        width: root.width
        height: root.height

        ScriptEditorContent {
            anchors.fill: parent
            onTitleRequested: root.title = newTitle
        }
    }
}
