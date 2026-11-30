import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// Writing a message: a new one, a reply, or a forward. It lives in a window
// of its own, or in the main window when Settings says so.
Item {
    id: root
    property int textSize: 14
    property color dim
    property color surface
    property color line
    // Its keys work only while it's on screen and nothing covers it.
    property bool active: false
    // The Draft being written, from backend.newDraft().
    property var draft: null
    property var initial: ({})
    // A forward starts with the original's files; only a change is unsaved work.
    property int initialFiles: 0
    property bool showBcc: false
    readonly property bool terminal: backend.look === "terminal"
    readonly property int corner: terminal ? 0 : theme.radius
    readonly property string kind: draft ? draft.kind : "new"
    readonly property bool sending: draft !== null && draft.sending
    readonly property bool dirty: toField.text !== (initial.to || "") || ccField.text !== (initial.cc || "")
                                  || bccField.text !== (initial.bcc || "") || subjectField.text !== (initial.subject || "")
                                  || bodyArea.text !== (initial.body || "")
                                  || (draft !== null && draft.attachments.length !== initialFiles)
    readonly property string title: kind === "forward" ? qsTr("Forward")
                                  : kind === "replyAll" ? qsTr("Reply to all")
                                  : kind === "reply" ? qsTr("Reply") : qsTr("New message")
    signal cancelRequested()
    signal sent()

    function start(newDraft) {
        draft = newDraft
        const fields = newDraft.fields
        initial = fields
        initialFiles = newDraft.attachments.length
        toField.text = fields.to || ""
        ccField.text = fields.cc || ""
        bccField.text = fields.bcc || ""
        showBcc = bccField.text !== ""
        subjectField.text = fields.subject || ""
        bodyArea.text = fields.body || ""
        // A reply starts in the text, above the quote; anything else at the
        // first empty field.
        if (toField.text === "")
            toField.forceActiveFocus()
        else if (subjectField.text === "")
            subjectField.forceActiveFocus()
        else
            focusBody()
    }
    function focusBody() {
        bodyArea.forceActiveFocus()
        bodyArea.cursorPosition = 0
    }
    function send() {
        if (!draft || draft.sending)
            return
        draft.send({
            to: toField.text, cc: ccField.text, bcc: bccField.text,
            subject: subjectField.text, body: bodyArea.text,
            inReplyTo: initial.inReplyTo || "", references: initial.references || ""
        })
    }
    function attach() { if (draft) draft.attachFiles() }

    Connections {
        target: root.draft
        function onSent() { root.sent() }
    }

    Shortcut { sequences: ["Ctrl+Return", "Ctrl+Enter"]; enabled: root.active && !root.sending; onActivated: root.send() }
    Shortcut { sequence: "Ctrl+Shift+A"; enabled: root.active; onActivated: root.attach() }
    Shortcut { sequence: "Escape"; enabled: root.active; onActivated: root.cancelRequested() }

    // One line of the header: its name, then a field without a box.
    component HeaderField: RowLayout {
        id: header
        property alias field: input
        property string label
        Layout.fillWidth: true
        spacing: 12
        Label {
            Layout.preferredWidth: root.textSize * (root.terminal ? 5.2 : 6)
            text: root.terminal ? header.label + ":" : header.label
            color: root.terminal ? (theme.colors.blue || theme.accent) : root.dim
            font.pixelSize: root.textSize
            font.bold: root.terminal
        }
        TextField {
            id: input
            Layout.fillWidth: true
            font.pixelSize: root.textSize
            background: Item {}
            topPadding: root.terminal ? 6 : 10
            bottomPadding: root.terminal ? 6 : 10
            leftPadding: 0
            selectByMouse: true
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        ColumnLayout {
            Layout.fillWidth: true
            Layout.leftMargin: root.terminal ? 20 : 32
            Layout.rightMargin: root.terminal ? 20 : 32
            Layout.topMargin: 16
            spacing: 0

            RowLayout {
                Layout.fillWidth: true
                Layout.bottomMargin: 8
                Label {
                    objectName: "composeTitle"
                    Layout.fillWidth: true
                    text: root.terminal ? "~/mail/drafts/" + root.title.toLocaleLowerCase().replace(/ /g, "-") : root.title
                    color: root.terminal ? (theme.colors.blue || theme.foreground) : theme.foreground
                    font.pixelSize: root.terminal ? root.textSize : root.textSize + 4
                    font.bold: true
                }
                Label {
                    visible: !root.showBcc
                    text: root.terminal ? "[+bcc]" : qsTr("Bcc")
                    color: bccHover.hovered ? theme.accent : root.dim
                    font.pixelSize: theme.textSize
                    HoverHandler { id: bccHover; cursorShape: Qt.PointingHandCursor }
                    TapHandler { onTapped: { root.showBcc = true; bccField.forceActiveFocus() } }
                }
            }

            HeaderField { id: toRow; label: qsTr("To") }
            Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: root.line; visible: !root.terminal }
            HeaderField { id: ccRow; label: qsTr("Cc") }
            Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: root.line; visible: !root.terminal }
            HeaderField { id: bccRow; label: qsTr("Bcc"); visible: root.showBcc }
            Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: root.line; visible: root.showBcc && !root.terminal }
            HeaderField { id: subjectRow; label: qsTr("Subject") }
            Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: root.line; Layout.topMargin: root.terminal ? 6 : 0 }
        }

        ScrollView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.leftMargin: root.terminal ? 20 : 32
            Layout.rightMargin: 16
            Layout.topMargin: 8

            TextArea {
                id: bodyArea
                objectName: "composeBody"
                // Material floats a placeholder up as a label once there's
                // text, which over a quoted reply reads as a stray heading.
                placeholderText: text === "" ? qsTr("Write your message") : ""
                wrapMode: TextEdit.Wrap
                font.pixelSize: root.textSize
                background: Item {}
                leftPadding: 0
                rightPadding: 16
                selectByMouse: true
                // Tab moves on, as in the fields above, rather than indenting.
                KeyNavigation.priority: KeyNavigation.BeforeItem
                KeyNavigation.tab: toRow.field
                // Terminal: a block cursor, as a terminal draws it.
                cursorDelegate: Rectangle {
                    width: root.terminal ? bodyArea.font.pixelSize * 0.6 : 2
                    color: root.terminal ? theme.foreground : theme.accent
                    opacity: blink.on && bodyArea.activeFocus ? (root.terminal ? 0.8 : 1) : 0
                    Timer {
                        id: blink
                        property bool on: true
                        interval: 530
                        repeat: true
                        running: bodyArea.activeFocus
                        onTriggered: on = !on
                        onRunningChanged: on = true
                    }
                }
            }
        }

        // Files going with it, and the buttons.
        Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: root.line }
        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: root.terminal ? 20 : 24
            Layout.rightMargin: 24
            Layout.topMargin: 10
            Layout.bottomMargin: 10
            spacing: 10

            Flow {
                Layout.fillWidth: true
                spacing: 8
                Repeater {
                    model: root.draft ? root.draft.attachments : []
                    delegate: Rectangle {
                        id: chip
                        required property var modelData
                        required property int index
                        width: chipRow.implicitWidth + (root.terminal ? 0 : 20)
                        height: chipRow.implicitHeight + (root.terminal ? 2 : 12)
                        radius: Math.min(4, root.corner)
                        color: root.terminal ? "transparent" : root.surface
                        border.color: root.terminal ? "transparent" : root.line
                        RowLayout {
                            id: chipRow
                            anchors.centerIn: parent
                            spacing: 8
                            Label {
                                text: root.terminal ? "+" : ""
                                color: theme.accent
                                font.pixelSize: theme.textSize
                            }
                            Label {
                                text: chip.modelData.name
                                font.pixelSize: theme.textSize
                                elide: Text.ElideMiddle
                                Layout.maximumWidth: root.textSize * 16
                            }
                            Label {
                                text: Qt.locale().formattedDataSize(chip.modelData.size, 0)
                                color: root.dim
                                font.pixelSize: theme.textSize
                            }
                            Label {
                                text: root.terminal ? "[x]" : ""
                                color: removeHover.hovered ? theme.colors.red : root.dim
                                font.pixelSize: theme.textSize
                                HoverHandler { id: removeHover; cursorShape: Qt.PointingHandCursor }
                                TapHandler { onTapped: root.draft.removeAttachment(chip.index) }
                            }
                        }
                    }
                }
            }

            // Terminal: the commands, as keys in brackets.
            Label {
                visible: root.terminal
                textFormat: Text.StyledText
                font.pixelSize: theme.textSize
                text: "<font color='" + theme.accent + "'>[^⇧a]</font> " + qsTr("attach")
                color: attachHover.hovered ? theme.accent : theme.foreground
                HoverHandler { id: attachHover; cursorShape: Qt.PointingHandCursor }
                TapHandler { onTapped: root.attach() }
            }
            Label {
                objectName: "terminalSend"
                visible: root.terminal
                textFormat: Text.StyledText
                font.pixelSize: theme.textSize
                font.bold: true
                text: root.sending ? qsTr("sending…")
                                   : "<font color='" + theme.accent + "'>[^↵]</font> " + qsTr("send")
                color: sendHover.hovered ? theme.accent : theme.foreground
                HoverHandler { id: sendHover; cursorShape: Qt.PointingHandCursor }
                TapHandler { onTapped: root.send() }
            }

            Button {
                objectName: "attachButton"
                visible: !root.terminal
                flat: true
                focusPolicy: Qt.NoFocus
                text: "  " + qsTr("Attach")
                font.pixelSize: root.textSize
                Material.roundedScale: root.corner
                onClicked: root.attach()
            }
            Button {
                id: sendButton
                objectName: "sendButton"
                visible: !root.terminal
                highlighted: true
                focusPolicy: Qt.NoFocus
                enabled: !root.sending
                text: root.sending ? qsTr("Sending…") : qsTr("Send")
                font.pixelSize: root.textSize
                Material.roundedScale: root.corner
                onClicked: root.send()
                // A highlighted button colors its caption by Material's own
                // rule, not Material.foreground, so it can't read on every accent.
                contentItem: Label {
                    text: "  " + sendButton.text
                    font: sendButton.font
                    color: theme.accentForeground
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
            }
        }
    }

    // The header fields, by the names the functions above use.
    property alias toField: toRow.field
    property alias ccField: ccRow.field
    property alias bccField: bccRow.field
    property alias subjectField: subjectRow.field
}
