import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// The open message: who it's from, its attachments, and its text.
Item {
    id: root
    property int textSize: 14
    property color dim
    property color surface
    property color line
    property bool canArchive: true
    property bool canTrash: true
    readonly property var message: backend.reader
    signal composeRequested(string kind)

    // Space pages through a long message, a screen at a time.
    function page(direction) {
        const step = Math.max(40, flick.height - 60) * direction
        flick.contentY = Math.max(0, Math.min(flick.contentHeight - flick.height, flick.contentY + step))
    }

    function initials(name) {
        const words = (name || "?").replace(/[^\p{L}\p{N} ]/gu, "").trim().split(/\s+/)
        return String((words[0] || "?").charAt(0) + (words.length > 1 ? words[words.length - 1].charAt(0) : "")).toUpperCase()
    }
    // Takes the language, so a binding that calls it follows a switch.
    function longDate(date, language) {
        return date && !isNaN(date.getTime()) ? date.toLocaleString(Qt.locale(language), Locale.ShortFormat) : ""
    }

    component Action: ToolButton {
        id: action
        property string glyph
        property string label
        property string keys
        focusPolicy: Qt.NoFocus
        Material.roundedScale: theme.radius
        implicitHeight: root.textSize * 2.6
        contentItem: RowLayout {
            spacing: 8
            Label {
                text: action.glyph
                font.pixelSize: root.textSize
                color: action.checked ? theme.colors.yellow : theme.foreground
            }
            Label {
                text: action.label
                font.pixelSize: theme.textSize
                color: theme.foreground
            }
        }
        ToolTip.visible: hovered
        ToolTip.delay: 500
        ToolTip.text: keys
    }

    // Nothing open: say what to do.
    ColumnLayout {
        anchors.centerIn: parent
        visible: !root.message.open
        spacing: 12
        Label {
            Layout.alignment: Qt.AlignHCenter
            text: ""
            font.pixelSize: root.textSize * 4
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
            Action {
                glyph: ""; label: qsTr("Archive"); keys: "e"
                visible: root.canArchive
                onClicked: backend.archive(backend.openUid)
            }
            Action {
                glyph: ""; label: qsTr("Trash"); keys: "#"
                visible: root.canTrash
                onClicked: backend.trash(backend.openUid)
            }
            Action {
                objectName: "starAction"
                glyph: root.message.starred ? "" : ""
                label: ""
                keys: "s"
                checked: root.message.starred === true
                checkable: false
                onClicked: backend.toggleStar(backend.openUid)
            }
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
                target: backend
                property real lastUid: 0
                function onReaderChanged() {
                    if (backend.openUid !== lastUid) {
                        lastUid = backend.openUid
                        flick.contentY = 0
                    }
                }
            }

            ColumnLayout {
                id: sheet
                x: 32
                y: 28
                width: Math.min(flick.width - 64, root.textSize * 60)
                spacing: 18

                Label {
                    objectName: "readerSubject"
                    Layout.fillWidth: true
                    text: root.message.subject || qsTr("(no subject)")
                    wrapMode: Text.Wrap
                    font.pixelSize: root.textSize + 8
                    font.bold: true
                }

                RowLayout {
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
                    spacing: 8
                    Repeater {
                        model: root.message.attachments || []
                        delegate: Rectangle {
                            id: chip
                            required property var modelData
                            required property int index
                            width: chipRow.implicitWidth + 24
                            height: chipRow.implicitHeight + 14
                            radius: Math.min(4, theme.radius)
                            color: chipHover.hovered ? theme.colors.selection : root.surface
                            border.color: root.line

                            RowLayout {
                                id: chipRow
                                anchors.centerIn: parent
                                spacing: 10
                                Label { text: ""; color: theme.accent; font.pixelSize: theme.textSize }
                                Label {
                                    text: chip.modelData.name
                                    font.pixelSize: theme.textSize
                                    elide: Text.ElideMiddle
                                    Layout.maximumWidth: root.textSize * 18
                                }
                                Label {
                                    text: Qt.locale().formattedDataSize(chip.modelData.size, 0)
                                    color: root.dim
                                    font.pixelSize: theme.textSize
                                }
                                Label {
                                    text: ""
                                    color: saveHover.hovered ? theme.accent : root.dim
                                    font.pixelSize: theme.textSize
                                    HoverHandler { id: saveHover; cursorShape: Qt.PointingHandCursor }
                                    TapHandler { onTapped: backend.saveAttachment(chip.index) }
                                    ToolTip.visible: saveHover.hovered
                                    ToolTip.text: qsTr("Save a copy")
                                }
                            }
                            HoverHandler { id: chipHover; cursorShape: Qt.PointingHandCursor }
                            TapHandler { onTapped: backend.openAttachment(chip.index) }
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
                    onLinkActivated: link => Qt.openUrlExternally(link)

                    HoverHandler {
                        cursorShape: body.hoveredLink !== "" ? Qt.PointingHandCursor : Qt.IBeamCursor
                    }
                }

                Label {
                    visible: root.message.hasHtml === true && root.message.loading !== true
                    text: qsTr("Shown as plain text. Press o to see the original in the browser.")
                    color: root.dim
                    font.pixelSize: theme.textSize
                    font.italic: true
                    wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }
            }
        }
    }
}
