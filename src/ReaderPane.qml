import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// A message: who it's from, its attachments, and its text. The main window
// shows the open one; a message popped out into its own window shows the
// same pane.
Item {
    id: root
    property int textSize: 14
    property color dim
    property color surface
    property color line
    // What backend.reader or a MessageView's data holds.
    property var message: ({})
    property var uid: 0
    // Empty for the main window's folder.
    property string folder: ""
    // The main window offers to pop the message out; its own window doesn't.
    property bool canPopOut: true
    readonly property bool terminal: backend.look === "terminal"
    readonly property int corner: terminal ? 0 : theme.radius
    readonly property string role: message.role || ""
    readonly property bool canArchive: role === "inbox" || role === ""
    readonly property bool canTrash: role !== "trash"
    signal composeRequested(string kind)
    signal popOutRequested()

    // Space pages through a long message, a screen at a time.
    function page(direction) {
        const step = Math.max(40, flick.height - 60) * direction
        flick.contentY = Math.max(0, Math.min(flick.contentHeight - flick.height, flick.contentY + step))
    }
    function archive() { if (canArchive) backend.archive(uid, folder) }
    function trash() { if (canTrash) backend.trash(uid, folder) }
    function star() { backend.toggleStar(uid, folder) }
    function toggleRead() { backend.toggleRead(uid, folder) }
    function openInBrowser() { backend.openInBrowser(uid, folder) }

    function initials(name) {
        const words = (name || "?").replace(/[^\p{L}\p{N} ]/gu, "").trim().split(/\s+/)
        return String((words[0] || "?").charAt(0) + (words.length > 1 ? words[words.length - 1].charAt(0) : "")).toUpperCase()
    }
    // Takes the language, so a binding that calls it follows a switch.
    function longDate(date, language) {
        return date && !isNaN(date.getTime()) ? date.toLocaleString(Qt.locale(language), Locale.ShortFormat) : ""
    }
    function escaped(text) {
        return String(text).replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;")
    }

    // A button in the standard look.
    component Action: ToolButton {
        id: action
        property string glyph
        property string label
        property string keys
        focusPolicy: Qt.NoFocus
        Material.roundedScale: root.corner
        implicitHeight: root.textSize * 2.6
        contentItem: RowLayout {
            spacing: 8
            Label {
                text: action.glyph
                font.pixelSize: root.textSize
                color: action.checked ? theme.colors.yellow : theme.foreground
            }
            Label {
                visible: action.label !== ""
                text: action.label
                font.pixelSize: theme.textSize
                color: theme.foreground
            }
        }
        ToolTip.visible: hovered
        ToolTip.delay: 500
        ToolTip.text: keys
    }

    // A command in the terminal look: [r] reply.
    component Command: Label {
        id: command
        property string key
        property string label
        signal activated()
        textFormat: Text.StyledText
        font.pixelSize: theme.textSize
        text: "<font color='" + theme.accent + "'>[" + root.escaped(key) + "]</font> " + root.escaped(label)
        color: commandHover.hovered ? theme.accent : theme.foreground
        HoverHandler { id: commandHover; cursorShape: Qt.PointingHandCursor }
        TapHandler { onTapped: command.activated() }
    }

    // Nothing open: say what to do.
    ColumnLayout {
        anchors.centerIn: parent
        visible: !root.message.open
        spacing: 12
        Label {
            Layout.alignment: Qt.AlignHCenter
            text: root.terminal ? "~/mail $ _" : ""
            font.pixelSize: root.terminal ? root.textSize * 1.6 : root.textSize * 4
            color: theme.colors.selection
        }
        Label {
            objectName: "readerEmpty"
            Layout.alignment: Qt.AlignHCenter
            text: backend.messages.count > 0 ? qsTr("Pick a message with j and k") : qsTr("Press c to write a message")
            color: root.dim
            font.pixelSize: root.textSize
        }
    }

    ColumnLayout {
        anchors.fill: parent
        visible: root.message.open === true
        spacing: 0

        // What can be done with it, each with its key.
        RowLayout {
            visible: !root.terminal
            Layout.fillWidth: true
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.topMargin: 8
            Layout.bottomMargin: 8
            spacing: 2

            Action { glyph: ""; label: qsTr("Reply"); keys: "r"; onClicked: root.composeRequested("reply") }
            Action { glyph: ""; label: qsTr("All"); keys: "a"; onClicked: root.composeRequested("replyAll") }
            Action { glyph: ""; label: qsTr("Forward"); keys: "f"; onClicked: root.composeRequested("forward") }
            Item { Layout.fillWidth: true }
            Action { glyph: ""; label: qsTr("Archive"); keys: "e"; visible: root.canArchive; onClicked: root.archive() }
            Action { glyph: ""; label: qsTr("Trash"); keys: "#"; visible: root.canTrash; onClicked: root.trash() }
            Action {
                objectName: "starAction"
                glyph: root.message.starred ? "" : ""
                label: ""
                keys: "s"
                checked: root.message.starred === true
                checkable: false
                onClicked: root.star()
            }
            Action {
                objectName: "popOutAction"
                visible: root.canPopOut
                glyph: ""
                label: ""
                keys: qsTr("Open in its own window (Enter)")
                onClicked: root.popOutRequested()
            }
        }
        Flow {
            visible: root.terminal
            Layout.fillWidth: true
            Layout.leftMargin: 20
            Layout.rightMargin: 20
            Layout.topMargin: 10
            Layout.bottomMargin: 10
            spacing: root.textSize
            Command { key: "r"; label: qsTr("reply"); onActivated: root.composeRequested("reply") }
            Command { key: "a"; label: qsTr("all"); onActivated: root.composeRequested("replyAll") }
            Command { key: "f"; label: qsTr("forward"); onActivated: root.composeRequested("forward") }
            Command { key: "e"; label: qsTr("archive"); visible: root.canArchive; onActivated: root.archive() }
            Command { key: "#"; label: qsTr("trash"); visible: root.canTrash; onActivated: root.trash() }
            Command { key: "s"; label: root.message.starred ? qsTr("unstar") : qsTr("star"); onActivated: root.star() }
        }
        Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: root.line }

        Flickable {
            id: flick
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            contentWidth: width
            contentHeight: sheet.implicitHeight + 64
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

            // A new message starts at its top.
            Connections {
                target: root
                function onUidChanged() { flick.contentY = 0 }
            }

            ColumnLayout {
                id: sheet
                x: root.terminal ? 20 : 32
                y: root.terminal ? 16 : 28
                width: Math.min(flick.width - (root.terminal ? 40 : 64), root.textSize * 60)
                spacing: root.terminal ? 12 : 18

                // Terminal: the headers as the message carries them.
                //   From:    Theo Lindqvist <theo@example.com>
                ColumnLayout {
                    visible: root.terminal
                    Layout.fillWidth: true
                    spacing: 2

                    Repeater {
                        model: [
                            { name: "From:", value: (root.message.fromName || "") + (root.message.fromEmail && root.message.fromEmail !== root.message.fromName ? " <" + root.message.fromEmail + ">" : ""), strong: false },
                            { name: "To:", value: root.message.to || "", strong: false },
                            { name: "Cc:", value: root.message.cc || "", strong: false },
                            { name: "Date:", value: root.longDate(root.message.date, translator.language), strong: false },
                            { name: "Subject:", value: root.message.subject || qsTr("(no subject)"), strong: true }
                        ]
                        delegate: RowLayout {
                            id: header
                            required property var modelData
                            required property int index
                            Layout.fillWidth: true
                            visible: modelData.value !== ""
                            spacing: root.textSize
                            Label {
                                Layout.preferredWidth: root.textSize * 5.2
                                Layout.alignment: Qt.AlignTop
                                text: header.modelData.name
                                color: theme.colors.blue || theme.accent
                                font.pixelSize: root.textSize
                                font.bold: true
                            }
                            Label {
                                objectName: header.index === 4 && root.terminal ? "readerSubject" : ""
                                Layout.fillWidth: true
                                text: header.modelData.value
                                wrapMode: Text.Wrap
                                font.pixelSize: root.textSize
                                font.bold: header.modelData.strong
                                color: header.modelData.strong ? theme.foreground
                                     : Qt.tint(theme.foreground, Qt.rgba(theme.background.r, theme.background.g, theme.background.b, 0.15))
                            }
                        }
                    }
                }

                Label {
                    objectName: root.terminal ? "" : "readerSubject"
                    visible: !root.terminal
                    Layout.fillWidth: true
                    text: root.message.subject || qsTr("(no subject)")
                    wrapMode: Text.Wrap
                    font.pixelSize: root.textSize + 8
                    font.bold: true
                }

                RowLayout {
                    visible: !root.terminal
                    Layout.fillWidth: true
                    spacing: 14

                    // The sender's initials, as the round badge mail apps use.
                    Rectangle {
                        Layout.preferredWidth: root.textSize * 2.8
                        Layout.preferredHeight: root.textSize * 2.8
                        Layout.alignment: Qt.AlignTop
                        radius: width / 2
                        color: theme.colors.selection
                        Label {
                            anchors.centerIn: parent
                            text: root.initials(root.message.fromName)
                            color: theme.accent
                            font.bold: true
                            font.pixelSize: root.textSize
                        }
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 3
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 10
                            Label {
                                text: root.message.fromName || ""
                                font.pixelSize: root.textSize
                                font.bold: true
                                elide: Text.ElideRight
                                // The name gives way only once the address has.
                                Layout.maximumWidth: implicitWidth
                                Layout.minimumWidth: Math.min(implicitWidth, root.textSize * 10)
                                Layout.fillWidth: true
                            }
                            Label {
                                Layout.fillWidth: true
                                text: root.message.fromEmail && root.message.fromEmail !== root.message.fromName ? "<" + root.message.fromEmail + ">" : ""
                                color: root.dim
                                font.pixelSize: theme.textSize
                                elide: Text.ElideRight
                            }
                            Label {
                                text: root.longDate(root.message.date, translator.language)
                                color: root.dim
                                font.pixelSize: theme.textSize
                            }
                        }
                        Label {
                            Layout.fillWidth: true
                            visible: (root.message.to || "") !== ""
                            text: qsTr("to %1").arg(root.message.to || "")
                            color: root.dim
                            font.pixelSize: theme.textSize
                            wrapMode: Text.Wrap
                            maximumLineCount: 3
                            elide: Text.ElideRight
                        }
                        Label {
                            Layout.fillWidth: true
                            visible: (root.message.cc || "") !== ""
                            text: qsTr("cc %1").arg(root.message.cc || "")
                            color: root.dim
                            font.pixelSize: theme.textSize
                            wrapMode: Text.Wrap
                            maximumLineCount: 3
                            elide: Text.ElideRight
                        }
                    }
                }

                // Attachments: click to open, the arrow to save a copy.
                Flow {
                    Layout.fillWidth: true
                    visible: (root.message.attachments || []).length > 0
                    spacing: root.terminal ? root.textSize : 8
                    Repeater {
                        model: root.message.attachments || []
                        delegate: Rectangle {
                            id: chip
                            required property var modelData
                            required property int index
                            width: chipRow.implicitWidth + (root.terminal ? 0 : 24)
                            height: chipRow.implicitHeight + (root.terminal ? 2 : 14)
                            radius: Math.min(4, root.corner)
                            color: root.terminal ? "transparent" : chipHover.hovered ? theme.colors.selection : root.surface
                            border.color: root.terminal ? "transparent" : root.line

                            RowLayout {
                                id: chipRow
                                anchors.centerIn: parent
                                spacing: root.terminal ? 6 : 10
                                Label {
                                    text: root.terminal ? "[" + (chip.index + 1) + "]" : ""
                                    color: theme.accent
                                    font.pixelSize: theme.textSize
                                }
                                Label {
                                    text: chip.modelData.name
                                    font.pixelSize: theme.textSize
                                    font.underline: root.terminal && chipHover.hovered
                                    elide: Text.ElideMiddle
                                    Layout.maximumWidth: root.textSize * 18
                                }
                                Label {
                                    text: root.terminal ? "(" + Qt.locale().formattedDataSize(chip.modelData.size, 0) + ")"
                                                        : Qt.locale().formattedDataSize(chip.modelData.size, 0)
                                    color: root.dim
                                    font.pixelSize: theme.textSize
                                }
                                Label {
                                    text: ""
                                    color: saveHover.hovered ? theme.accent : root.dim
                                    font.pixelSize: theme.textSize
                                    HoverHandler { id: saveHover; cursorShape: Qt.PointingHandCursor }
                                    TapHandler { onTapped: backend.saveAttachment(chip.index, root.uid, root.folder) }
                                    ToolTip.visible: saveHover.hovered
                                    ToolTip.text: qsTr("Save a copy")
                                }
                            }
                            HoverHandler { id: chipHover; cursorShape: Qt.PointingHandCursor }
                            TapHandler { onTapped: backend.openAttachment(chip.index, root.uid, root.folder) }
                        }
                    }
                }

                Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: root.line }

                BusyIndicator {
                    Layout.alignment: Qt.AlignHCenter
                    visible: root.message.loading === true
                    running: visible
                }

                TextEdit {
                    id: body
                    objectName: "readerBody"
                    Layout.fillWidth: true
                    visible: root.message.loading !== true
                    readOnly: true
                    selectByMouse: true
                    activeFocusOnPress: false
                    textFormat: TextEdit.RichText
                    wrapMode: TextEdit.Wrap
                    text: root.message.body || ""
                    color: theme.foreground
                    selectionColor: theme.colors.selection
                    selectedTextColor: theme.foreground
                    font.pixelSize: root.textSize
                    // Not a control, so it doesn't take the window's font by itself.
                    font.family: backend.fontFamily
                    onLinkActivated: link => Qt.openUrlExternally(link)

                    HoverHandler {
                        cursorShape: body.hoveredLink !== "" ? Qt.PointingHandCursor : Qt.IBeamCursor
                    }
                }

                Label {
                    visible: root.message.hasHtml === true && root.message.loading !== true
                    text: root.terminal ? "# " + qsTr("Shown as plain text. Press o to see the original in the browser.")
                                        : qsTr("Shown as plain text. Press o to see the original in the browser.")
                    color: root.dim
                    font.pixelSize: theme.textSize
                    font.italic: !root.terminal
                    wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }
            }
        }
    }
}
