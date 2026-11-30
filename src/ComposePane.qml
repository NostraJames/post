import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// Writing a message: a new one, a reply, or a forward.
Item {
    id: root
    property int textSize: 14
    property color dim
    property color surface
    property color line
    // Its keys work only while it's on screen and nothing covers it.
    property bool active: false
    property var initial: ({})
    property string inReplyTo: ""
    property string references: ""
    property bool showBcc: false
    // new, reply, replyAll or forward
    property string kind: "new"
    readonly property bool dirty: toField.text !== (initial.to || "") || ccField.text !== (initial.cc || "")
                                  || bccField.text !== "" || subjectField.text !== (initial.subject || "")
                                  || bodyArea.text !== (initial.body || "")
    signal cancelRequested()

    function start(what, fields) {
        kind = what
        initial = fields
        toField.text = fields.to || ""
        ccField.text = fields.cc || ""
        bccField.text = ""
        showBcc = false
        subjectField.text = fields.subject || ""
        bodyArea.text = fields.body || ""
        inReplyTo = fields.inReplyTo || ""
        references = fields.references || ""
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
        backend.send({
            to: toField.text, cc: ccField.text, bcc: bccField.text,
            subject: subjectField.text, body: bodyArea.text,
            inReplyTo: root.inReplyTo, references: root.references
        })
    }

    Shortcut { sequences: ["Ctrl+Return", "Ctrl+Enter"]; enabled: root.active && !backend.sending; onActivated: root.send() }
    Shortcut { sequence: "Ctrl+Shift+A"; enabled: root.active; onActivated: backend.attachFiles() }
    Shortcut { sequence: "Escape"; enabled: root.active; onActivated: root.cancelRequested() }

    // One line of the header: its name, then a field without a box.
    component HeaderField: RowLayout {
        id: header
        property alias field: input
        property string label
        Layout.fillWidth: true
        spacing: 12
        Label {
            Layout.preferredWidth: root.textSize * 6
            text: header.label
            color: root.dim
            font.pixelSize: root.textSize
        }
        TextField {
            id: input
            Layout.fillWidth: true
            font.pixelSize: root.textSize
            background: Item {}
            topPadding: 10
            bottomPadding: 10
            leftPadding: 0
            selectByMouse: true
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        ColumnLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 32
            Layout.rightMargin: 32
            Layout.topMargin: 16
            spacing: 0

            RowLayout {
                Layout.fillWidth: true
                Layout.bottomMargin: 8
                Label {
                    Layout.fillWidth: true
                    text: root.kind === "forward" ? qsTr("Forward")
                        : root.kind === "replyAll" ? qsTr("Reply to all")
                        : root.kind === "reply" ? qsTr("Reply") : qsTr("New message")
                    font.pixelSize: root.textSize + 4
                    font.bold: true
                }
                Label {
                    visible: !root.showBcc
                    text: qsTr("Bcc")
                    color: bccHover.hovered ? theme.accent : root.dim
                    font.pixelSize: theme.textSize
                    HoverHandler { id: bccHover; cursorShape: Qt.PointingHandCursor }
                    TapHandler { onTapped: { root.showBcc = true; bccField.forceActiveFocus() } }
                }
            }

            HeaderField { id: toRow; label: qsTr("To") }
            Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: root.line }
            HeaderField { id: ccRow; label: qsTr("Cc") }
            Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: root.line }
            HeaderField { id: bccRow; label: qsTr("Bcc"); visible: root.showBcc }
            Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: root.line; visible: root.showBcc }
            HeaderField { id: subjectRow; label: qsTr("Subject") }
            Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: root.line }
        }

        ScrollView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.leftMargin: 32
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
            }
        }

        // Files going with it, and the buttons.
        Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: root.line }
        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 24
            Layout.rightMargin: 24
            Layout.topMargin: 10
            Layout.bottomMargin: 10
            spacing: 10

            Flow {
                Layout.fillWidth: true
                spacing: 8
                Repeater {
                    model: backend.draftAttachments
                    delegate: Rectangle {
                        id: chip
                        required property var modelData
                        required property int index
                        width: chipRow.implicitWidth + 20
                        height: chipRow.implicitHeight + 12
                        radius: Math.min(4, theme.radius)
                        color: root.surface
                        border.color: root.line
                        RowLayout {
                            id: chipRow
                            anchors.centerIn: parent
                            spacing: 8
                            Label { text: ""; color: theme.accent; font.pixelSize: theme.textSize }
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
                                text: ""
                                color: removeHover.hovered ? theme.colors.red : root.dim
                                font.pixelSize: theme.textSize
                                HoverHandler { id: removeHover; cursorShape: Qt.PointingHandCursor }
                                TapHandler { onTapped: backend.removeDraftAttachment(chip.index) }
                            }
                        }
                    }
                }
            }

            Button {
                objectName: "attachButton"
                flat: true
                focusPolicy: Qt.NoFocus
                text: "  " + qsTr("Attach")
                font.pixelSize: root.textSize
                Material.roundedScale: theme.radius
                onClicked: backend.attachFiles()
            }
            Button {
                id: sendButton
                objectName: "sendButton"
                highlighted: true
                focusPolicy: Qt.NoFocus
                enabled: !backend.sending
                text: backend.sending ? qsTr("Sending…") : qsTr("Send")
                font.pixelSize: root.textSize
                Material.roundedScale: theme.radius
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
