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

    FontLoader {
        id: dyslexicFont
        source: "qrc:/web/fonts/opendyslexic-regular.ttf"
    }
    // Keep WebEngine uninitialized until a book is opened so launching without
    // a file is instant; once loaded, keep it warm across books.
    property bool readerEverOpened: false
    property bool sidebarOpen: false
    // 0 = Contents, 1 = Bookmarks, 2 = Highlights, 3 = Search
    property int sidebarTab: 0
    property string lastBookPath: ""
    readonly property bool typing: searchField.activeFocus || highlightSearchField.activeFocus || noteField.activeFocus

    property bool hasSelection: false
    property string selectionCfi: ""
    property string selectionText: ""
    property string selectionChapter: ""
    property real selectionProgress: 0
    property real selectionX: 0
    property real selectionY: 0
    property real selectionWidth: 0
    property real selectionHeight: 0

    readonly property var highlightColors: [
        { id: "yellow", hex: "#f5c542", label: qsTr("Yellow") },
        { id: "green", hex: "#4caf7d", label: qsTr("Green") },
        { id: "blue", hex: "#5b9bd5", label: qsTr("Blue") },
        { id: "pink", hex: "#e06c9f", label: qsTr("Pink") }
    ]

    function highlightHex(colorId) {
        for (let i = 0; i < highlightColors.length; ++i) {
            if (highlightColors[i].id === colorId)
                return highlightColors[i].hex
        }
        return "#f5c542"
    }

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
        win.sidebarTab = 3
        win.sidebarOpen = true
        searchField.forceActiveFocus()
        searchField.selectAll()
    }

    function toggleHighlights() {
        if (!backend.hasBook)
            return
        if (win.sidebarOpen && win.sidebarTab === 2) {
            win.sidebarOpen = false
        } else {
            win.sidebarTab = 2
            win.sidebarOpen = true
        }
    }

    function openNoteEditor(cfi, anchorX, anchorY, anchorW, anchorH) {
        const hl = backend.highlightByCfi(cfi)
        if (!hl || !hl.cfi)
            return
        notePopover.deleting = false
        notePopover.highlightCfi = hl.cfi
        notePopover.highlightText = hl.text || ""
        notePopover.highlightColor = hl.color || "yellow"
        noteField.text = hl.note || ""

        const popW = 324
        const popH = Math.max(210, notePopover.implicitHeight)
        if (anchorX >= 0 && anchorY >= 0) {
            notePopover.x = Math.max(12, Math.min(bookCanvas.width - popW - 12,
                                                  Math.round(anchorX + anchorW / 2 - popW / 2)))
            const below = Math.round(anchorY + anchorH + 10)
            const above = Math.round(anchorY - popH - 10)
            notePopover.y = (below + popH <= bookCanvas.height - 12)
                            ? below
                            : Math.max(12, Math.min(bookCanvas.height - popH - 12, above))
        } else {
            notePopover.x = Math.max(12, Math.round((bookCanvas.width - popW) / 2))
            notePopover.y = Math.min(48, Math.max(12, Math.round((bookCanvas.height - popH) / 3)))
        }
        notePopover.open()
        noteField.forceActiveFocus()
        noteField.cursorPosition = noteField.length
    }

    function handleEscape() {
        if (help.opened)
            help.close()
        else if (notePopover.opened)
            notePopover.close()
        else if (typographyPopup.opened)
            typographyPopup.close()
        else if (win.hasSelection) {
            win.hasSelection = false
            backend.clearReaderSelection()
        } else if (win.sidebarOpen)
            win.sidebarOpen = false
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
        else if (lower === "n") win.toggleHighlights()
        else if (lower === "a") typographyPopup.opened ? typographyPopup.close() : typographyPopup.open()
        else if (lower === "f") backend.cycleFontFamily()
        else if (lower === "m") backend.togglePaginated()
        else if (lower === "c" && backend.paginated) backend.togglePageColumns()
        else if (lower === "q") Qt.quit()
    }

    Component.onCompleted: ensureReaderLoaded()

    Connections {
        target: backend
        function onBookChanged() {
            win.ensureReaderLoaded()
            if (backend.bookPath !== win.lastBookPath) {
                win.lastBookPath = backend.bookPath
                highlightSearchField.text = ""
            }
        }
        function onShortcutFromReader(key, ctrl, shift) {
            win.handleForwardedKey(key, ctrl, shift)
        }
        function onTextSelected(cfi, text, chapter, progress, x, y, width, height) {
            win.selectionCfi = cfi
            win.selectionText = text
            win.selectionChapter = chapter
            win.selectionProgress = progress
            win.selectionX = x
            win.selectionY = y
            win.selectionWidth = width
            win.selectionHeight = height
            win.hasSelection = true
        }
        function onSelectionCleared() {
            win.hasSelection = false
        }
        function onHighlightActivated(cfi, x, y, width, height) {
            win.hasSelection = false
            win.openNoteEditor(cfi, x, y, width, height)
        }
    }

    // Global & reader shortcuts (disabled while typing in search).
    Shortcut { sequence: "?"; enabled: !win.typing; onActivated: help.opened ? help.close() : help.open() }
    Shortcut { sequence: "Q"; enabled: !win.typing; onActivated: Qt.quit() }
    Shortcut { sequence: "Ctrl+Q"; onActivated: Qt.quit() }
    Shortcut { sequence: "Ctrl+O"; onActivated: backend.pickBook() }
    Shortcut { sequence: "Escape"; enabled: !win.typing; onActivated: win.handleEscape() }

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
    Shortcut { sequence: "N"; enabled: !win.typing && backend.hasBook; onActivated: win.toggleHighlights() }
    Shortcut { sequence: "A"; enabled: !win.typing && backend.hasBook; onActivated: typographyPopup.opened ? typographyPopup.close() : typographyPopup.open() }
    Shortcut { sequence: "+"; enabled: !win.typing && backend.hasBook; onActivated: backend.increaseFontSize() }
    Shortcut { sequence: "="; enabled: !win.typing && backend.hasBook; onActivated: backend.increaseFontSize() }
    Shortcut { sequence: "-"; enabled: !win.typing && backend.hasBook; onActivated: backend.decreaseFontSize() }
    Shortcut { sequence: "0"; enabled: !win.typing && backend.hasBook; onActivated: backend.resetFontSize() }
    Shortcut { sequence: "Ctrl++"; enabled: backend.hasBook; onActivated: backend.increaseFontSize() }
    Shortcut { sequence: "Ctrl+="; enabled: backend.hasBook; onActivated: backend.increaseFontSize() }
    Shortcut { sequence: "Ctrl+-"; enabled: backend.hasBook; onActivated: backend.decreaseFontSize() }
    Shortcut { sequence: "Ctrl+0"; enabled: backend.hasBook; onActivated: backend.resetFontSize() }
    Shortcut { sequence: "F"; enabled: !win.typing && backend.hasBook; onActivated: backend.cycleFontFamily() }
    Shortcut { sequence: "M"; enabled: !win.typing && backend.hasBook; onActivated: backend.togglePaginated() }
    Shortcut { sequence: "C"; enabled: !win.typing && backend.hasBook && backend.paginated; onActivated: backend.togglePageColumns() }

    // Right-to-left languages mirror the window; the Translator sets the
    // application's layout direction.
    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true

        ColumnLayout {
            anchors.fill: parent
            spacing: 0

            // Top bar: quiet reading chrome.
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
                        id: tocButton
                        objectName: "tocButton"
                        visible: backend.hasBook
                        display: AbstractButton.IconOnly
                        icon.source: "qrc:/icons/contents.svg"
                        icon.width: 18
                        icon.height: 18
                        icon.color: win.sidebarOpen ? theme.accent : theme.foreground
                        focusPolicy: Qt.NoFocus
                        Material.roundedScale: Math.min(4, theme.radius)
                        ToolTip.visible: hovered
                        ToolTip.delay: 400
                        ToolTip.text: qsTr("Contents")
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
                        display: AbstractButton.IconOnly
                        icon.source: backend.bookmarked ? "qrc:/icons/bookmark-filled.svg" : "qrc:/icons/bookmark.svg"
                        icon.width: 18
                        icon.height: 18
                        icon.color: backend.bookmarked ? theme.accent : theme.foreground
                        focusPolicy: Qt.NoFocus
                        Material.roundedScale: Math.min(4, theme.radius)
                        ToolTip.visible: hovered
                        ToolTip.delay: 400
                        ToolTip.text: backend.bookmarked ? qsTr("Bookmarked") : qsTr("Bookmark")
                        onClicked: backend.toggleBookmark()
                    }

                    ToolButton {
                        id: highlightsButton
                        objectName: "highlightsButton"
                        visible: backend.hasBook
                        display: AbstractButton.IconOnly
                        icon.source: "qrc:/icons/highlights.svg"
                        icon.width: 18
                        icon.height: 18
                        icon.color: (win.sidebarOpen && win.sidebarTab === 2) ? theme.accent : theme.foreground
                        focusPolicy: Qt.NoFocus
                        Material.roundedScale: Math.min(4, theme.radius)
                        ToolTip.visible: hovered
                        ToolTip.delay: 400
                        ToolTip.text: qsTr("Highlights")
                        onClicked: win.toggleHighlights()
                    }

                    ToolButton {
                        id: searchButton
                        objectName: "searchButton"
                        visible: backend.hasBook
                        display: AbstractButton.IconOnly
                        icon.source: "qrc:/icons/search.svg"
                        icon.width: 18
                        icon.height: 18
                        icon.color: (win.sidebarOpen && win.sidebarTab === 3) ? theme.accent : theme.foreground
                        focusPolicy: Qt.NoFocus
                        Material.roundedScale: Math.min(4, theme.radius)
                        ToolTip.visible: hovered
                        ToolTip.delay: 400
                        ToolTip.text: qsTr("Search")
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

            // Main content area: 0 = Empty state, 1 = Reader.
            StackLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                currentIndex: backend.hasBook ? 1 : 0

                // Page 0: Empty state when launched without a file.
                Item {
                    id: emptyPage
                    objectName: "emptyPage"

                    ColumnLayout {
                        objectName: "emptyState"
                        anchors.centerIn: parent
                        width: Math.min(440, parent.width - 64)
                        spacing: 16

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
                            text: qsTr("Drop a book here")
                            font.pixelSize: 22
                            font.bold: true
                        }

                        Label {
                            Layout.fillWidth: true
                            horizontalAlignment: Text.AlignHCenter
                            wrapMode: Text.Wrap
                            text: qsTr("Drag an EPUB, MOBI, AZW3, FB2, or CBZ file onto this window, or press Ctrl+O.")
                            color: win.mutedColor
                        }

                        Button {
                            id: openButton
                            objectName: "openButton"
                            Layout.alignment: Qt.AlignHCenter
                            Layout.topMargin: 8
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
                    }
                }

                // Page 1: Active reader view + collapsible sidebar + bottom progress bar.
                Item {
                    id: readerPage
                    objectName: "readerPage"

                    RowLayout {
                        anchors.fill: parent
                        spacing: 0

                        // Collapsible left sidebar: Contents, Bookmarks, Highlights, Search.
                        Rectangle {
                            id: sidebar
                            objectName: "sidebar"
                            Layout.preferredWidth: win.sidebarOpen ? 320 : 0
                            Layout.fillHeight: true
                            visible: win.sidebarOpen
                            color: win.panelColor
                            clip: true

                            ColumnLayout {
                                anchors.fill: parent
                                anchors.margins: 12
                                spacing: 10

                                Rectangle {
                                    Layout.fillWidth: true
                                    Layout.preferredHeight: 34
                                    radius: Math.min(4, theme.radius)
                                    color: theme.background
                                    border.color: win.borderColor

                                    RowLayout {
                                        anchors.fill: parent
                                        anchors.margins: 3
                                        spacing: 2

                                        Repeater {
                                            model: [
                                                { icon: "qrc:/icons/contents.svg", label: qsTr("Contents") },
                                                { icon: "qrc:/icons/bookmark.svg", label: qsTr("Bookmarks") },
                                                { icon: "qrc:/icons/highlights.svg", label: qsTr("Highlights") },
                                                { icon: "qrc:/icons/search.svg", label: qsTr("Search") }
                                            ]
                                            delegate: ToolButton {
                                                id: sidebarTabBtn
                                                required property int index
                                                required property var modelData
                                                readonly property bool selected: win.sidebarTab === index
                                                objectName: "sidebarTab_" + index
                                                Layout.fillWidth: true
                                                Layout.preferredWidth: 1
                                                Layout.fillHeight: true
                                                padding: 0
                                                focusPolicy: Qt.NoFocus
                                                display: AbstractButton.IconOnly
                                                icon.source: modelData.icon
                                                icon.width: 16
                                                icon.height: 16
                                                icon.color: selected ? theme.accentForeground : theme.foreground
                                                ToolTip.visible: hovered
                                                ToolTip.delay: 400
                                                ToolTip.text: modelData.label
                                                onClicked: {
                                                    win.sidebarTab = index
                                                    if (index === 3)
                                                        searchField.forceActiveFocus()
                                                }
                                                background: Rectangle {
                                                    radius: Math.max(0, Math.min(3, theme.radius - 1))
                                                    color: sidebarTabBtn.selected ? theme.accent
                                                         : (sidebarTabBtn.hovered ? win.borderColor : "transparent")
                                                }
                                            }
                                        }
                                    }
                                }

                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 6

                                    Label {
                                        Layout.fillWidth: true
                                        text: win.sidebarTab === 0 ? qsTr("Contents")
                                            : win.sidebarTab === 1 ? qsTr("Bookmarks")
                                            : win.sidebarTab === 2 ? qsTr("Highlights")
                                            : qsTr("Search")
                                        font.pixelSize: 12
                                        font.bold: true
                                        color: theme.foreground
                                        opacity: 0.78
                                    }

                                    Label {
                                        visible: (win.sidebarTab === 1 && bookmarkList.count > 0)
                                                 || (win.sidebarTab === 2 && backend.highlights.length > 0)
                                        text: win.sidebarTab === 1
                                              ? String(bookmarkList.count)
                                              : (highlightSearchField.text.trim().length > 0
                                                 ? highlightList.count + " / " + backend.highlights.length
                                                 : String(backend.highlights.length))
                                        font.pixelSize: 11
                                        color: win.mutedColor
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

                                    // Tab 2: Highlights & Notes.
                                    Item {
                                        id: highlightsTab

                                        readonly property var filteredHighlights: {
                                            const all = backend.highlights || []
                                            const q = highlightSearchField.text.trim().toLowerCase()
                                            if (q.length === 0)
                                                return all
                                            const terms = q.split(/\s+/)
                                            const out = []
                                            for (let i = 0; i < all.length; ++i) {
                                                const hl = all[i]
                                                const hay = ((hl.text || "") + " " + (hl.note || "") + " " + (hl.chapter || "")).toLowerCase()
                                                let matched = true
                                                for (let j = 0; j < terms.length; ++j) {
                                                    if (hay.indexOf(terms[j]) < 0) {
                                                        matched = false
                                                        break
                                                    }
                                                }
                                                if (matched)
                                                    out.push(hl)
                                            }
                                            return out
                                        }

                                        ColumnLayout {
                                            anchors.fill: parent
                                            spacing: 8

                                            TextField {
                                                id: highlightSearchField
                                                objectName: "highlightSearchField"
                                                Layout.fillWidth: true
                                                Layout.preferredHeight: 34
                                                placeholderText: qsTr("Search highlights")
                                                placeholderTextColor: win.mutedColor
                                                color: theme.foreground
                                                font.pixelSize: 13
                                                verticalAlignment: TextInput.AlignVCenter
                                                topPadding: 0
                                                bottomPadding: 0
                                                leftPadding: 10
                                                rightPadding: text.length > 0 ? 30 : 10
                                                background: Rectangle {
                                                    radius: Math.min(4, theme.radius)
                                                    color: theme.background
                                                    border.color: highlightSearchField.activeFocus ? theme.accent : win.borderColor
                                                    border.width: 1
                                                }
                                                Keys.onEscapePressed: {
                                                    if (text.length > 0) {
                                                        text = ""
                                                    } else {
                                                        highlightSearchField.focus = false
                                                        win.sidebarOpen = false
                                                    }
                                                }

                                                AbstractButton {
                                                    id: clearHighlightSearchBtn
                                                    visible: highlightSearchField.text.length > 0
                                                    anchors.right: parent.right
                                                    anchors.rightMargin: 6
                                                    anchors.verticalCenter: parent.verticalCenter
                                                    width: 22
                                                    height: 22
                                                    focusPolicy: Qt.NoFocus
                                                    onClicked: highlightSearchField.text = ""
                                                    background: Rectangle {
                                                        radius: 11
                                                        color: clearHighlightSearchBtn.hovered ? win.borderColor : "transparent"
                                                    }
                                                    contentItem: Label {
                                                        text: "×"
                                                        font.pixelSize: 15
                                                        color: win.mutedColor
                                                        horizontalAlignment: Text.AlignHCenter
                                                        verticalAlignment: Text.AlignVCenter
                                                    }
                                                }
                                            }

                                            Item {
                                                Layout.fillWidth: true
                                                Layout.fillHeight: true

                                                ListView {
                                                    id: highlightList
                                                    objectName: "highlightList"
                                                    anchors.fill: parent
                                                    clip: true
                                                    spacing: 8
                                                    model: highlightsTab.filteredHighlights
                                                    delegate: Rectangle {
                                                id: hlCard
                                                required property var modelData
                                                readonly property color swatchColor: win.highlightHex(modelData.color || "yellow")
                                                readonly property bool hasNote: (modelData.note || "").length > 0
                                                width: ListView.view.width
                                                implicitHeight: hlCol.implicitHeight + 18
                                                height: implicitHeight
                                                radius: Math.min(4, theme.radius)
                                                color: hlMouse.containsMouse ? win.borderColor : theme.background
                                                border.color: win.borderColor
                                                border.width: 1

                                                // Left color bar matching the highlight swatch.
                                                Rectangle {
                                                    anchors.left: parent.left
                                                    anchors.top: parent.top
                                                    anchors.bottom: parent.bottom
                                                    anchors.margins: 1
                                                    width: 3
                                                    radius: 2
                                                    color: hlCard.swatchColor
                                                }

                                                MouseArea {
                                                    id: hlMouse
                                                    anchors.fill: parent
                                                    hoverEnabled: true
                                                    cursorShape: Qt.PointingHandCursor
                                                    onClicked: backend.goToTarget(hlCard.modelData.cfi)
                                                }

                                                ColumnLayout {
                                                    id: hlCol
                                                    anchors.left: parent.left
                                                    anchors.right: parent.right
                                                    anchors.top: parent.top
                                                    anchors.leftMargin: 12
                                                    anchors.rightMargin: 8
                                                    anchors.topMargin: 8
                                                    spacing: 6

                                                    RowLayout {
                                                        Layout.fillWidth: true
                                                        spacing: 4

                                                        Label {
                                                            Layout.fillWidth: true
                                                            text: hlCard.modelData.chapter || ""
                                                            font.pixelSize: 11
                                                            color: win.mutedColor
                                                            elide: Text.ElideRight
                                                        }

                                                        Label {
                                                            text: Math.round((hlCard.modelData.progress || 0) * 100) + "%"
                                                            font.pixelSize: 10
                                                            color: win.mutedColor
                                                        }

                                                        ToolButton {
                                                            id: hlEditBtn
                                                            Layout.preferredWidth: 22
                                                            Layout.preferredHeight: 22
                                                            padding: 0
                                                            focusPolicy: Qt.NoFocus
                                                            display: AbstractButton.IconOnly
                                                            icon.source: "qrc:/icons/highlights.svg"
                                                            icon.width: 13
                                                            icon.height: 13
                                                            icon.color: hovered ? theme.accent : win.mutedColor
                                                            ToolTip.visible: hovered
                                                            ToolTip.delay: 400
                                                            ToolTip.text: hlCard.hasNote ? qsTr("Edit note") : qsTr("Add note")
                                                            onClicked: {
                                                                backend.goToTarget(hlCard.modelData.cfi)
                                                                win.openNoteEditor(hlCard.modelData.cfi, -1, -1, 0, 0)
                                                            }
                                                            background: Rectangle {
                                                                radius: 3
                                                                color: hlEditBtn.hovered ? win.panelColor : "transparent"
                                                            }
                                                        }

                                                        ToolButton {
                                                            id: hlDelBtn
                                                            Layout.preferredWidth: 22
                                                            Layout.preferredHeight: 22
                                                            padding: 0
                                                            focusPolicy: Qt.NoFocus
                                                            display: AbstractButton.IconOnly
                                                            icon.source: "qrc:/icons/trash.svg"
                                                            icon.width: 13
                                                            icon.height: 13
                                                            icon.color: hovered ? (theme.colors.red || "#e06c75") : win.mutedColor
                                                            ToolTip.visible: hovered
                                                            ToolTip.delay: 400
                                                            ToolTip.text: qsTr("Delete highlight")
                                                            onClicked: backend.removeHighlight(hlCard.modelData.cfi)
                                                            background: Rectangle {
                                                                radius: 3
                                                                color: hlDelBtn.hovered ? win.panelColor : "transparent"
                                                            }
                                                        }
                                                    }

                                                    Label {
                                                        Layout.fillWidth: true
                                                        text: hlCard.modelData.text || ""
                                                        font.pixelSize: 12
                                                        color: theme.foreground
                                                        wrapMode: Text.Wrap
                                                        maximumLineCount: 3
                                                        elide: Text.ElideRight
                                                    }

                                                    Rectangle {
                                                        Layout.fillWidth: true
                                                        visible: hlCard.hasNote
                                                        implicitHeight: hlNoteLabel.implicitHeight + 10
                                                        radius: Math.max(2, Math.min(4, theme.radius - 1))
                                                        color: win.panelColor

                                                        Label {
                                                            id: hlNoteLabel
                                                            anchors.left: parent.left
                                                            anchors.right: parent.right
                                                            anchors.verticalCenter: parent.verticalCenter
                                                            anchors.margins: 6
                                                            text: hlCard.modelData.note || ""
                                                            font.pixelSize: 12
                                                            color: theme.foreground
                                                            opacity: 0.88
                                                            wrapMode: Text.Wrap
                                                            maximumLineCount: 4
                                                            elide: Text.ElideRight
                                                        }
                                                    }
                                                }
                                            }
                                        }

                                                Label {
                                                    anchors.centerIn: parent
                                                    visible: highlightList.count === 0
                                                    text: backend.highlights.length === 0
                                                          ? qsTr("Select text in the book to highlight or add a note")
                                                          : qsTr("No matching highlights")
                                                    color: win.mutedColor
                                                    wrapMode: Text.Wrap
                                                    width: parent.width - 24
                                                    horizontalAlignment: Text.AlignHCenter
                                                }
                                            }
                                        }
                                    }

                                    // Tab 3: Search.
                                    Item {
                                        ColumnLayout {
                                            anchors.fill: parent
                                            spacing: 8

                                            TextField {
                                                id: searchField
                                                objectName: "searchField"
                                                Layout.fillWidth: true
                                                Layout.preferredHeight: 34
                                                placeholderText: qsTr("Search in book")
                                                placeholderTextColor: win.mutedColor
                                                color: theme.foreground
                                                font.pixelSize: 13
                                                verticalAlignment: TextInput.AlignVCenter
                                                topPadding: 0
                                                bottomPadding: 0
                                                leftPadding: 10
                                                rightPadding: 10
                                                background: Rectangle {
                                                    radius: Math.min(4, theme.radius)
                                                    color: theme.background
                                                    border.color: searchField.activeFocus ? theme.accent : win.borderColor
                                                    border.width: 1
                                                }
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
                                id: bookCanvas
                                Layout.fillWidth: true
                                Layout.fillHeight: true

                                readonly property bool twoPageSpread: backend.paginated
                                                                      && backend.pageColumns === 2
                                                                      && width > height

                                Loader {
                                    id: readerLoader
                                    anchors.fill: parent
                                    active: win.readerEverOpened && !backend.stubReader
                                    source: "qrc:/ReaderSurface.qml"
                                }

                                // On-page bookmark ribbon: hangs down the center gutter
                                // in two-page mode, or along the outer edge in single-page mode.
                                Canvas {
                                    id: pageBookmarkRibbon
                                    objectName: "pageBookmarkRibbon"
                                    z: 5
                                    width: 18
                                    height: 44
                                    y: 0
                                    x: bookCanvas.twoPageSpread
                                       ? Math.round((bookCanvas.width - width) / 2)
                                       : (win.rightToLeft ? 32 : Math.max(0, bookCanvas.width - width - 32))
                                    visible: backend.hasBook && backend.bookmarked && backend.currentCfi !== "omaread:cover"

                                    readonly property color ribbonColor: theme.accent
                                    onRibbonColorChanged: requestPaint()
                                    onVisibleChanged: if (visible) requestPaint()

                                    onPaint: {
                                        const ctx = getContext("2d")
                                        ctx.clearRect(0, 0, width, height)
                                        ctx.fillStyle = ribbonColor.toString()
                                        ctx.beginPath()
                                        ctx.moveTo(0, 0)
                                        ctx.lineTo(width, 0)
                                        ctx.lineTo(width, height)
                                        ctx.lineTo(width / 2, height - 10)
                                        ctx.lineTo(0, height)
                                        ctx.closePath()
                                        ctx.fill()

                                        // Subtle fold shadow at the top edge where it meets the bar.
                                        const grad = ctx.createLinearGradient(0, 0, 0, 8)
                                        grad.addColorStop(0, "rgba(0, 0, 0, 0.28)")
                                        grad.addColorStop(1, "rgba(0, 0, 0, 0)")
                                        ctx.fillStyle = grad
                                        ctx.fillRect(0, 0, width, 8)
                                    }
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

                                // Floating selection bar: 1-click highlight colors, Note, Copy.
                                Rectangle {
                                    id: selectionPopover
                                    objectName: "selectionPopover"
                                    z: 20
                                    visible: backend.hasBook && win.hasSelection && !notePopover.opened
                                    width: selectionRow.implicitWidth + 16
                                    height: 38
                                    radius: Math.min(8, Math.max(4, theme.radius))
                                    color: theme.background
                                    border.color: win.borderColor
                                    border.width: 1
                                    x: Math.max(12, Math.min(bookCanvas.width - width - 12,
                                                             Math.round(win.selectionX + win.selectionWidth / 2 - width / 2)))
                                    y: {
                                        const above = Math.round(win.selectionY - height - 10)
                                        if (above >= 12)
                                            return above
                                        return Math.max(12, Math.min(bookCanvas.height - height - 12,
                                                                     Math.round(win.selectionY + win.selectionHeight + 10)))
                                    }

                                    RowLayout {
                                        id: selectionRow
                                        anchors.centerIn: parent
                                        spacing: 4

                                        Repeater {
                                            model: win.highlightColors
                                            delegate: AbstractButton {
                                                id: swatchBtn
                                                required property var modelData
                                                objectName: "highlightSwatch_" + modelData.id
                                                Layout.preferredWidth: 26
                                                Layout.preferredHeight: 26
                                                focusPolicy: Qt.NoFocus
                                                ToolTip.visible: hovered
                                                ToolTip.delay: 400
                                                ToolTip.text: modelData.label
                                                onClicked: {
                                                    win.hasSelection = false
                                                    backend.addHighlight(win.selectionCfi, win.selectionText,
                                                                         modelData.id, "",
                                                                         win.selectionChapter, win.selectionProgress)
                                                }
                                                background: Rectangle {
                                                    radius: 13
                                                    color: swatchBtn.hovered ? win.borderColor : "transparent"
                                                }
                                                contentItem: Item {
                                                    Rectangle {
                                                        anchors.centerIn: parent
                                                        width: 16
                                                        height: 16
                                                        radius: 8
                                                        color: swatchBtn.modelData.hex
                                                        border.color: Qt.alpha(theme.foreground, 0.22)
                                                        border.width: 1
                                                    }
                                                }
                                            }
                                        }

                                        Rectangle {
                                            Layout.preferredWidth: 1
                                            Layout.preferredHeight: 18
                                            Layout.leftMargin: 2
                                            Layout.rightMargin: 2
                                            color: win.borderColor
                                        }

                                        ToolButton {
                                            id: selectionNoteBtn
                                            objectName: "selectionNoteButton"
                                            Layout.preferredHeight: 26
                                            padding: 0
                                            leftPadding: 8
                                            rightPadding: 8
                                            spacing: 5
                                            focusPolicy: Qt.NoFocus
                                            display: AbstractButton.TextBesideIcon
                                            icon.source: "qrc:/icons/highlights.svg"
                                            icon.width: 13
                                            icon.height: 13
                                            icon.color: theme.foreground
                                            text: qsTr("Note")
                                            font.pixelSize: 12
                                            Material.foreground: theme.foreground
                                            onClicked: {
                                                const sx = win.selectionX
                                                const sy = win.selectionY
                                                const sw = win.selectionWidth
                                                const sh = win.selectionHeight
                                                const cfi = backend.addHighlight(win.selectionCfi, win.selectionText,
                                                                                 backend.highlightColor, "",
                                                                                 win.selectionChapter, win.selectionProgress)
                                                win.hasSelection = false
                                                if (cfi.length > 0)
                                                    win.openNoteEditor(cfi, sx, sy, sw, sh)
                                            }
                                            background: Rectangle {
                                                radius: Math.max(2, Math.min(4, theme.radius - 1))
                                                color: selectionNoteBtn.hovered ? win.borderColor : "transparent"
                                            }
                                        }

                                        ToolButton {
                                            id: selectionCopyBtn
                                            objectName: "selectionCopyButton"
                                            Layout.preferredHeight: 26
                                            padding: 0
                                            leftPadding: 8
                                            rightPadding: 8
                                            spacing: 5
                                            focusPolicy: Qt.NoFocus
                                            display: AbstractButton.TextBesideIcon
                                            icon.source: "qrc:/icons/copy.svg"
                                            icon.width: 13
                                            icon.height: 13
                                            icon.color: theme.foreground
                                            text: qsTr("Copy")
                                            font.pixelSize: 12
                                            Material.foreground: theme.foreground
                                            onClicked: {
                                                backend.copyText(win.selectionText)
                                                win.hasSelection = false
                                                backend.clearReaderSelection()
                                            }
                                            background: Rectangle {
                                                radius: Math.max(2, Math.min(4, theme.radius - 1))
                                                color: selectionCopyBtn.hovered ? win.borderColor : "transparent"
                                            }
                                        }
                                    }
                                }

                                // Floating highlight & note editor popover.
                                Popup {
                                    id: notePopover
                                    objectName: "notePopover"
                                    property string highlightCfi: ""
                                    property string highlightText: ""
                                    property string highlightColor: "yellow"
                                    property bool deleting: false

                                    modal: false
                                    dim: false
                                    focus: true
                                    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
                                    padding: 14
                                    Material.theme: theme.light ? Material.Light : Material.Dark
                                    Material.accent: theme.accent
                                    Material.background: theme.background
                                    Material.foreground: theme.foreground
                                    background: Rectangle {
                                        color: theme.background
                                        border.color: win.borderColor
                                        border.width: 1
                                        radius: theme.radius
                                    }

                                    onAboutToHide: {
                                        if (!deleting && highlightCfi.length > 0)
                                            backend.updateHighlight(highlightCfi, highlightColor, noteField.text)
                                    }

                                    ColumnLayout {
                                        implicitWidth: 296
                                        spacing: 10
                                        LayoutMirroring.enabled: win.rightToLeft
                                        LayoutMirroring.childrenInherit: true

                                        // Color swatches + delete action.
                                        RowLayout {
                                            Layout.fillWidth: true
                                            spacing: 4

                                            Repeater {
                                                model: win.highlightColors
                                                delegate: AbstractButton {
                                                    id: editSwatchBtn
                                                    required property var modelData
                                                    readonly property bool selected: notePopover.highlightColor === modelData.id
                                                    objectName: "editSwatch_" + modelData.id
                                                    Layout.preferredWidth: 26
                                                    Layout.preferredHeight: 26
                                                    focusPolicy: Qt.NoFocus
                                                    ToolTip.visible: hovered
                                                    ToolTip.delay: 400
                                                    ToolTip.text: modelData.label
                                                    onClicked: {
                                                        notePopover.highlightColor = modelData.id
                                                        backend.updateHighlight(notePopover.highlightCfi,
                                                                                modelData.id, noteField.text)
                                                    }
                                                    background: Rectangle {
                                                        radius: 13
                                                        color: editSwatchBtn.hovered ? win.borderColor : "transparent"
                                                        border.color: editSwatchBtn.selected ? theme.foreground : "transparent"
                                                        border.width: editSwatchBtn.selected ? 1.5 : 0
                                                    }
                                                    contentItem: Item {
                                                        Rectangle {
                                                            anchors.centerIn: parent
                                                            width: 16
                                                            height: 16
                                                            radius: 8
                                                            color: editSwatchBtn.modelData.hex
                                                        }
                                                    }
                                                }
                                            }

                                            Item { Layout.fillWidth: true }

                                            ToolButton {
                                                id: deleteHighlightBtn
                                                objectName: "deleteHighlightButton"
                                                Layout.preferredWidth: 26
                                                Layout.preferredHeight: 26
                                                padding: 0
                                                focusPolicy: Qt.NoFocus
                                                display: AbstractButton.IconOnly
                                                icon.source: "qrc:/icons/trash.svg"
                                                icon.width: 15
                                                icon.height: 15
                                                icon.color: hovered ? (theme.colors.red || "#e06c75") : win.mutedColor
                                                ToolTip.visible: hovered
                                                ToolTip.delay: 400
                                                ToolTip.text: qsTr("Delete highlight")
                                                onClicked: {
                                                    notePopover.deleting = true
                                                    backend.removeHighlight(notePopover.highlightCfi)
                                                    notePopover.close()
                                                }
                                                background: Rectangle {
                                                    radius: Math.max(2, Math.min(4, theme.radius - 1))
                                                    color: deleteHighlightBtn.hovered ? win.borderColor : "transparent"
                                                }
                                            }
                                        }

                                        // Compact quote excerpt with matching color bar.
                                        Rectangle {
                                            Layout.fillWidth: true
                                            visible: notePopover.highlightText.length > 0
                                            implicitHeight: quotePreviewLabel.implicitHeight + 8
                                            color: "transparent"

                                            Rectangle {
                                                anchors.left: parent.left
                                                anchors.top: parent.top
                                                anchors.bottom: parent.bottom
                                                width: 3
                                                radius: 2
                                                color: win.highlightHex(notePopover.highlightColor)
                                            }

                                            Label {
                                                id: quotePreviewLabel
                                                anchors.left: parent.left
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                anchors.leftMargin: 10
                                                text: notePopover.highlightText
                                                font.pixelSize: 12
                                                color: win.mutedColor
                                                wrapMode: Text.Wrap
                                                maximumLineCount: 2
                                                elide: Text.ElideRight
                                            }
                                        }

                                        // Note text area.
                                        Rectangle {
                                            Layout.fillWidth: true
                                            Layout.preferredHeight: 92
                                            radius: Math.min(4, theme.radius)
                                            color: win.panelColor
                                            border.color: noteField.activeFocus ? theme.accent : win.borderColor
                                            border.width: 1

                                            ScrollView {
                                                anchors.fill: parent
                                                anchors.margins: 4
                                                clip: true

                                                TextArea {
                                                    id: noteField
                                                    objectName: "noteField"
                                                    placeholderText: qsTr("Add a note…")
                                                    placeholderTextColor: win.mutedColor
                                                    color: theme.foreground
                                                    font.pixelSize: 13
                                                    wrapMode: TextEdit.Wrap
                                                    background: null
                                                    padding: 4
                                                    Keys.onEscapePressed: notePopover.close()
                                                    Keys.onPressed: function(event) {
                                                        if ((event.modifiers & Qt.ControlModifier)
                                                            && (event.key === Qt.Key_Return || event.key === Qt.Key_Enter)) {
                                                            event.accepted = true
                                                            notePopover.close()
                                                        }
                                                    }
                                                }
                                            }
                                        }

                                        // Footer: Ctrl+Enter hint + Save button.
                                        RowLayout {
                                            Layout.fillWidth: true
                                            spacing: 8

                                            Label {
                                                Layout.fillWidth: true
                                                text: "Ctrl+Enter"
                                                font.pixelSize: 11
                                                color: win.mutedColor
                                            }

                                            AbstractButton {
                                                id: saveNoteBtn
                                                objectName: "saveNoteButton"
                                                Layout.preferredHeight: 28
                                                implicitWidth: saveNoteLabel.implicitWidth + 24
                                                focusPolicy: Qt.NoFocus
                                                onClicked: notePopover.close()
                                                background: Rectangle {
                                                    radius: Math.max(2, Math.min(4, theme.radius - 1))
                                                    color: theme.accent
                                                    opacity: saveNoteBtn.hovered ? 0.9 : 1.0
                                                }
                                                contentItem: Label {
                                                    id: saveNoteLabel
                                                    text: qsTr("Save")
                                                    font.pixelSize: 12
                                                    font.bold: true
                                                    color: theme.accentForeground
                                                    horizontalAlignment: Text.AlignHCenter
                                                    verticalAlignment: Text.AlignVCenter
                                                }
                                            }
                                        }
                                    }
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

    // Typography and layout popover (A), anchored below the Aa button so the
    // book remains un-dimmed and readable while tuning settings live.
    Popup {
        id: typographyPopup
        objectName: "typographyPopup"
        x: win.rightToLeft ? 16 : Math.max(16, win.width - width - 16)
        y: 54
        modal: false
        dim: false
        focus: true
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        padding: 16
        Material.theme: theme.light ? Material.Light : Material.Dark
        Material.accent: theme.accent
        Material.background: theme.background
        Material.foreground: theme.foreground
        background: Rectangle {
            color: theme.background
            border.color: win.borderColor
            border.width: 1
            radius: theme.radius
        }

        ColumnLayout {
            implicitWidth: 324
            spacing: 12
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            // Header + Font size stepper on one compact row.
            RowLayout {
                Layout.fillWidth: true
                spacing: 8

                Label {
                    Layout.fillWidth: true
                    text: qsTr("Reading appearance")
                    font.pixelSize: 13
                    font.bold: true
                    color: theme.foreground
                }

                Rectangle {
                    Layout.preferredHeight: 30
                    Layout.preferredWidth: 118
                    radius: Math.min(4, theme.radius)
                    color: win.panelColor
                    border.color: win.borderColor

                    RowLayout {
                        anchors.fill: parent
                        anchors.margins: 2
                        spacing: 0

                        AbstractButton {
                            id: decSizeBtn
                            Layout.fillWidth: true
                            Layout.preferredWidth: 1
                            Layout.fillHeight: true
                            focusPolicy: Qt.NoFocus
                            onClicked: backend.decreaseFontSize()
                            background: Rectangle {
                                radius: Math.max(0, Math.min(3, theme.radius - 1))
                                color: decSizeBtn.hovered ? win.borderColor : "transparent"
                            }
                            contentItem: Label {
                                text: "A−"
                                font.pixelSize: 11
                                font.bold: true
                                color: theme.foreground
                                horizontalAlignment: Text.AlignHCenter
                                verticalAlignment: Text.AlignVCenter
                            }
                        }

                        AbstractButton {
                            id: resetSizeBtn
                            Layout.preferredWidth: 38
                            Layout.fillHeight: true
                            focusPolicy: Qt.NoFocus
                            onClicked: backend.resetFontSize()
                            background: Rectangle {
                                radius: Math.max(0, Math.min(3, theme.radius - 1))
                                color: resetSizeBtn.hovered ? win.borderColor : "transparent"
                            }
                            contentItem: Label {
                                objectName: "fontSizeLabel"
                                text: backend.fontSize
                                font.pixelSize: 12
                                color: theme.foreground
                                opacity: 0.78
                                horizontalAlignment: Text.AlignHCenter
                                verticalAlignment: Text.AlignVCenter
                            }
                        }

                        AbstractButton {
                            id: incSizeBtn
                            Layout.fillWidth: true
                            Layout.preferredWidth: 1
                            Layout.fillHeight: true
                            focusPolicy: Qt.NoFocus
                            onClicked: backend.increaseFontSize()
                            background: Rectangle {
                                radius: Math.max(0, Math.min(3, theme.radius - 1))
                                color: incSizeBtn.hovered ? win.borderColor : "transparent"
                            }
                            contentItem: Label {
                                text: "A+"
                                font.pixelSize: 12
                                font.bold: true
                                color: theme.foreground
                                horizontalAlignment: Text.AlignHCenter
                                verticalAlignment: Text.AlignVCenter
                            }
                        }
                    }
                }
            }

            // Font family segmented bar.
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 5

                Label {
                    text: qsTr("Font")
                    font.pixelSize: 11
                    color: theme.foreground
                    opacity: 0.62
                }

                Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 34
                    radius: Math.min(4, theme.radius)
                    color: win.panelColor
                    border.color: win.borderColor

                    RowLayout {
                        anchors.fill: parent
                        anchors.margins: 3
                        spacing: 2

                        Repeater {
                            model: [
                                { id: "serif", label: qsTr("Serif"), family: backend.previewFontFamily("serif"), size: 13 },
                                { id: "sans", label: qsTr("Sans"), family: backend.previewFontFamily("sans"), size: 12 },
                                { id: "mono", label: qsTr("Mono"), family: backend.previewFontFamily("mono"), size: 12 },
                                { id: "dyslexic", label: qsTr("Dyslexic"), family: dyslexicFont.name, size: 11 }
                            ]
                            delegate: AbstractButton {
                                id: fontSeg
                                required property var modelData
                                readonly property bool selected: backend.fontFamily === modelData.id
                                objectName: "fontButton_" + modelData.id
                                Layout.fillWidth: true
                                Layout.preferredWidth: modelData.id === "dyslexic" ? 96 : 64
                                Layout.fillHeight: true
                                padding: 0
                                leftPadding: 4
                                rightPadding: 4
                                focusPolicy: Qt.NoFocus
                                onClicked: backend.fontFamily = modelData.id
                                background: Rectangle {
                                    radius: Math.max(0, Math.min(3, theme.radius - 1))
                                    color: fontSeg.selected ? theme.accent
                                         : (fontSeg.hovered ? win.borderColor : "transparent")
                                }
                                contentItem: Label {
                                    text: fontSeg.modelData.label
                                    font.family: fontSeg.modelData.family
                                    font.pixelSize: fontSeg.modelData.size
                                    color: fontSeg.selected ? theme.accentForeground : theme.foreground
                                    horizontalAlignment: Text.AlignHCenter
                                    verticalAlignment: Text.AlignVCenter
                                    elide: Text.ElideRight
                                }
                            }
                        }
                    }
                }
            }

            // Line spacing segmented bar.
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 5

                Label {
                    text: qsTr("Line spacing")
                    font.pixelSize: 11
                    color: theme.foreground
                    opacity: 0.62
                }

                Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 32
                    radius: Math.min(4, theme.radius)
                    color: win.panelColor
                    border.color: win.borderColor

                    RowLayout {
                        anchors.fill: parent
                        anchors.margins: 3
                        spacing: 2

                        Repeater {
                            model: [
                                { id: "tight", label: qsTr("Tight") },
                                { id: "normal", label: qsTr("Normal") },
                                { id: "wide", label: qsTr("Wide") }
                            ]
                            delegate: AbstractButton {
                                id: spacingSeg
                                required property var modelData
                                readonly property bool selected: backend.lineSpacing === modelData.id
                                Layout.fillWidth: true
                                Layout.preferredWidth: 1
                                Layout.fillHeight: true
                                padding: 0
                                leftPadding: 4
                                rightPadding: 4
                                focusPolicy: Qt.NoFocus
                                onClicked: backend.lineSpacing = modelData.id
                                background: Rectangle {
                                    radius: Math.max(0, Math.min(3, theme.radius - 1))
                                    color: spacingSeg.selected ? theme.accent
                                         : (spacingSeg.hovered ? win.borderColor : "transparent")
                                }
                                contentItem: Label {
                                    text: spacingSeg.modelData.label
                                    font.pixelSize: 12
                                    color: spacingSeg.selected ? theme.accentForeground : theme.foreground
                                    horizontalAlignment: Text.AlignHCenter
                                    verticalAlignment: Text.AlignVCenter
                                    elide: Text.ElideRight
                                }
                            }
                        }
                    }
                }
            }

            // Margins segmented bar.
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 5

                Label {
                    text: qsTr("Margins")
                    font.pixelSize: 11
                    color: theme.foreground
                    opacity: 0.62
                }

                Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 32
                    radius: Math.min(4, theme.radius)
                    color: win.panelColor
                    border.color: win.borderColor

                    RowLayout {
                        anchors.fill: parent
                        anchors.margins: 3
                        spacing: 2

                        Repeater {
                            model: [
                                { id: "narrow", label: qsTr("Narrow") },
                                { id: "normal", label: qsTr("Normal") },
                                { id: "wide", label: qsTr("Wide") }
                            ]
                            delegate: AbstractButton {
                                id: marginSeg
                                required property var modelData
                                readonly property bool selected: backend.margins === modelData.id
                                Layout.fillWidth: true
                                Layout.preferredWidth: 1
                                Layout.fillHeight: true
                                padding: 0
                                leftPadding: 4
                                rightPadding: 4
                                focusPolicy: Qt.NoFocus
                                onClicked: backend.margins = modelData.id
                                background: Rectangle {
                                    radius: Math.max(0, Math.min(3, theme.radius - 1))
                                    color: marginSeg.selected ? theme.accent
                                         : (marginSeg.hovered ? win.borderColor : "transparent")
                                }
                                contentItem: Label {
                                    text: marginSeg.modelData.label
                                    font.pixelSize: 12
                                    color: marginSeg.selected ? theme.accentForeground : theme.foreground
                                    horizontalAlignment: Text.AlignHCenter
                                    verticalAlignment: Text.AlignVCenter
                                    elide: Text.ElideRight
                                }
                            }
                        }
                    }
                }
            }

            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 1
                color: win.borderColor
            }

            // Unified Layout segmented bar: 1 page | 2 pages | Scrolled.
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 5

                Label {
                    text: qsTr("Layout")
                    font.pixelSize: 11
                    color: theme.foreground
                    opacity: 0.62
                }

                Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 32
                    radius: Math.min(4, theme.radius)
                    color: win.panelColor
                    border.color: win.borderColor

                    RowLayout {
                        anchors.fill: parent
                        anchors.margins: 3
                        spacing: 2

                        AbstractButton {
                            id: onePageSeg
                            objectName: "onePageButton"
                            readonly property bool selected: backend.paginated && backend.pageColumns === 1
                            Layout.fillWidth: true
                            Layout.preferredWidth: 1
                            Layout.fillHeight: true
                            focusPolicy: Qt.NoFocus
                            onClicked: { backend.paginated = true; backend.pageColumns = 1 }
                            background: Rectangle {
                                radius: Math.max(0, Math.min(3, theme.radius - 1))
                                color: onePageSeg.selected ? theme.accent
                                     : (onePageSeg.hovered ? win.borderColor : "transparent")
                            }
                            contentItem: Label {
                                text: qsTr("1 page")
                                font.pixelSize: 12
                                color: onePageSeg.selected ? theme.accentForeground : theme.foreground
                                horizontalAlignment: Text.AlignHCenter
                                verticalAlignment: Text.AlignVCenter
                                elide: Text.ElideRight
                            }
                        }

                        AbstractButton {
                            id: twoPagesSeg
                            objectName: "twoPagesButton"
                            readonly property bool selected: backend.paginated && backend.pageColumns === 2
                            Layout.fillWidth: true
                            Layout.preferredWidth: 1
                            Layout.fillHeight: true
                            focusPolicy: Qt.NoFocus
                            onClicked: { backend.paginated = true; backend.pageColumns = 2 }
                            background: Rectangle {
                                radius: Math.max(0, Math.min(3, theme.radius - 1))
                                color: twoPagesSeg.selected ? theme.accent
                                     : (twoPagesSeg.hovered ? win.borderColor : "transparent")
                            }
                            contentItem: Label {
                                text: qsTr("2 pages")
                                font.pixelSize: 12
                                color: twoPagesSeg.selected ? theme.accentForeground : theme.foreground
                                horizontalAlignment: Text.AlignHCenter
                                verticalAlignment: Text.AlignVCenter
                                elide: Text.ElideRight
                            }
                        }

                        AbstractButton {
                            id: scrolledSeg
                            objectName: "scrolledButton"
                            readonly property bool selected: !backend.paginated
                            Layout.fillWidth: true
                            Layout.preferredWidth: 1
                            Layout.fillHeight: true
                            focusPolicy: Qt.NoFocus
                            onClicked: backend.paginated = false
                            background: Rectangle {
                                radius: Math.max(0, Math.min(3, theme.radius - 1))
                                color: scrolledSeg.selected ? theme.accent
                                     : (scrolledSeg.hovered ? win.borderColor : "transparent")
                            }
                            contentItem: Label {
                                text: qsTr("Scrolled")
                                font.pixelSize: 12
                                color: scrolledSeg.selected ? theme.accentForeground : theme.foreground
                                horizontalAlignment: Text.AlignHCenter
                                verticalAlignment: Text.AlignVCenter
                                elide: Text.ElideRight
                            }
                        }
                    }
                }
            }

            // Page transition segmented bar (paginated mode only).
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 5
                visible: backend.paginated

                Label {
                    text: qsTr("Page transition")
                    font.pixelSize: 11
                    color: theme.foreground
                    opacity: 0.62
                }

                Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 32
                    radius: Math.min(4, theme.radius)
                    color: win.panelColor
                    border.color: win.borderColor

                    RowLayout {
                        anchors.fill: parent
                        anchors.margins: 3
                        spacing: 2

                        Repeater {
                            model: [
                                { id: "none", label: qsTr("None") },
                                { id: "fade", label: qsTr("Fade") },
                                { id: "swipe", label: qsTr("Swipe") },
                                { id: "curl", label: qsTr("Curl") }
                            ]
                            delegate: AbstractButton {
                                id: transSeg
                                required property var modelData
                                readonly property bool selected: backend.pageTransition === modelData.id
                                Layout.fillWidth: true
                                Layout.preferredWidth: 1
                                Layout.fillHeight: true
                                padding: 0
                                leftPadding: 4
                                rightPadding: 4
                                focusPolicy: Qt.NoFocus
                                onClicked: backend.pageTransition = modelData.id
                                background: Rectangle {
                                    radius: Math.max(0, Math.min(3, theme.radius - 1))
                                    color: transSeg.selected ? theme.accent
                                         : (transSeg.hovered ? win.borderColor : "transparent")
                                }
                                contentItem: Label {
                                    text: transSeg.modelData.label
                                    font.pixelSize: 12
                                    color: transSeg.selected ? theme.accentForeground : theme.foreground
                                    horizontalAlignment: Text.AlignHCenter
                                    verticalAlignment: Text.AlignVCenter
                                    elide: Text.ElideRight
                                }
                            }
                        }
                    }
                }
            }

            // Compact Justify text row with clean toggle pill.
            RowLayout {
                Layout.fillWidth: true
                Layout.topMargin: 2
                spacing: 8

                Label {
                    Layout.fillWidth: true
                    text: qsTr("Justify text")
                    font.pixelSize: 12
                    color: theme.foreground
                }

                Rectangle {
                    Layout.preferredWidth: 36
                    Layout.preferredHeight: 20
                    radius: 10
                    color: backend.justify ? theme.accent : win.panelColor
                    border.color: backend.justify ? theme.accent : win.borderColor

                    Rectangle {
                        width: 14
                        height: 14
                        radius: 7
                        y: 3
                        x: backend.justify ? 19 : 3
                        color: backend.justify ? theme.accentForeground : win.mutedColor
                        Behavior on x { NumberAnimation { duration: 120; easing.type: Easing.OutCubic } }
                    }

                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        onClicked: backend.toggleJustify()
                    }
                }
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
        padding: 20
        Material.theme: theme.light ? Material.Light : Material.Dark
        Material.accent: theme.accent
        Material.background: theme.background
        Material.foreground: theme.foreground
        Overlay.modal: Rectangle {
            color: theme.light ? Qt.alpha(theme.foreground, 0.22) : Qt.alpha("#000000", 0.55)
        }
        background: Rectangle {
            color: theme.background
            border.color: win.borderColor
            radius: theme.radius
        }

        ColumnLayout {
            spacing: 7
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Repeater {
                model: [
                    { keys: "Ctrl+O", action: qsTr("Open a book") },
                    { keys: "Space, →, PgDn, J, L", action: qsTr("Next page") },
                    { keys: "Shift+Space, ←, PgUp, K, H", action: qsTr("Previous page") },
                    { keys: "[, ]", action: qsTr("Jump back or forward") },
                    { keys: "T", action: qsTr("Show or hide contents") },
                    { keys: "B", action: qsTr("Bookmark current page") },
                    { keys: "N", action: qsTr("Show or hide highlights") },
                    { keys: "/, Ctrl+F", action: qsTr("Search in book") },
                    { keys: "Ctrl+Enter", action: qsTr("Save highlight note") },
                    { keys: "A", action: qsTr("Reading appearance") },
                    { keys: "+, -, 0 (Ctrl)", action: qsTr("Adjust or reset font size") },
                    { keys: "F", action: qsTr("Switch font family") },
                    { keys: "M", action: qsTr("Toggle paginated or scrolled view") },
                    { keys: "C", action: qsTr("Switch between one or two pages") },
                    { keys: "Esc", action: qsTr("Close panel or overlay") },
                    { keys: "?", action: qsTr("Show or hide the shortcuts") },
                    { keys: "Q, Ctrl+Q", action: qsTr("Quit") }
                ]
                delegate: RowLayout {
                    required property var modelData
                    spacing: 24

                    Label {
                        Layout.preferredWidth: 210
                        text: modelData.keys
                        color: theme.accent
                        font.bold: true
                    }
                    Label {
                        text: modelData.action
                        color: theme.foreground
                    }
                }
            }
        }
    }

    // Sits above WebEngineView so file drags from Wayland file managers are
    // accepted anywhere on the window without intercepting normal pointer input.
    DropArea {
        id: dropArea
        objectName: "dropArea"
        anchors.fill: parent
        z: 100
        onEntered: function(drag) {
            if (drag.hasUrls || drag.hasText || drag.formats.indexOf("text/uri-list") >= 0)
                drag.accept(Qt.CopyAction)
        }
        onDropped: function(drop) {
            const uriList = drop.formats.indexOf("text/uri-list") >= 0
                            ? drop.getDataAsString("text/uri-list") : ""
            if (backend.openDroppedData(drop.urls, uriList, drop.hasText ? drop.text : ""))
                drop.accept(Qt.CopyAction)
        }

        Rectangle {
            anchors.fill: parent
            anchors.margins: 12
            visible: dropArea.containsDrag
            radius: theme.radius
            color: Qt.alpha(theme.background, 0.85)
            border.color: theme.accent
            border.width: 2

            Label {
                anchors.centerIn: parent
                text: qsTr("Drop to open book")
                font.pixelSize: 20
                font.bold: true
                color: theme.foreground
            }
        }
    }
}
