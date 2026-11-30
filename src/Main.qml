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
    // The terminal look uses Omarchy's monospace font throughout.
    font.family: backend.fontFamily

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    readonly property bool terminal: backend.look === "terminal"
    readonly property int corner: terminal ? 0 : theme.radius
    // Text that matters less, and the surfaces beside the main one, mixed
    // from the theme so they read on light and dark themes alike.
    readonly property color dim: Qt.tint(theme.foreground, Qt.rgba(theme.background.r, theme.background.g, theme.background.b, 0.45))
    readonly property color surface: theme.colors.lighter_background || Qt.tint(theme.background, Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.04))
    readonly property color line: theme.colors.selection
    readonly property int textSize: theme.textSize + 2

    // 0 reads the open message, 1 writes one here (when Settings keeps
    // writing in the main window).
    property int mode: 0
    readonly property bool ready: backend.state === "ready"
    // Single keys are letters while a field has the keyboard.
    readonly property bool typing: activeFocusItem instanceof TextInput || activeFocusItem instanceof TextEdit
    readonly property bool dialogOpen: help.opened || discard.opened || settings.opened
    readonly property bool reading: ready && mode === 0 && !typing && !dialogOpen
    // What `post mailto:…` asked for, until there's an account to write from.
    property var pendingMailto: typeof mailto !== "undefined" ? mailto : null

    // Messages and drafts in windows of their own, by folder and uid.
    property var popouts: ({})
    Component { id: messageWindow; MessageWindow {} }
    Component { id: composeWindow; ComposeWindow {} }

    function compose(kind, uid, folder) {
        if (!ready)
            return
        openDraft(backend.newDraft(kind, uid || 0, folder || ""))
    }
    function openDraft(draft) {
        // A second message while one is being written here gets a window.
        if (backend.composeInWindow || mode === 1) {
            composeWindow.createObject(null, { draft: draft })
            return
        }
        composer.start(draft)
        mode = 1
    }
    function closeComposer() {
        mode = 0
        if (composer.draft)
            composer.draft.discard()
        composer.draft = null
        list.focusList()
    }
    function popOut(uid) {
        if (!uid)
            return
        const key = backend.currentFolder + "\n" + uid
        const existing = popouts[key]
        if (existing) {
            existing.raise()
            existing.requestActivate()
            return
        }
        popouts[key] = messageWindow.createObject(null, {
            view: backend.view(uid),
            compose: (kind, u, f) => win.compose(kind, u, f),
            release: () => delete win.popouts[key]
        })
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
                win.openDraft(backend.draftWith(fields))
            }
        }
    }
    Connections {
        target: composer
        function onSent() { win.closeComposer() }
    }

    Shortcut { sequence: "?"; enabled: !win.typing; onActivated: help.opened ? help.close() : help.open() }
    Shortcut { sequence: "F1"; onActivated: help.opened ? help.close() : help.open() }
    Shortcut { sequence: "Ctrl+,"; enabled: !win.dialogOpen; onActivated: settings.open() }
    Shortcut { sequence: "Q"; enabled: !win.typing && win.mode === 0 && !win.dialogOpen; onActivated: Qt.quit() }
    Shortcut { sequence: "Ctrl+Q"; onActivated: win.mode === 1 && composer.dirty ? discard.ask(true) : Qt.quit() }

    Shortcut { sequences: ["J", "Down"]; enabled: win.reading; onActivated: list.move(1) }
    Shortcut { sequences: ["K", "Up"]; enabled: win.reading; onActivated: list.move(-1) }
    Shortcut { sequences: ["Return", "Enter", "Ctrl+O"]; enabled: win.reading && backend.openUid > 0; onActivated: win.popOut(backend.openUid) }
    Shortcut { sequence: "Space"; enabled: win.reading; onActivated: reader.page(1) }
    Shortcut { sequence: "Shift+Space"; enabled: win.reading; onActivated: reader.page(-1) }
    Shortcut { sequence: "C"; enabled: win.reading; onActivated: win.compose("new") }
    Shortcut { sequence: "R"; enabled: win.reading && backend.openUid > 0; onActivated: win.compose("reply") }
    Shortcut { sequence: "A"; enabled: win.reading && backend.openUid > 0; onActivated: win.compose("replyAll") }
    Shortcut { sequence: "F"; enabled: win.reading && backend.openUid > 0; onActivated: win.compose("forward") }
    Shortcut { sequence: "E"; enabled: win.reading && backend.openUid > 0; onActivated: reader.archive() }
    Shortcut { sequences: ["#", "Delete"]; enabled: win.reading && backend.openUid > 0; onActivated: reader.trash() }
    Shortcut { sequence: "S"; enabled: win.reading && backend.openUid > 0; onActivated: reader.star() }
    Shortcut { sequence: "U"; enabled: win.reading && backend.openUid > 0; onActivated: reader.toggleRead() }
    Shortcut { sequence: "O"; enabled: win.reading && backend.reader.hasHtml === true; onActivated: reader.openInBrowser() }
    Shortcut { sequence: "/"; enabled: win.reading; onActivated: list.focusSearch() }
    Shortcut { sequence: "Ctrl+F"; enabled: win.ready && win.mode === 0 && !win.dialogOpen; onActivated: list.focusSearch() }
    Shortcut { sequences: [StandardKey.Undo]; enabled: win.ready && win.mode === 0 && !win.typing && backend.canUndo; onActivated: backend.undo() }
    Shortcut { sequence: "Ctrl+R"; enabled: backend.account !== "" && backend.state !== "setup"; onActivated: backend.reconnect() }
    Shortcut {
        sequence: "Escape"
        enabled: win.ready && win.mode === 0 && !win.dialogOpen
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
                        onSettingsRequested: settings.open()
                    }
                    Rectangle { Layout.fillHeight: true; Layout.preferredWidth: 1; color: win.line }

                    MessageListPane {
                        id: list
                        objectName: "messageList"
                        // One line per message in the terminal look wants more room.
                        Layout.preferredWidth: Math.max(340, Math.round(win.width * (win.terminal ? 0.42 : 0.3)))
                        Layout.fillHeight: true
                        textSize: win.textSize
                        dim: win.dim
                        line: win.line
                        onPopOutRequested: uid => win.popOut(uid)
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
                            message: backend.reader
                            uid: backend.openUid
                            onComposeRequested: kind => win.compose(kind)
                            onPopOutRequested: win.popOut(backend.openUid)
                        }
                        ComposePane {
                            id: composer
                            objectName: "composer"
                            textSize: win.textSize
                            dim: win.dim
                            surface: win.surface
                            line: win.line
                            active: win.mode === 1 && !win.dialogOpen
                            onCancelRequested: dirty ? discard.ask(false) : win.closeComposer()
                        }
                    }
                }

                // The status line: what went wrong, what just happened, or
                // the keys for what's on screen. The terminal look draws it
                // as an editor's, with the mode in a block at the start.
                Rectangle {
                    id: status
                    objectName: "status"
                    property string notice: ""
                    Layout.fillWidth: true
                    Layout.preferredHeight: statusRow.implicitHeight + (win.terminal ? 6 : 12)
                    color: win.surface

                    Rectangle { anchors.top: parent.top; width: parent.width; height: 1; color: win.line; visible: !win.terminal }

                    RowLayout {
                        id: statusRow
                        anchors.fill: parent
                        anchors.leftMargin: win.terminal ? 0 : 14
                        anchors.rightMargin: 14
                        spacing: 16

                        Rectangle {
                            objectName: "modeBadge"
                            visible: win.terminal
                            Layout.fillHeight: true
                            Layout.preferredWidth: modeLabel.implicitWidth + 24
                            color: win.mode === 1 ? (theme.colors.magenta || theme.accent) : list.searching ? (theme.colors.blue || theme.accent) : theme.accent
                            Label {
                                id: modeLabel
                                anchors.centerIn: parent
                                text: win.mode === 1 ? qsTr("COMPOSE") : list.searching ? qsTr("SEARCH") : qsTr("NORMAL")
                                color: theme.accentForeground
                                font.pixelSize: theme.textSize
                                font.bold: true
                            }
                        }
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
                                : qsTr("c compose · r reply · a all · f forward · e archive · # trash · s star · ↵ window · / search · ? keys")
                        }
                        Label {
                            visible: status.notice !== "" && backend.canUndo
                            text: qsTr("Ctrl+Z undo")
                            color: theme.accent
                            font.pixelSize: theme.textSize
                        }
                        Label {
                            visible: win.terminal
                            text: backend.account
                            color: win.dim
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
        Material.roundedScale: win.corner
        background: Rectangle {
            color: theme.background
            border.color: win.line
            radius: win.corner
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
                Material.roundedScale: win.corner
                DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
            }
            Button {
                text: qsTr("Discard")
                flat: true
                Material.roundedScale: win.corner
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

    Dialog {
        id: settings
        objectName: "settings"
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        title: qsTr("Settings")
        Material.roundedScale: win.corner
        background: Rectangle {
            color: theme.background
            border.color: win.line
            radius: win.corner
        }
        standardButtons: Dialog.Close
        onClosed: if (win.mode === 0) list.focusList()

        ColumnLayout {
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true
            spacing: 4

            Label {
                text: qsTr("Look")
                font.bold: true
            }
            Item {
                implicitWidth: 380
                implicitHeight: lookText.implicitHeight
                Label {
                    id: lookText
                    width: parent.width
                    text: qsTr("Standard has a sans-serif font and rounded corners. Terminal looks like Omarchy's terminal: its monospace font, square corners and one line per message.")
                    wrapMode: Text.Wrap
                    color: win.dim
                    font.pixelSize: theme.textSize
                }
            }
            RowLayout {
                spacing: 0
                Repeater {
                    model: [
                        { value: "standard", label: qsTr("Standard") },
                        { value: "terminal", label: qsTr("Terminal") }
                    ]
                    delegate: RadioButton {
                        required property var modelData
                        objectName: "look-" + modelData.value
                        text: modelData.label
                        checked: backend.look === modelData.value
                        onClicked: backend.look = modelData.value
                    }
                }
            }

            Label {
                Layout.topMargin: 16
                text: qsTr("Writing")
                font.bold: true
            }
            Repeater {
                model: [
                    { value: true, label: qsTr("Write messages in a window of their own") },
                    { value: false, label: qsTr("Write messages in the main window") }
                ]
                delegate: RadioButton {
                    required property var modelData
                    objectName: "composeInWindow-" + modelData.value
                    text: modelData.label
                    checked: backend.composeInWindow === modelData.value
                    onClicked: backend.composeInWindow = modelData.value
                }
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
            radius: win.corner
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
                        { keys: "Enter  Ctrl+O", action: qsTr("Open the message in its own window (or double-click it)") },
                        { keys: "Space", action: qsTr("Scroll the message") },
                        { keys: "1 … 9", action: qsTr("Go to a folder") },
                        { keys: "/", action: qsTr("Search, with Gmail's own syntax") },
                        { keys: "Esc", action: qsTr("Clear the search, or close the message") },
                        { keys: "o", action: qsTr("Open the original in the browser") },
                        { keys: "Ctrl+R", action: qsTr("Reconnect") },
                        { keys: "Ctrl+,", action: qsTr("Settings") },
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
                        { keys: "Ctrl+Enter", action: qsTr("Send, while writing") },
                        { keys: "Ctrl+W", action: qsTr("Close a message or draft window") }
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
                                Layout.preferredWidth: 130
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
