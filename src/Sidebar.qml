import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// The account's folders, Gmail's own first and then the labels.
Rectangle {
    id: root
    property int textSize: 14
    property color dim
    property color surface
    signal composeRequested()

    color: surface

    function number(value, language) {
        return Number(value).toLocaleString(Qt.locale(language), 'f', 0)
    }

    // Nerd Font glyphs, as Omarchy's bar uses; every Omarchy font has them.
    function icon(role) {
        switch (role) {
        case "inbox": return ""
        case "starred": return ""
        case "sent": return ""
        case "drafts": return ""
        case "all": return ""
        case "spam": return ""
        case "trash": return ""
        }
        return ""
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 12
        spacing: 4

        Button {
            id: composeButton
            objectName: "composeButton"
            Layout.fillWidth: true
            Layout.bottomMargin: 12
            highlighted: true
            focusPolicy: Qt.NoFocus
            text: qsTr("Compose")
            font.pixelSize: root.textSize
            Material.roundedScale: theme.radius
            onClicked: root.composeRequested()
            // A highlighted button colors its caption by Material's own
            // rule, not Material.foreground, so it can't read on every accent.
            contentItem: Label {
                text: "  " + composeButton.text
                font: composeButton.font
                color: theme.accentForeground
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
            }
        }

        ListView {
            id: folders
            objectName: "folders"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            spacing: 2
            model: backend.folders
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

            delegate: Rectangle {
                id: row
                required property var modelData
                required property int index
                readonly property bool current: modelData.id === backend.currentFolder
                // Gmail's own folders, then a gap, then the labels.
                readonly property bool firstLabel: modelData.role === ""
                                                   && (index === 0 || backend.folders[index - 1].role !== "")
                width: ListView.view.width
                height: Math.round(root.textSize * 2.3) + (firstLabel ? 18 : 0)
                color: "transparent"

                Rectangle {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    height: Math.round(root.textSize * 2.3)
                    radius: Math.min(4, theme.radius)
                    color: row.current ? theme.colors.selection : hover.hovered ? Qt.rgba(theme.colors.selection.r, theme.colors.selection.g, theme.colors.selection.b, 0.5) : "transparent"

                    // The open folder is marked by an accent bar, as
                    // Omarchy marks the active workspace.
                    Rectangle {
                        anchors.left: parent.left
                        anchors.verticalCenter: parent.verticalCenter
                        width: 3
                        height: parent.height - 10
                        radius: 1
                        color: theme.accent
                        visible: row.current
                    }

                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 14
                        anchors.rightMargin: 10
                        spacing: 10

                        Label {
                            Layout.preferredWidth: root.textSize * 1.3
                            text: root.icon(row.modelData.role)
                            color: row.current ? theme.accent : root.dim
                            font.pixelSize: root.textSize
                            horizontalAlignment: Text.AlignHCenter
                        }
                        Label {
                            Layout.fillWidth: true
                            text: row.modelData.name
                            elide: Text.ElideRight
                            font.pixelSize: root.textSize
                            font.bold: row.current
                            color: row.current ? theme.foreground : Qt.tint(theme.foreground, Qt.rgba(theme.background.r, theme.background.g, theme.background.b, 0.2))
                        }
                        Label {
                            visible: row.modelData.unread > 0
                            // Reads the language, so the digits follow a switch.
                            text: root.number(row.modelData.unread, translator.language)
                            color: theme.accent
                            font.pixelSize: root.textSize - 1
                            font.bold: true
                        }
                    }

                    HoverHandler { id: hover }
                    TapHandler { onTapped: backend.openFolder(row.modelData.id) }
                }
            }
        }

        Label {
            Layout.fillWidth: true
            Layout.topMargin: 8
            text: backend.account
            elide: Text.ElideMiddle
            color: root.dim
            font.pixelSize: theme.textSize
        }
        Label {
            objectName: "signOut"
            text: qsTr("Sign out")
            color: signOutHover.hovered ? theme.colors.red : root.dim
            font.pixelSize: theme.textSize
            font.underline: signOutHover.hovered
            HoverHandler { id: signOutHover; cursorShape: Qt.PointingHandCursor }
            TapHandler { onTapped: signOutDialog.open() }
        }
    }

    // Signing out forgets the app password, and Google never shows one twice.
    Dialog {
        id: signOutDialog
        objectName: "signOutDialog"
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        title: qsTr("Sign out of %1?").arg(backend.account)
        Material.roundedScale: theme.radius
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }
        onAccepted: backend.signOut()
        footer: DialogButtonBox {
            LayoutMirroring.enabled: Qt.application.layoutDirection === Qt.RightToLeft
            background: Item {}
            Button {
                text: qsTr("Cancel")
                flat: true
                Material.roundedScale: theme.radius
                DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
            }
            Button {
                text: qsTr("Sign out")
                flat: true
                Material.roundedScale: theme.radius
                Material.foreground: theme.colors.red
                DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole
            }
        }
        // A dialog sizes itself to its content's implicit size.
        Item {
            LayoutMirroring.enabled: Qt.application.layoutDirection === Qt.RightToLeft
            implicitWidth: 380
            implicitHeight: signOutText.implicitHeight
            Label {
                id: signOutText
                width: parent.width
                wrapMode: Text.Wrap
                text: qsTr("Post forgets the app password. To sign in again you'll need a new one from Google.")
                color: root.dim
                font.pixelSize: theme.textSize
            }
        }
    }
}
