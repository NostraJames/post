import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material

// A message in a window of its own, opened by double-clicking it or with
// Enter. It keeps its folder when the main window moves on.
ApplicationWindow {
    id: window
    // A MessageView from backend.view().
    required property var view
    // Writes a reply or forward: function(kind, uid, folder).
    property var compose: null
    // Called as it closes, so the main window forgets it.
    property var release: null

    width: 820
    height: 760
    minimumWidth: 480
    minimumHeight: 360
    visible: true
    title: (view.data.subject || qsTr("(no subject)")) + " — Post"
    color: theme.background

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground
    // The terminal look uses Omarchy's monospace font throughout.
    font.family: backend.fontFamily

    readonly property color dim: Qt.tint(theme.foreground, Qt.rgba(theme.background.r, theme.background.g, theme.background.b, 0.45))
    readonly property color surface: theme.colors.lighter_background || Qt.tint(theme.background, Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.04))

    function write(kind) {
        if (compose)
            compose(kind, view.uid, view.folder)
    }

    Shortcut { sequences: ["Escape", "Ctrl+W", "Q"]; onActivated: window.close() }
    Shortcut { sequence: "R"; onActivated: window.write("reply") }
    Shortcut { sequence: "A"; onActivated: window.write("replyAll") }
    Shortcut { sequence: "F"; onActivated: window.write("forward") }
    Shortcut { sequence: "E"; onActivated: reader.archive() }
    Shortcut { sequences: ["#", "Delete"]; onActivated: reader.trash() }
    Shortcut { sequence: "S"; onActivated: reader.star() }
    Shortcut { sequence: "U"; onActivated: reader.toggleRead() }
    Shortcut { sequence: "O"; onActivated: reader.openInBrowser() }
    Shortcut { sequence: "Space"; onActivated: reader.page(1) }
    Shortcut { sequence: "Shift+Space"; onActivated: reader.page(-1) }

    // Archived or trashed, here or in the main window: nothing left to show.
    Connections {
        target: window.view
        function onGone() { window.close() }
    }

    onClosing: {
        if (release)
            release()
        view.release()
        destroy()
    }

    ReaderPane {
        id: reader
        objectName: "popoutReader"
        anchors.fill: parent
        LayoutMirroring.enabled: Qt.application.layoutDirection === Qt.RightToLeft
        LayoutMirroring.childrenInherit: true
        textSize: theme.textSize + 2
        dim: window.dim
        surface: window.surface
        line: theme.colors.selection
        message: window.view.data
        uid: window.view.uid
        folder: window.view.folder
        canPopOut: false
        onComposeRequested: kind => window.write(kind)
    }

    Component.onCompleted: requestActivate()
}
