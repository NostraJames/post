import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: win
    width: 1280
    height: 800
    minimumWidth: 900
    minimumHeight: 520
    visible: true
    title: backend.account ? "Post — " + backend.account : "Post"
    color: theme.background

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    // Text that matters less, and the surfaces beside the main one, mixed
    // from the theme so they read on light and dark themes alike.
    readonly property color dim: Qt.tint(theme.foreground, Qt.rgba(theme.background.r, theme.background.g, theme.background.b, 0.45))
    readonly property color surface: theme.colors.lighter_background || Qt.tint(theme.background, Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.04))
    readonly property color line: theme.colors.selection
    readonly property int textSize: theme.textSize + 2

    // 0 reads the open message, 1 writes one.
    property int mode: 0
    // What `post mailto:…` asked for, until there's an account to write from.
    property var pendingMailto: typeof mailto !== "undefined" ? mailto : null
    readonly property bool ready: backend.state === "ready"
    // Single keys are letters while a field has the keyboard.
    readonly property bool typing: activeFocusItem instanceof TextInput || activeFocusItem instanceof TextEdit
    readonly property bool reading: ready && mode === 0 && !typing && !help.opened && !discard.opened
    readonly property bool canArchive: backend.currentRole === "inbox" || backend.currentRole === ""
    readonly property bool canTrash: backend.currentRole !== "trash"

    function compose(kind) {
        if (!ready)
            return
        composer.start(kind, backend.draft(kind))
        mode = 1
    }
    function closeComposer() {
        mode = 0
        backend.clearDraft()
        list.focusList()
    }
    function showNotice(text) {
        status.notice = text
        noticeTimer.restart()
    }

    Connections {
        target: backend
        function onNotice(text) { win.showNotice(text) }
        // The sign-in fields give the keyboard up once they're gone, and a
        // mail link Post was opened with becomes a message to write.
        function onStateChanged() {
            if (backend.state !== "ready" || win.mode !== 0)
                return
            list.focusList()
            if (win.pendingMailto && win.pendingMailto.to !== undefined) {
                const fields = win.pendingMailto
                win.pendingMailto = null
                composer.start("new", fields)
                win.mode = 1
            }
        }
        function onSent() { win.closeComposer() }
    }

    Shortcut { sequence: "?"; enabled: !win.typing; onActivated: help.opened ? help.close() : help.open() }
    Shortcut { sequence: "F1"; onActivated: help.opened ? help.close() : help.open() }
    Shortcut { sequence: "Q"; enabled: !win.typing && win.mode === 0; onActivated: Qt.quit() }
    Shortcut { sequence: "Ctrl+Q"; onActivated: win.mode === 1 && composer.dirty ? discard.ask(true) : Qt.quit() }

    Shortcut { sequences: ["J", "Down"]; enabled: win.reading; onActivated: list.move(1) }
    Shortcut { sequences: ["K", "Up"]; enabled: win.reading; onActivated: list.move(-1) }
    Shortcut { sequence: "Space"; enabled: win.reading; onActivated: reader.page(1) }
    Shortcut { sequence: "Shift+Space"; enabled: win.reading; onActivated: reader.page(-1) }
    Shortcut { sequence: "C"; enabled: win.reading; onActivated: win.compose("new") }
    Shortcut { sequence: "R"; enabled: win.reading && backend.openUid > 0; onActivated: win.compose("reply") }
    Shortcut { sequence: "A"; enabled: win.reading && backend.openUid > 0; onActivated: win.compose("replyAll") }
    Shortcut { sequence: "F"; enabled: win.reading && backend.openUid > 0; onActivated: win.compose("forward") }
    Shortcut { sequence: "E"; enabled: win.reading && win.canArchive && backend.openUid > 0; onActivated: backend.archive(backend.openUid) }
    Shortcut { sequences: ["#", "Delete"]; enabled: win.reading && win.canTrash && backend.openUid > 0; onActivated: backend.trash(backend.openUid) }
    Shortcut { sequence: "S"; enabled: win.reading && backend.openUid > 0; onActivated: backend.toggleStar(backend.openUid) }
    Shortcut { sequence: "U"; enabled: win.reading && backend.openUid > 0; onActivated: backend.toggleRead(backend.openUid) }
    Shortcut { sequence: "O"; enabled: win.reading && backend.reader.hasHtml === true; onActivated: backend.openInBrowser() }
    Shortcut { sequence: "/"; enabled: win.reading; onActivated: list.focusSearch() }
    Shortcut { sequence: "Ctrl+F"; enabled: win.ready && win.mode === 0; onActivated: list.focusSearch() }
    Shortcut { sequences: [StandardKey.Undo]; enabled: win.ready && win.mode === 0 && !win.typing && backend.canUndo; onActivated: backend.undo() }
    Shortcut { sequence: "Ctrl+R"; enabled: backend.account !== "" && backend.state !== "setup"; onActivated: backend.reconnect() }
    Shortcut {
        sequence: "Escape"
        enabled: win.ready && win.mode === 0 && !help.opened
        onActivated: {
            if (backend.searchQuery !== "" || list.searching)
                list.clearSearch()
            else
                backend.closeMessage()
        }
    }
    Repeater {
        model: 9
        delegate: Item {
            required property int index
            Shortcut {
                sequence: String(index + 1)
                enabled: win.reading && index < backend.folders.length
                onActivated: backend.openFolder(backend.folders[index].id)
            }
        }
    }

    // Right-to-left languages mirror the window; the Translator sets the
    // application's layout direction.
    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true

        StackLayout {
            anchors.fill: parent
            currentIndex: backend.state === "setup" ? 0 : backend.state === "connecting" && !backend.folders.length ? 1 : 2

            SetupPane {
                objectName: "setup"
                textSize: win.textSize
                dim: win.dim
                surface: win.surface
                line: win.line
            }

            // Connecting, before there's anything to show.
            Item {
                ColumnLayout {
                    anchors.centerIn: parent
                    spacing: 16
                    BusyIndicator {
                        Layout.alignment: Qt.AlignHCenter
                        running: visible
                    }
                    Label {
                        Layout.alignment: Qt.AlignHCenter
                        text: qsTr("Connecting to Gmail…")
                        font.pixelSize: win.textSize
                        color: win.dim
                    }
                    Label {
                        Layout.alignment: Qt.AlignHCenter
                        Layout.maximumWidth: 480
                        visible: backend.error !== ""
                        text: backend.error
                        wrapMode: Text.Wrap
                        horizontalAlignment: Text.AlignHCenter
                        color: theme.colors.red
                        font.pixelSize: theme.textSize
                    }
                }
            }

            ColumnLayout {
                spacing: 0

                RowLayout {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    spacing: 0

                    Sidebar {
                        Layout.preferredWidth: Math.max(200, win.textSize * 15)
                        Layout.fillHeight: true
                        textSize: win.textSize
                        dim: win.dim
                        surface: win.surface
                        onComposeRequested: win.compose("new")
                    }
                    Rectangle { Layout.fillHeight: true; Layout.preferredWidth: 1; color: win.line }

                    MessageListPane {
                        id: list
                        objectName: "messageList"
                        Layout.preferredWidth: Math.max(340, Math.round(win.width * 0.3))
                        Layout.fillHeight: true
                        textSize: win.textSize
                        dim: win.dim
                        line: win.line
                    }
                    Rectangle { Layout.fillHeight: true; Layout.preferredWidth: 1; color: win.line }

                    StackLayout {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        currentIndex: win.mode

                        ReaderPane {
                            id: reader
                            objectName: "reader"
                            textSize: win.textSize
                            dim: win.dim
                            surface: win.surface
                            line: win.line
                            canArchive: win.canArchive
                            canTrash: win.canTrash
                            onComposeRequested: kind => win.compose(kind)
                        }
                        ComposePane {
                            id: composer
                            objectName: "composer"
                            textSize: win.textSize
                            dim: win.dim
                            surface: win.surface
                            line: win.line
                            active: win.mode === 1 && !discard.opened
                            onCancelRequested: dirty ? discard.ask(false) : win.closeComposer()
                        }
                    }
                }

                // The status line: what went wrong, what just happened, or
                // the keys for what's on screen.
                Rectangle {
                    id: status
                    objectName: "status"
                    property string notice: ""
                    Layout.fillWidth: true
                    Layout.preferredHeight: statusRow.implicitHeight + 12
                    color: win.surface

                    Rectangle { anchors.top: parent.top; width: parent.width; height: 1; color: win.line }

                    RowLayout {
                        id: statusRow
                        anchors.fill: parent
                        anchors.leftMargin: 14
                        anchors.rightMargin: 14
                        spacing: 16

                        Label {
                            objectName: "statusText"
                            Layout.fillWidth: true
                            elide: Text.ElideRight
                            font.pixelSize: theme.textSize
                            color: backend.error !== "" && status.notice === "" ? theme.colors.red
                                 : status.notice !== "" ? theme.foreground : win.dim
                            text: status.notice !== "" ? status.notice
                                : backend.error !== "" ? backend.error
                                : win.mode === 1 ? qsTr("Ctrl+Enter send · Ctrl+Shift+A attach · Esc close")
                                : qsTr("c compose · r reply · a all · f forward · e archive · # trash · s star · / search · ? keys")
                        }
                        Label {
                            visible: status.notice !== "" && backend.canUndo
                            text: qsTr("Ctrl+Z undo")
                            color: theme.accent
                            font.pixelSize: theme.textSize
                        }
                    }
                    Timer {
                        id: noticeTimer
                        interval: 5000
                        onTriggered: status.notice = ""
                    }
                }
            }
        }
    }

    // Closing with unsent words asks first; Escape keeps writing.
    Dialog {
        id: discard
        objectName: "discard"
        property bool quitAfter: false
        function ask(quit) {
            quitAfter = quit
            open()
        }
        anchors.centerIn: Overlay.overlay
        modal: true
        title: qsTr("Discard this message?")
        Material.roundedScale: theme.radius
        background: Rectangle {
            color: theme.background
            border.color: win.line
            radius: theme.radius
        }
        onAccepted: {
            win.closeComposer()
            if (quitAfter)
                Qt.quit()
        }
        onRejected: composer.focusBody()
        // A popup gives the keyboard back to what had it when it opened,
        // which after discarding is a field no longer on screen.
        onClosed: if (win.mode === 0) list.focusList()
        footer: DialogButtonBox {
            LayoutMirroring.enabled: win.rightToLeft
            background: Item {}
            Button {
                text: qsTr("Keep writing")
                flat: true
                Material.roundedScale: theme.radius
                DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
            }
            Button {
                text: qsTr("Discard")
                flat: true
                Material.roundedScale: theme.radius
                Material.foreground: theme.colors.red
                DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole
            }
        }
        // A dialog sizes itself to its content's implicit size.
        Item {
            LayoutMirroring.enabled: win.rightToLeft
            implicitWidth: 360
            implicitHeight: discardText.implicitHeight
            Label {
                id: discardText
                width: parent.width
                wrapMode: Text.Wrap
                text: qsTr("What you've written so far will be lost.")
                color: win.dim
                font.pixelSize: theme.textSize
            }
        }
    }

    Popup {
        id: help
        objectName: "help"
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        padding: 28
        background: Rectangle {
            color: theme.background
            border.color: win.line
            radius: theme.radius
        }

        GridLayout {
            // A popup is not an Item and doesn't inherit the window's
            // mirroring, so its content opts in.
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true
            columns: 2
            columnSpacing: 40
            rowSpacing: 6

            Repeater {
                model: [
                    [
                        { keys: "j  k  ↑  ↓", action: qsTr("Next or previous message") },
                        { keys: "Space", action: qsTr("Scroll the message") },
                        { keys: "1 … 9", action: qsTr("Go to a folder") },
                        { keys: "/", action: qsTr("Search, with Gmail's own syntax") },
                        { keys: "Esc", action: qsTr("Clear the search, or close the message") },
                        { keys: "o", action: qsTr("Open the original in the browser") },
                        { keys: "Ctrl+R", action: qsTr("Reconnect") },
                        { keys: "?  F1", action: qsTr("Show or hide the shortcuts") },
                        { keys: "q", action: qsTr("Quit") }
                    ],
                    [
                        { keys: "c", action: qsTr("Write a new message") },
                        { keys: "r", action: qsTr("Reply") },
                        { keys: "a", action: qsTr("Reply to all") },
                        { keys: "f", action: qsTr("Forward") },
                        { keys: "e", action: qsTr("Archive") },
                        { keys: "#  Del", action: qsTr("Move to Trash") },
                        { keys: "s", action: qsTr("Star or unstar") },
                        { keys: "u", action: qsTr("Mark read or unread") },
                        { keys: "Ctrl+Z", action: qsTr("Undo archive or trash") },
                        { keys: "Ctrl+Enter", action: qsTr("Send, while writing") }
                    ]
                ]
                delegate: ColumnLayout {
                    required property var modelData
                    Layout.alignment: Qt.AlignTop
                    spacing: 6
                    Repeater {
                        model: parent.modelData
                        delegate: RowLayout {
                            required property var modelData
                            spacing: 20
                            Label {
                                Layout.preferredWidth: 110
                                text: modelData.keys
                                color: theme.accent
                                font.bold: true
                                font.pixelSize: theme.textSize
                            }
                            Label {
                                text: modelData.action
                                font.pixelSize: theme.textSize
                            }
                        }
                    }
                }
            }
        }
    }
}
