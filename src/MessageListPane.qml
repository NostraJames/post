import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// The open folder's messages, newest first, with the search above them.
Item {
    id: root
    property int textSize: 14
    property color dim
    property color line
    readonly property bool terminal: backend.look === "terminal"
    readonly property var searchField: terminal ? terminalSearch : standardSearch
    readonly property bool searching: searchField.activeFocus || searchField.text !== ""
    // Double-click, Enter or Ctrl+O: the message in a window of its own.
    signal popOutRequested(var uid)

    function move(delta) {
        if (messages.count === 0)
            return
        const from = messages.currentIndex < 0 ? (delta > 0 ? -1 : messages.count) : messages.currentIndex
        const to = Math.max(0, Math.min(messages.count - 1, from + delta))
        backend.openMessage(backend.messages.uidAt(to))
    }
    function focusList() { messages.forceActiveFocus() }
    function focusSearch() {
        searchField.forceActiveFocus()
        searchField.selectAll()
    }
    function clearSearch() {
        standardSearch.text = ""
        terminalSearch.text = ""
        backend.search("")
        focusList()
    }
    function runSearch(text) {
        backend.search(text)
        focusList()
    }
    // Today's mail shows its time, this year's its day, older mail its year.
    // Takes the language, so a binding that calls it follows a switch.
    function shortDate(date, language) {
        if (!date || isNaN(date.getTime()))
            return ""
        const now = new Date()
        if (date.toDateString() === now.toDateString())
            return date.toLocaleTimeString(Qt.locale(language), Locale.ShortFormat)
        if (date.getFullYear() === now.getFullYear())
            return date.toLocaleDateString(Qt.locale(language), "d MMM")
        return date.toLocaleDateString(Qt.locale(language), Locale.ShortFormat)
    }
    function folderName() {
        for (const folder of backend.folders)
            if (folder.id === backend.currentFolder)
                return folder.name
        return ""
    }
    // Terminal: the folder as a path, ~/mail/inbox.
    function folderPath() {
        if (backend.searchQuery !== "")
            return "~/mail/search?" + backend.searchQuery
        for (const folder of backend.folders)
            if (folder.id === backend.currentFolder)
                return "~/mail/" + (folder.role !== "" ? folder.name.toLocaleLowerCase() : qsTr("labels") + "/" + folder.name)
        return "~/mail"
    }

    // The list follows the open message, wherever it was opened from.
    Connections {
        target: backend
        function onReaderChanged() {
            messages.currentIndex = backend.messages.indexOfUid(backend.openUid)
            if (messages.currentIndex >= 0)
                messages.positionViewAtIndex(messages.currentIndex, ListView.Contain)
        }
    }
    Connections {
        target: backend.messages
        function onCountChanged() { messages.currentIndex = backend.messages.indexOfUid(backend.openUid) }
        function onModelReset() { messages.currentIndex = backend.messages.indexOfUid(backend.openUid) }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: root.terminal ? 14 : 18
            Layout.rightMargin: root.terminal ? 14 : 18
            Layout.topMargin: root.terminal ? 12 : 14
            spacing: 10

            Label {
                objectName: "folderTitle"
                Layout.fillWidth: true
                text: root.terminal ? root.folderPath() : backend.searchQuery !== "" ? qsTr("Search") : root.folderName()
                color: root.terminal ? (theme.colors.blue || theme.foreground) : theme.foreground
                font.pixelSize: root.terminal ? root.textSize : root.textSize + 4
                font.bold: true
                elide: Text.ElideRight
            }
            BusyIndicator {
                Layout.preferredWidth: root.textSize * 1.6
                Layout.preferredHeight: root.textSize * 1.6
                padding: 0
                running: backend.loading && !root.terminal
                visible: running
            }
            Label {
                visible: !backend.loading || root.terminal
                text: root.terminal && backend.loading ? qsTr("loading…") : qsTr("%Ln messages", "", backend.messages.count)
                color: root.dim
                font.pixelSize: theme.textSize
            }
        }

        TextField {
            id: standardSearch
            objectName: "searchField"
            visible: !root.terminal
            Layout.fillWidth: true
            Layout.leftMargin: 14
            Layout.rightMargin: 14
            Layout.topMargin: 6
            placeholderText: qsTr("Search mail")
            font.pixelSize: root.textSize
            Material.roundedScale: theme.radius
            Material.containerStyle: Material.Outlined
            // Room for the magnifier, on whichever side mirroring puts it.
            leftPadding: Qt.application.layoutDirection === Qt.RightToLeft ? 16 : root.textSize * 2.4
            rightPadding: Qt.application.layoutDirection === Qt.RightToLeft ? root.textSize * 2.4 : 16
            onAccepted: root.runSearch(text)
            Keys.onEscapePressed: root.clearSearch()

            Label {
                anchors.left: parent.left
                anchors.leftMargin: root.textSize * 0.9
                anchors.verticalCenter: parent.verticalCenter
                text: ""
                color: root.dim
                font.pixelSize: root.textSize
            }
        }

        // Terminal: search is a prompt, as in less or vim.
        RowLayout {
            visible: root.terminal
            Layout.fillWidth: true
            Layout.leftMargin: 14
            Layout.rightMargin: 14
            Layout.topMargin: 4
            spacing: 6
            Label {
                text: "/"
                color: theme.accent
                font.pixelSize: root.textSize
                font.bold: true
            }
            TextField {
                id: terminalSearch
                objectName: "terminalSearch"
                Layout.fillWidth: true
                placeholderText: qsTr("search mail")
                font.pixelSize: root.textSize
                background: Item {}
                leftPadding: 0
                topPadding: 4
                bottomPadding: 4
                onAccepted: root.runSearch(text)
                Keys.onEscapePressed: root.clearSearch()
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.topMargin: root.terminal ? 4 : 10
            Layout.preferredHeight: 1
            color: root.line
        }

        ListView {
            id: messages
            objectName: "messages"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            focus: true
            keyNavigationEnabled: false
            model: backend.messages
            currentIndex: -1
            boundsBehavior: Flickable.StopAtBounds
            highlightMoveDuration: 0
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

            // Older mail loads as the list nears its end.
            onAtYEndChanged: if (atYEnd && backend.canLoadMore) backend.loadMore()
            onContentHeightChanged: if (count > 0 && contentHeight <= height && backend.canLoadMore) backend.loadMore()

            delegate: Rectangle {
                id: row
                required property int index
                required property var uid
                required property string name
                required property string email
                required property string subject
                required property var date
                required property bool unread
                required property bool starred
                required property bool attachment
                readonly property bool current: ListView.isCurrentItem
                readonly property color readColor: Qt.tint(theme.foreground, Qt.rgba(theme.background.r, theme.background.g, theme.background.b, 0.2))

                width: ListView.view.width
                height: root.terminal ? terminalLine.implicitHeight + 8 : content.implicitHeight + 24
                // Terminal: the cursor row is drawn inverted, as a TUI does.
                color: root.terminal ? (current ? theme.accent : hover.hovered ? theme.colors.selection : "transparent")
                     : current ? theme.colors.selection
                     : hover.hovered ? Qt.rgba(theme.colors.selection.r, theme.colors.selection.g, theme.colors.selection.b, 0.45)
                     : "transparent"

                Rectangle {
                    anchors.left: parent.left
                    width: 3
                    height: parent.height
                    color: theme.accent
                    visible: row.current && !root.terminal
                }

                // Terminal: one line per message, as mutt lists them.
                //   N*+ 30 Nov  Mira Castell      Cabin for the long weekend?
                RowLayout {
                    id: terminalLine
                    visible: root.terminal
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.leftMargin: 14
                    anchors.rightMargin: 14
                    spacing: root.textSize * 0.8
                    readonly property color ink: row.current ? theme.accentForeground : row.unread ? theme.foreground : row.readColor

                    Label {
                        // N new, * starred, + attachment, in fixed columns.
                        text: (row.unread ? "N" : " ") + (row.starred ? "*" : " ") + (row.attachment ? "+" : " ")
                        color: row.current ? theme.accentForeground : theme.accent
                        font.pixelSize: root.textSize
                        font.bold: true
                    }
                    Label {
                        Layout.preferredWidth: root.textSize * 5.6
                        text: root.shortDate(row.date, translator.language)
                        color: row.current ? theme.accentForeground : root.dim
                        font.pixelSize: root.textSize
                        elide: Text.ElideRight
                    }
                    Label {
                        Layout.preferredWidth: root.textSize * 9.5
                        text: row.name || row.email || qsTr("(nobody)")
                        color: terminalLine.ink
                        font.pixelSize: root.textSize
                        font.bold: row.unread
                        elide: Text.ElideRight
                    }
                    Label {
                        Layout.fillWidth: true
                        text: row.subject || qsTr("(no subject)")
                        color: terminalLine.ink
                        font.pixelSize: root.textSize
                        font.bold: row.unread
                        elide: Text.ElideRight
                    }
                }

                ColumnLayout {
                    id: content
                    visible: !root.terminal
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.leftMargin: 18
                    anchors.rightMargin: 16
                    spacing: 4

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8

                        Rectangle {
                            Layout.preferredWidth: 7
                            Layout.preferredHeight: 7
                            radius: 3.5
                            color: theme.accent
                            visible: row.unread
                        }
                        Label {
                            Layout.fillWidth: true
                            text: row.name || row.email || qsTr("(nobody)")
                            elide: Text.ElideRight
                            font.pixelSize: root.textSize
                            font.bold: row.unread
                            color: row.unread || row.current ? theme.foreground : row.readColor
                        }
                        Label {
                            visible: row.attachment
                            text: ""
                            color: root.dim
                            font.pixelSize: theme.textSize
                        }
                        Label {
                            visible: row.starred
                            text: ""
                            color: theme.colors.yellow
                            font.pixelSize: theme.textSize
                        }
                        Label {
                            text: root.shortDate(row.date, translator.language)
                            color: row.unread ? theme.accent : root.dim
                            font.pixelSize: theme.textSize
                        }
                    }
                    Label {
                        Layout.fillWidth: true
                        Layout.leftMargin: row.unread ? 15 : 0
                        text: row.subject || qsTr("(no subject)")
                        elide: Text.ElideRight
                        font.pixelSize: root.textSize - 1
                        color: row.unread ? theme.foreground : root.dim
                    }
                }

                Rectangle {
                    visible: !root.terminal
                    anchors.bottom: parent.bottom
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.leftMargin: 18
                    height: 1
                    color: root.line
                    opacity: 0.6
                }

                HoverHandler { id: hover }
                TapHandler {
                    onTapped: {
                        root.focusList()
                        backend.openMessage(row.uid)
                    }
                    onDoubleTapped: root.popOutRequested(row.uid)
                }
            }

            footer: Item {
                width: ListView.view.width
                height: backend.canLoadMore || (backend.loading && messages.count > 0) ? 48 : 0
                BusyIndicator {
                    anchors.centerIn: parent
                    height: 28
                    width: 28
                    running: parent.height > 0 && backend.loading
                    visible: running
                }
            }

            // An empty folder says so, rather than showing a blank pane.
            Label {
                objectName: "emptyList"
                anchors.centerIn: parent
                width: parent.width - 48
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                visible: messages.count === 0 && !backend.loading
                text: backend.searchQuery !== "" ? qsTr("Nothing matches “%1”").arg(backend.searchQuery)
                                                 : qsTr("Nothing here")
                color: root.dim
                font.pixelSize: root.textSize
            }
        }
    }
}
