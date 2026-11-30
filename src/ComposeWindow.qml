import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// Writing a message in a window of its own, the default. Closing it with
// words written asks first.
ApplicationWindow {
    id: window
    // A Draft from backend.newDraft().
    required property var draft
    // Set once the message is sent or the words are given up, so closing
    // doesn't ask.
    property bool done: false

    width: 780
    height: 720
    minimumWidth: 480
    minimumHeight: 400
    visible: true
    title: (pane.subjectField.text || pane.title) + " — Post"
    color: theme.background

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground
    // The terminal look uses Omarchy's monospace font throughout.
    font.family: backend.fontFamily

    readonly property color dim: Qt.tint(theme.foreground, Qt.rgba(theme.background.r, theme.background.g, theme.background.b, 0.45))
    readonly property color surface: theme.colors.lighter_background || Qt.tint(theme.background, Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.04))
    readonly property int corner: backend.look === "terminal" ? 0 : theme.radius

    Shortcut { sequence: "Ctrl+W"; enabled: !discard.opened; onActivated: window.close() }

    // What went wrong sending shows here, where the words are.
    Connections {
        target: backend
        function onNotice(text) {
            if (window.active) {
                notice.text = text
                noticeTimer.restart()
            }
        }
    }

    onClosing: close => {
        if (!done && pane.dirty) {
            close.accepted = false
            discard.open()
            return
        }
        draft.discard()
        destroy()
    }

    ColumnLayout {
        anchors.fill: parent
        LayoutMirroring.enabled: Qt.application.layoutDirection === Qt.RightToLeft
        LayoutMirroring.childrenInherit: true
        spacing: 0

        ComposePane {
            id: pane
            objectName: "composer"
            Layout.fillWidth: true
            Layout.fillHeight: true
            textSize: theme.textSize + 2
            dim: window.dim
            surface: window.surface
            line: theme.colors.selection
            active: window.active && !discard.opened
            onCancelRequested: window.close()
            onSent: {
                window.done = true
                window.close()
            }
            Component.onCompleted: start(window.draft)
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: notice.implicitHeight + 12
            color: window.surface
            Label {
                id: notice
                anchors.fill: parent
                anchors.leftMargin: 14
                anchors.rightMargin: 14
                verticalAlignment: Text.AlignVCenter
                elide: Text.ElideRight
                font.pixelSize: theme.textSize
                color: notice.text !== "" ? theme.foreground : window.dim
                text: ""
                Label {
                    anchors.verticalCenter: parent.verticalCenter
                    visible: notice.text === ""
                    text: qsTr("Ctrl+Enter send · Ctrl+Shift+A attach · Esc close")
                    color: window.dim
                    font.pixelSize: theme.textSize
                }
            }
            Timer {
                id: noticeTimer
                interval: 5000
                onTriggered: notice.text = ""
            }
        }
    }

    Dialog {
        id: discard
        objectName: "discard"
        anchors.centerIn: Overlay.overlay
        modal: true
        title: qsTr("Discard this message?")
        Material.roundedScale: window.corner
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: window.corner
        }
        onAccepted: {
            window.done = true
            window.close()
        }
        onRejected: pane.focusBody()
        footer: DialogButtonBox {
            LayoutMirroring.enabled: Qt.application.layoutDirection === Qt.RightToLeft
            background: Item {}
            Button {
                text: qsTr("Keep writing")
                flat: true
                Material.roundedScale: window.corner
                DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
            }
            Button {
                text: qsTr("Discard")
                flat: true
                Material.roundedScale: window.corner
                Material.foreground: theme.colors.red
                DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole
            }
        }
        // A dialog sizes itself to its content's implicit size.
        Item {
            LayoutMirroring.enabled: Qt.application.layoutDirection === Qt.RightToLeft
            implicitWidth: 360
            implicitHeight: discardText.implicitHeight
            Label {
                id: discardText
                width: parent.width
                wrapMode: Text.Wrap
                text: qsTr("What you've written so far will be lost.")
                color: window.dim
                font.pixelSize: theme.textSize
            }
        }
    }

    Component.onCompleted: requestActivate()
}
