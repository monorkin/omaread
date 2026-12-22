import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: win
    width: 1120
    height: 760
    minimumWidth: 640
    minimumHeight: 460
    visible: true
    title: backend.hasBook && backend.bookTitle.length > 0 ? backend.bookTitle + " — Omaread" : "Omaread"
    color: theme.background

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    // Keep WebEngine uninitialized until the user actually opens a book so the
    // library launches instantaneously; once loaded, keep it warm across books.
    property bool readerEverOpened: false
    property bool sidebarOpen: false
    // 0 = Contents, 1 = Bookmarks, 2 = Search
    property int sidebarTab: 0
    readonly property bool typing: searchField.activeFocus

    readonly property color panelColor: theme.colors.lighter_background || (theme.light ? Qt.darker(theme.background, 1.04) : Qt.lighter(theme.background, 1.15))
    readonly property color borderColor: theme.colors.selection || (theme.light ? Qt.darker(theme.background, 1.15) : Qt.lighter(theme.background, 1.35))
    readonly property color mutedColor: theme.colors.muted || theme.colors.dark_foreground || Qt.alpha(theme.foreground, 0.6)

    function ensureReaderLoaded() {
        if (backend.hasBook && !backend.stubReader)
            win.readerEverOpened = true
    }

    function openSearch() {
        if (!backend.hasBook)
            return
        win.sidebarTab = 2
        win.sidebarOpen = true
        searchField.forceActiveFocus()
        searchField.selectAll()
    }

    function handleEscape() {
        if (help.opened) {
            help.close()
        } else if (typographyPopup.opened) {
            typographyPopup.close()
        } else if (win.sidebarOpen) {
            win.sidebarOpen = false
        } else if (backend.hasBook) {
            backend.closeBook()
        }
    }

    function handleForwardedKey(key, ctrl, shift) {
        if (ctrl) {
            const lower = key.toLowerCase()
            if (lower === "f") openSearch()
            else if (lower === "o") backend.pickBook()
            else if (lower === "q") Qt.quit()
            else if (key === "+" || key === "=") backend.increaseFontSize()
            else if (key === "-") backend.decreaseFontSize()
            else if (key === "0") backend.resetFontSize()
            return
        }
        if (key === "Escape") { handleEscape(); return }
        if (key === "?") { help.opened ? help.close() : help.open(); return }
        if (key === "/") { openSearch(); return }
        if (key === " ") { shift ? backend.prevPage() : backend.nextPage(); return }
        if (key === "ArrowRight" || key === "PageDown") { backend.goRight(); return }
        if (key === "ArrowLeft" || key === "PageUp") { backend.goLeft(); return }
        if (key === "[") { backend.goBack(); return }
        if (key === "]") { backend.goForward(); return }
        if (key === "+" || key === "=") { backend.increaseFontSize(); return }
        if (key === "-") { backend.decreaseFontSize(); return }
        if (key === "0") { backend.resetFontSize(); return }

        const lower = key.toLowerCase()
        if (lower === "l" || lower === "j") backend.nextPage()
        else if (lower === "h" || lower === "k") backend.prevPage()
        else if (lower === "t") win.sidebarOpen = !win.sidebarOpen
        else if (lower === "b") backend.toggleBookmark()
        else if (lower === "a") typographyPopup.opened ? typographyPopup.close() : typographyPopup.open()
        else if (lower === "f") backend.cycleFontFamily()
        else if (lower === "m") backend.togglePaginated()
        else if (lower === "o") backend.pickBook()
        else if (lower === "q") Qt.quit()
    }

    Component.onCompleted: ensureReaderLoaded()

    Connections {
        target: backend
        function onBookChanged() {
            win.ensureReaderLoaded()
            if (!backend.hasBook) {
                win.sidebarOpen = false
                typographyPopup.close()
            }
        }
        function onShortcutFromReader(key, ctrl, shift) {
            win.handleForwardedKey(key, ctrl, shift)
        }
    }

    // Global & reader shortcuts (disabled while typing in search).
    Shortcut { sequence: "?"; enabled: !win.typing; onActivated: help.opened ? help.close() : help.open() }
    Shortcut { sequence: "Q"; enabled: !win.typing; onActivated: Qt.quit() }
    Shortcut { sequence: "Ctrl+Q"; onActivated: Qt.quit() }
    Shortcut { sequence: "O"; enabled: !win.typing; onActivated: backend.pickBook() }
    Shortcut { sequence: "Ctrl+O"; onActivated: backend.pickBook() }
    Shortcut { sequence: "Escape"; enabled: !win.typing; onActivated: win.handleEscape() }

    // Library list navigation.
    Shortcut { sequence: "Up"; enabled: !win.typing && !backend.hasBook; onActivated: recentList.decrementCurrentIndex() }
    Shortcut { sequence: "Down"; enabled: !win.typing && !backend.hasBook; onActivated: recentList.incrementCurrentIndex() }
    Shortcut { sequence: "K"; enabled: !win.typing && !backend.hasBook; onActivated: recentList.decrementCurrentIndex() }
    Shortcut { sequence: "J"; enabled: !win.typing && !backend.hasBook; onActivated: recentList.incrementCurrentIndex() }
    Shortcut {
        sequence: "Return"
        enabled: !win.typing && !backend.hasBook && recentList.count > 0 && recentList.currentIndex >= 0
        onActivated: backend.openFile(backend.recentBooks[recentList.currentIndex].path)
    }

    // Reader navigation and controls.
    Shortcut { sequence: "Space"; enabled: !win.typing && backend.hasBook; onActivated: backend.nextPage() }
    Shortcut { sequence: "Shift+Space"; enabled: !win.typing && backend.hasBook; onActivated: backend.prevPage() }
    Shortcut { sequence: "Right"; enabled: !win.typing && backend.hasBook; onActivated: backend.goRight() }
    Shortcut { sequence: "Left"; enabled: !win.typing && backend.hasBook; onActivated: backend.goLeft() }
    Shortcut { sequence: "PgDown"; enabled: !win.typing && backend.hasBook; onActivated: backend.nextPage() }
    Shortcut { sequence: "PgUp"; enabled: !win.typing && backend.hasBook; onActivated: backend.prevPage() }
    Shortcut { sequence: "L"; enabled: !win.typing && backend.hasBook; onActivated: backend.nextPage() }
    Shortcut { sequence: "H"; enabled: !win.typing && backend.hasBook; onActivated: backend.prevPage() }
    Shortcut { sequence: "J"; enabled: !win.typing && backend.hasBook; onActivated: backend.nextPage() }
    Shortcut { sequence: "K"; enabled: !win.typing && backend.hasBook; onActivated: backend.prevPage() }
    Shortcut { sequence: "["; enabled: !win.typing && backend.hasBook; onActivated: backend.goBack() }
    Shortcut { sequence: "]"; enabled: !win.typing && backend.hasBook; onActivated: backend.goForward() }
    Shortcut { sequence: "T"; enabled: !win.typing && backend.hasBook; onActivated: win.sidebarOpen = !win.sidebarOpen }
    Shortcut { sequence: "/"; enabled: !win.typing && backend.hasBook; onActivated: win.openSearch() }
    Shortcut { sequence: "Ctrl+F"; enabled: backend.hasBook; onActivated: win.openSearch() }
    Shortcut { sequence: "B"; enabled: !win.typing && backend.hasBook; onActivated: backend.toggleBookmark() }
    Shortcut { sequence: "A"; enabled: !win.typing && backend.hasBook; onActivated: typographyPopup.opened ? typographyPopup.close() : typographyPopup.open() }
    Shortcut { sequence: "+"; enabled: !win.typing && backend.hasBook; onActivated: backend.increaseFontSize() }
    Shortcut { sequence: "="; enabled: !win.typing && backend.hasBook; onActivated: backend.increaseFontSize() }
    Shortcut { sequence: "-"; enabled: !win.typing && backend.hasBook; onActivated: backend.decreaseFontSize() }
    Shortcut { sequence: "0"; enabled: !win.typing && backend.hasBook; onActivated: backend.resetFontSize() }
    Shortcut { sequence: "F"; enabled: !win.typing && backend.hasBook; onActivated: backend.cycleFontFamily() }
    Shortcut { sequence: "M"; enabled: !win.typing && backend.hasBook; onActivated: backend.togglePaginated() }

    DropArea {
        anchors.fill: parent
        onDropped: function(drop) {
            if (drop.hasUrls && drop.urls.length > 0)
                backend.openFile(drop.urls[0].toString())
        }
    }

    // Right-to-left languages mirror the window; the Translator sets the
    // application's layout direction.
    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true

        ColumnLayout {
            anchors.fill: parent
            spacing: 0

            // Top bar: library actions when idle, quiet reading chrome when reading.
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 48
                color: win.panelColor

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 16
                    anchors.rightMargin: 16
                    spacing: 8

                    ToolButton {
                        id: libraryButton
                        objectName: "libraryButton"
                        visible: backend.hasBook
                        text: qsTr("Library")
                        focusPolicy: Qt.NoFocus
                        Material.roundedScale: Math.min(4, theme.radius)
                        onClicked: backend.closeBook()
                    }

                    ToolButton {
                        id: tocButton
                        objectName: "tocButton"
                        visible: backend.hasBook
                        text: qsTr("Contents")
                        highlighted: win.sidebarOpen
                        focusPolicy: Qt.NoFocus
                        Material.roundedScale: Math.min(4, theme.radius)
                        onClicked: win.sidebarOpen = !win.sidebarOpen
                    }

                    Label {
                        objectName: "headerTitle"
                        Layout.fillWidth: true
                        text: backend.hasBook
                              ? (backend.chapterTitle.length > 0
                                 ? backend.bookTitle + "  ·  " + backend.chapterTitle
                                 : backend.bookTitle)
                              : "Omaread"
                        font.pixelSize: backend.hasBook ? 14 : 18
                        font.bold: !backend.hasBook
                        elide: Text.ElideRight
                        horizontalAlignment: backend.hasBook ? Text.AlignHCenter : Text.AlignLeft
                        color: backend.hasBook ? win.mutedColor : theme.foreground
                    }

                    ToolButton {
                        id: bookmarkButton
                        objectName: "bookmarkButton"
                        visible: backend.hasBook
                        text: backend.bookmarked ? qsTr("Bookmarked") : qsTr("Bookmark")
                        highlighted: backend.bookmarked
                        focusPolicy: Qt.NoFocus
                        Material.roundedScale: Math.min(4, theme.radius)
                        onClicked: backend.toggleBookmark()
                    }

                    ToolButton {
                        id: searchButton
                        objectName: "searchButton"
                        visible: backend.hasBook
                        text: qsTr("Search")
                        focusPolicy: Qt.NoFocus
                        Material.roundedScale: Math.min(4, theme.radius)
                        onClicked: win.openSearch()
                    }

                    ToolButton {
                        id: typeButton
                        objectName: "typeButton"
                        visible: backend.hasBook
                        text: qsTr("Aa")
                        focusPolicy: Qt.NoFocus
                        Material.roundedScale: Math.min(4, theme.radius)
                        onClicked: typographyPopup.opened ? typographyPopup.close() : typographyPopup.open()
                    }

                    Button {
                        id: openButton
                        objectName: "openButton"
                        visible: !backend.hasBook
                        text: qsTr("Open Book")
                        highlighted: true
                        focusPolicy: Qt.NoFocus
                        Material.roundedScale: theme.radius
                        onClicked: backend.pickBook()
                        contentItem: Label {
                            text: openButton.text
                            font: openButton.font
                            color: theme.accentForeground
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                        }
                    }

                    ToolButton {
                        id: helpButton
                        objectName: "helpButton"
                        text: "?"
                        focusPolicy: Qt.NoFocus
                        Material.roundedScale: Math.min(4, theme.radius)
                        onClicked: help.opened ? help.close() : help.open()
                    }
                }

                Rectangle {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    height: 1
                    color: win.borderColor
                }
            }

            // Inline error banner when a file cannot be opened.
            Rectangle {
                id: errorBanner
                objectName: "errorBanner"
                Layout.fillWidth: true
                Layout.preferredHeight: visible ? 44 : 0
                visible: backend.errorMessage.length > 0
                color: theme.colors.red || "#b00020"

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 16
                    anchors.rightMargin: 12
                    spacing: 12

                    Label {
                        objectName: "errorLabel"
                        Layout.fillWidth: true
                        text: backend.errorMessage
                        color: "white"
                        elide: Text.ElideRight
                    }

                    ToolButton {
                        text: qsTr("Dismiss")
                        focusPolicy: Qt.NoFocus
                        onClicked: backend.dismissError()
                        contentItem: Label {
                            text: qsTr("Dismiss")
                            color: "white"
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                        }
                    }
                }
            }

            // Main content area: 0 = Library, 1 = Reader.
            StackLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                currentIndex: backend.hasBook ? 1 : 0

                // Page 0: Library / Empty state.
                Item {
                    id: libraryPage
                    objectName: "libraryPage"

                    ColumnLayout {
                        anchors.fill: parent
                        anchors.margins: 32
                        spacing: 16
                        visible: recentList.count > 0

                        Label {
                            text: qsTr("Recent books")
                            font.pixelSize: 13
                            font.bold: true
                            color: win.mutedColor
                        }

                        ListView {
                            id: recentList
                            objectName: "recentList"
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            clip: true
                            spacing: 6
                            model: backend.recentBooks
                            delegate: Rectangle {
                                required property int index
                                required property var modelData
                                width: ListView.view.width
                                height: 68
                                radius: Math.min(6, theme.radius)
                                color: ListView.isCurrentItem ? win.borderColor : win.panelColor

                                RowLayout {
                                    anchors.fill: parent
                                    anchors.leftMargin: 16
                                    anchors.rightMargin: 16
                                    spacing: 16

                                    Rectangle {
                                        Layout.preferredWidth: 44
                                        Layout.preferredHeight: 32
                                        radius: Math.min(4, theme.radius)
                                        color: theme.background
                                        border.color: win.borderColor

                                        Label {
                                            anchors.centerIn: parent
                                            text: modelData.format || "EPUB"
                                            font.pixelSize: 10
                                            font.bold: true
                                            color: theme.accent
                                        }
                                    }

                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        spacing: 2

                                        Label {
                                            Layout.fillWidth: true
                                            text: modelData.title || ""
                                            font.pixelSize: 15
                                            font.bold: true
                                            elide: Text.ElideRight
                                        }

                                        Label {
                                            Layout.fillWidth: true
                                            text: modelData.author || modelData.path || ""
                                            font.pixelSize: 12
                                            color: win.mutedColor
                                            elide: Text.ElideRight
                                        }
                                    }

                                    Label {
                                        text: (Math.round((modelData.progress || 0) * 100)).toLocaleString(Qt.locale(), 'f', 0) + "%"
                                        font.pixelSize: 12
                                        color: win.mutedColor
                                        // Depend on translator.language so numerals re-format live.
                                        visible: translator.language.length > 0
                                    }
                                }

                                MouseArea {
                                    anchors.fill: parent
                                    onClicked: recentList.currentIndex = index
                                    onDoubleClicked: backend.openFile(modelData.path)
                                }
                            }
                        }
                    }

                    // Empty state when no books have been opened yet.
                    ColumnLayout {
                        objectName: "emptyState"
                        anchors.centerIn: parent
                        width: Math.min(440, parent.width - 64)
                        spacing: 16
                        visible: recentList.count === 0

                        Image {
                            Layout.alignment: Qt.AlignHCenter
                            Layout.preferredWidth: 64
                            Layout.preferredHeight: 64
                            source: "qrc:/omaread.svg"
                            fillMode: Image.PreserveAspectFit
                        }

                        Label {
                            Layout.fillWidth: true
                            horizontalAlignment: Text.AlignHCenter
                            text: qsTr("No books yet")
                            font.pixelSize: 24
                            font.bold: true
                        }

                        Label {
                            Layout.fillWidth: true
                            horizontalAlignment: Text.AlignHCenter
                            wrapMode: Text.Wrap
                            text: qsTr("Open an EPUB, MOBI, AZW3, FB2, or CBZ file, or drop one onto this window.")
                            color: win.mutedColor
                        }

                        Button {
                            id: emptyOpenButton
                            objectName: "emptyOpenButton"
                            Layout.alignment: Qt.AlignHCenter
                            Layout.topMargin: 8
                            text: qsTr("Open Book")
                            highlighted: true
                            focusPolicy: Qt.NoFocus
                            Material.roundedScale: theme.radius
                            onClicked: backend.pickBook()
                            contentItem: Label {
                                text: emptyOpenButton.text
                                font: emptyOpenButton.font
                                color: theme.accentForeground
                                horizontalAlignment: Text.AlignHCenter
                                verticalAlignment: Text.AlignVCenter
                            }
                        }
                    }
                }

                // Page 1: Active reader view + collapsible sidebar + bottom progress bar.
                Item {
                    id: readerPage
                    objectName: "readerPage"

                    RowLayout {
                        anchors.fill: parent
                        spacing: 0

                        // Collapsible left sidebar: Contents, Bookmarks, Search.
                        Rectangle {
                            id: sidebar
                            objectName: "sidebar"
                            Layout.preferredWidth: win.sidebarOpen ? 300 : 0
                            Layout.fillHeight: true
                            visible: win.sidebarOpen
                            color: win.panelColor
                            clip: true

                            ColumnLayout {
                                anchors.fill: parent
                                anchors.margins: 12
                                spacing: 10

                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 4

                                    Repeater {
                                        model: [
                                            qsTr("Contents"),
                                            qsTr("Bookmarks"),
                                            qsTr("Search")
                                        ]
                                        delegate: Button {
                                            required property int index
                                            required property string modelData
                                            Layout.fillWidth: true
                                            text: modelData
                                            flat: win.sidebarTab !== index
                                            highlighted: win.sidebarTab === index
                                            focusPolicy: Qt.NoFocus
                                            Material.roundedScale: Math.min(4, theme.radius)
                                            onClicked: {
                                                win.sidebarTab = index
                                                if (index === 2)
                                                    searchField.forceActiveFocus()
                                            }
                                            contentItem: Label {
                                                text: modelData
                                                font.pixelSize: 12
                                                color: win.sidebarTab === index ? theme.accentForeground : theme.foreground
                                                horizontalAlignment: Text.AlignHCenter
                                                verticalAlignment: Text.AlignVCenter
                                                elide: Text.ElideRight
                                            }
                                        }
                                    }
                                }

                                StackLayout {
                                    Layout.fillWidth: true
                                    Layout.fillHeight: true
                                    currentIndex: win.sidebarTab

                                    // Tab 0: Table of Contents.
                                    Item {
                                        ListView {
                                            id: tocList
                                            objectName: "tocList"
                                            anchors.fill: parent
                                            clip: true
                                            spacing: 2
                                            model: backend.toc
                                            delegate: Rectangle {
                                                required property var modelData
                                                width: ListView.view.width
                                                height: 36
                                                radius: Math.min(4, theme.radius)
                                                color: tocMouse.containsMouse ? win.borderColor : "transparent"

                                                Label {
                                                    anchors.fill: parent
                                                    anchors.leftMargin: 10 + Math.min(modelData.depth || 0, 4) * 14
                                                    anchors.rightMargin: 10
                                                    verticalAlignment: Text.AlignVCenter
                                                    text: modelData.label || ""
                                                    elide: Text.ElideRight
                                                    font.pixelSize: 13
                                                }

                                                MouseArea {
                                                    id: tocMouse
                                                    anchors.fill: parent
                                                    hoverEnabled: true
                                                    onClicked: backend.goToTarget(modelData.href)
                                                }
                                            }
                                        }

                                        Label {
                                            anchors.centerIn: parent
                                            visible: tocList.count === 0
                                            text: qsTr("No table of contents")
                                            color: win.mutedColor
                                        }
                                    }

                                    // Tab 1: Bookmarks.
                                    Item {
                                        ListView {
                                            id: bookmarkList
                                            objectName: "bookmarkList"
                                            anchors.fill: parent
                                            clip: true
                                            spacing: 4
                                            model: backend.bookmarks
                                            delegate: Rectangle {
                                                required property var modelData
                                                width: ListView.view.width
                                                height: 48
                                                radius: Math.min(4, theme.radius)
                                                color: bmMouse.containsMouse ? win.borderColor : "transparent"

                                                RowLayout {
                                                    anchors.fill: parent
                                                    anchors.leftMargin: 10
                                                    anchors.rightMargin: 10
                                                    spacing: 8

                                                    Label {
                                                        Layout.fillWidth: true
                                                        text: modelData.label || ""
                                                        elide: Text.ElideRight
                                                        font.pixelSize: 13
                                                    }

                                                    Label {
                                                        text: Math.round((modelData.progress || 0) * 100) + "%"
                                                        font.pixelSize: 11
                                                        color: win.mutedColor
                                                    }
                                                }

                                                MouseArea {
                                                    id: bmMouse
                                                    anchors.fill: parent
                                                    hoverEnabled: true
                                                    onClicked: backend.goToTarget(modelData.cfi)
                                                }
                                            }
                                        }

                                        Label {
                                            anchors.centerIn: parent
                                            visible: bookmarkList.count === 0
                                            text: qsTr("Press B to bookmark this page")
                                            color: win.mutedColor
                                            wrapMode: Text.Wrap
                                            width: parent.width - 24
                                            horizontalAlignment: Text.AlignHCenter
                                        }
                                    }

                                    // Tab 2: Search.
                                    Item {
                                        ColumnLayout {
                                            anchors.fill: parent
                                            spacing: 8

                                            TextField {
                                                id: searchField
                                                objectName: "searchField"
                                                Layout.fillWidth: true
                                                placeholderText: qsTr("Search in book")
                                                Material.roundedScale: Math.min(4, theme.radius)
                                                onAccepted: backend.startSearch(text)
                                                Keys.onEscapePressed: {
                                                    searchField.focus = false
                                                    win.sidebarOpen = false
                                                }
                                            }

                                            Label {
                                                Layout.fillWidth: true
                                                visible: backend.searching || backend.searchResults.length > 0
                                                text: backend.searching
                                                      ? qsTr("Searching…")
                                                      : qsTr("%Ln matches", "", backend.searchResults.length)
                                                font.pixelSize: 12
                                                color: win.mutedColor
                                            }

                                            ListView {
                                                id: searchList
                                                objectName: "searchList"
                                                Layout.fillWidth: true
                                                Layout.fillHeight: true
                                                clip: true
                                                spacing: 4
                                                model: backend.searchResults
                                                delegate: Rectangle {
                                                    required property var modelData
                                                    width: ListView.view.width
                                                    height: 64
                                                    radius: Math.min(4, theme.radius)
                                                    color: srMouse.containsMouse ? win.borderColor : "transparent"

                                                    ColumnLayout {
                                                        anchors.fill: parent
                                                        anchors.margins: 8
                                                        spacing: 2

                                                        Label {
                                                            Layout.fillWidth: true
                                                            text: modelData.label || ""
                                                            font.pixelSize: 11
                                                            font.bold: true
                                                            color: theme.accent
                                                            elide: Text.ElideRight
                                                            visible: text.length > 0
                                                        }

                                                        Label {
                                                            Layout.fillWidth: true
                                                            Layout.fillHeight: true
                                                            text: modelData.excerpt || ""
                                                            font.pixelSize: 12
                                                            wrapMode: Text.Wrap
                                                            elide: Text.ElideRight
                                                            maximumLineCount: 2
                                                        }
                                                    }

                                                    MouseArea {
                                                        id: srMouse
                                                        anchors.fill: parent
                                                        hoverEnabled: true
                                                        onClicked: backend.goToTarget(modelData.cfi)
                                                    }
                                                }
                                            }
                                        }
                                    }
                                }
                            }

                            Rectangle {
                                anchors.top: parent.top
                                anchors.bottom: parent.bottom
                                anchors.right: parent.right
                                width: 1
                                color: win.borderColor
                            }
                        }

                        // Book canvas + subtle footer progress scrubber.
                        ColumnLayout {
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            spacing: 0

                            Item {
                                Layout.fillWidth: true
                                Layout.fillHeight: true

                                Loader {
                                    id: readerLoader
                                    anchors.fill: parent
                                    active: win.readerEverOpened && !backend.stubReader
                                    source: "qrc:/ReaderSurface.qml"
                                }

                                // Lightweight reader surface used by offscreen unit tests.
                                ColumnLayout {
                                    objectName: "stubReader"
                                    anchors.centerIn: parent
                                    width: Math.min(540, parent.width - 64)
                                    spacing: 12
                                    visible: backend.stubReader && backend.hasBook

                                    Label {
                                        objectName: "stubBookTitle"
                                        Layout.fillWidth: true
                                        horizontalAlignment: Text.AlignHCenter
                                        text: backend.bookTitle
                                        font.pixelSize: backend.fontSize + 6
                                        font.bold: true
                                        wrapMode: Text.Wrap
                                    }

                                    Label {
                                        Layout.fillWidth: true
                                        horizontalAlignment: Text.AlignHCenter
                                        text: backend.bookAuthor
                                        color: win.mutedColor
                                        visible: text.length > 0
                                    }
                                }

                                BusyIndicator {
                                    anchors.centerIn: parent
                                    running: backend.loading
                                    visible: backend.loading
                                }
                            }

                            // Quiet bottom progress bar.
                            Rectangle {
                                Layout.fillWidth: true
                                Layout.preferredHeight: 38
                                color: theme.background

                                Rectangle {
                                    anchors.left: parent.left
                                    anchors.right: parent.right
                                    anchors.top: parent.top
                                    height: 1
                                    color: win.borderColor
                                }

                                RowLayout {
                                    anchors.fill: parent
                                    anchors.leftMargin: 16
                                    anchors.rightMargin: 16
                                    spacing: 12

                                    Label {
                                        text: backend.locationLabel
                                        font.pixelSize: 12
                                        color: win.mutedColor
                                        visible: text.length > 0
                                    }

                                    Slider {
                                        id: progressSlider
                                        objectName: "progressSlider"
                                        Layout.fillWidth: true
                                        from: 0.0
                                        to: 1.0
                                        value: backend.progress
                                        focusPolicy: Qt.NoFocus
                                        onMoved: backend.goToFraction(value)
                                    }

                                    Label {
                                        objectName: "progressPercent"
                                        text: (Math.round(backend.progress * 100)).toLocaleString(Qt.locale(), 'f', 0) + "%"
                                        font.pixelSize: 12
                                        color: win.mutedColor
                                        visible: translator.language.length > 0
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    // Typography and layout controls popover (A).
    Popup {
        id: typographyPopup
        objectName: "typographyPopup"
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        padding: 20
        background: Rectangle {
            color: theme.background
            border.color: win.borderColor
            radius: theme.radius
        }

        ColumnLayout {
            implicitWidth: 300
            spacing: 14
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Label {
                text: qsTr("Reading appearance")
                font.pixelSize: 15
                font.bold: true
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 8

                Label {
                    Layout.fillWidth: true
                    text: qsTr("Font size")
                    color: win.mutedColor
                }

                Button {
                    text: "−"
                    focusPolicy: Qt.NoFocus
                    Material.roundedScale: Math.min(4, theme.radius)
                    onClicked: backend.decreaseFontSize()
                }

                Label {
                    objectName: "fontSizeLabel"
                    Layout.preferredWidth: 44
                    horizontalAlignment: Text.AlignHCenter
                    text: backend.fontSize + "px"
                }

                Button {
                    text: "+"
                    focusPolicy: Qt.NoFocus
                    Material.roundedScale: Math.min(4, theme.radius)
                    onClicked: backend.increaseFontSize()
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 8

                Label {
                    Layout.fillWidth: true
                    text: qsTr("Line spacing")
                    color: win.mutedColor
                }

                Button {
                    text: "−"
                    focusPolicy: Qt.NoFocus
                    Material.roundedScale: Math.min(4, theme.radius)
                    onClicked: backend.decreaseLineHeight()
                }

                Label {
                    Layout.preferredWidth: 44
                    horizontalAlignment: Text.AlignHCenter
                    text: backend.lineHeight.toLocaleString(Qt.locale(), 'f', 2)
                    visible: translator.language.length > 0
                }

                Button {
                    text: "+"
                    focusPolicy: Qt.NoFocus
                    Material.roundedScale: Math.min(4, theme.radius)
                    onClicked: backend.increaseLineHeight()
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 6

                Repeater {
                    model: [
                        { id: "serif", label: qsTr("Serif") },
                        { id: "sans", label: qsTr("Sans") },
                        { id: "mono", label: qsTr("Mono") }
                    ]
                    delegate: Button {
                        required property var modelData
                        Layout.fillWidth: true
                        text: modelData.label
                        highlighted: backend.fontFamily === modelData.id
                        focusPolicy: Qt.NoFocus
                        Material.roundedScale: Math.min(4, theme.radius)
                        onClicked: backend.setFontFamily(modelData.id)
                        contentItem: Label {
                            text: modelData.label
                            color: backend.fontFamily === modelData.id ? theme.accentForeground : theme.foreground
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                        }
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 6

                Button {
                    Layout.fillWidth: true
                    text: qsTr("Paginated")
                    highlighted: backend.paginated
                    focusPolicy: Qt.NoFocus
                    Material.roundedScale: Math.min(4, theme.radius)
                    onClicked: backend.paginated = true
                    contentItem: Label {
                        text: qsTr("Paginated")
                        color: backend.paginated ? theme.accentForeground : theme.foreground
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                }

                Button {
                    Layout.fillWidth: true
                    text: qsTr("Scrolled")
                    highlighted: !backend.paginated
                    focusPolicy: Qt.NoFocus
                    Material.roundedScale: Math.min(4, theme.radius)
                    onClicked: backend.paginated = false
                    contentItem: Label {
                        text: qsTr("Scrolled")
                        color: !backend.paginated ? theme.accentForeground : theme.foreground
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                }
            }

            Switch {
                Layout.fillWidth: true
                text: qsTr("Justify text")
                checked: backend.justify
                focusPolicy: Qt.NoFocus
                onToggled: backend.justify = checked
            }
        }
    }

    // Keyboard shortcuts overlay (?).
    Popup {
        id: help
        objectName: "help"
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        padding: 24
        background: Rectangle {
            color: theme.background
            border.color: win.borderColor
            radius: theme.radius
        }

        ColumnLayout {
            spacing: 8
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Repeater {
                model: [
                    { keys: "O", action: qsTr("Open a book") },
                    { keys: "Space / →", action: qsTr("Next page") },
                    { keys: "← / Shift+Space", action: qsTr("Previous page") },
                    { keys: "T", action: qsTr("Show or hide contents") },
                    { keys: "/", action: qsTr("Search in book") },
                    { keys: "B", action: qsTr("Bookmark current page") },
                    { keys: "A", action: qsTr("Reading appearance") },
                    { keys: "+ / - / 0", action: qsTr("Adjust or reset font size") },
                    { keys: "F", action: qsTr("Switch font family") },
                    { keys: "M", action: qsTr("Toggle paginated or scrolled view") },
                    { keys: "[ / ]", action: qsTr("Jump back or forward") },
                    { keys: "Esc", action: qsTr("Close panel or return to library") },
                    { keys: "?", action: qsTr("Show or hide the shortcuts") },
                    { keys: "Q", action: qsTr("Quit") }
                ]
                delegate: RowLayout {
                    required property var modelData
                    spacing: 24

                    Label {
                        Layout.preferredWidth: 120
                        text: modelData.keys
                        color: theme.accent
                        font.bold: true
                    }
                    Label { text: modelData.action }
                }
            }
        }
    }
}
