import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// Signing in: Gmail over IMAP takes the address and an app password, which
// Google makes for accounts with 2-Step Verification.
Item {
    id: root
    property int textSize: 14
    property color dim
    property color surface
    property color line

    function signIn() {
        backend.signIn(emailField.text, passwordField.text, nameField.text)
    }

    // The saved address comes back when the password needs entering again.
    Connections {
        target: backend
        function onStateChanged() {
            if (backend.state === "setup" && emailField.text === "")
                emailField.text = backend.account
            if (backend.state === "setup")
                passwordField.text = ""
        }
    }
    onVisibleChanged: if (visible) emailField.forceActiveFocus()
    Component.onCompleted: if (visible) emailField.forceActiveFocus()

    Rectangle {
        id: card
        anchors.centerIn: parent
        width: Math.min(parent.width - 48, root.textSize * 40)
        height: form.implicitHeight + 72
        color: root.surface
        border.color: root.line
        radius: theme.radius

        ColumnLayout {
            id: form
            anchors.fill: parent
            anchors.margins: 36
            spacing: 14

            RowLayout {
                spacing: 14
                Label {
                    text: ""
                    color: theme.accent
                    font.pixelSize: root.textSize * 2
                }
                Label {
                    text: qsTr("Sign in to Gmail")
                    font.pixelSize: root.textSize + 8
                    font.bold: true
                }
            }

            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: root.dim
                font.pixelSize: theme.textSize + 1
                textFormat: Text.StyledText
                linkColor: theme.accent
                text: qsTr("Post uses an app password, kept in your keyring. Turn on 2-Step Verification for your Google account, then make one at <a href=\"%1\">myaccount.google.com/apppasswords</a>.").arg("https://myaccount.google.com/apppasswords")
                onLinkActivated: link => Qt.openUrlExternally(link)
                HoverHandler { cursorShape: parent.hoveredLink !== "" ? Qt.PointingHandCursor : Qt.ArrowCursor }
            }

            TextField {
                id: emailField
                objectName: "emailField"
                Layout.fillWidth: true
                Layout.topMargin: 8
                placeholderText: qsTr("Gmail address")
                inputMethodHints: Qt.ImhEmailCharactersOnly | Qt.ImhNoAutoUppercase
                font.pixelSize: root.textSize
                Material.roundedScale: theme.radius
                Material.containerStyle: Material.Outlined
                onAccepted: passwordField.forceActiveFocus()
            }
            TextField {
                id: passwordField
                objectName: "passwordField"
                Layout.fillWidth: true
                placeholderText: qsTr("App password")
                echoMode: TextInput.Password
                font.pixelSize: root.textSize
                Material.roundedScale: theme.radius
                Material.containerStyle: Material.Outlined
                onAccepted: nameField.forceActiveFocus()
            }
            TextField {
                id: nameField
                objectName: "nameField"
                Layout.fillWidth: true
                placeholderText: qsTr("Your name, as people see it (optional)")
                font.pixelSize: root.textSize
                Material.roundedScale: theme.radius
                Material.containerStyle: Material.Outlined
                onAccepted: root.signIn()
            }

            Label {
                objectName: "setupError"
                Layout.fillWidth: true
                visible: backend.setupError !== ""
                text: backend.setupError
                wrapMode: Text.Wrap
                color: theme.colors.red
                font.pixelSize: theme.textSize + 1
            }

            Button {
                id: signInButton
                objectName: "signInButton"
                Layout.alignment: Qt.AlignRight
                Layout.topMargin: 6
                highlighted: true
                text: qsTr("Sign in")
                font.pixelSize: root.textSize
                Material.roundedScale: theme.radius
                onClicked: root.signIn()
                // A highlighted button colors its caption by Material's own
                // rule, not Material.foreground, so it can't read on every accent.
                contentItem: Label {
                    text: signInButton.text
                    font: signInButton.font
                    color: theme.accentForeground
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
            }
        }
    }
}
