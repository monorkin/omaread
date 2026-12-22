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
        if (help.opened)
            help.close()
        else if (typographyPopup.opened)
            typographyPopup.close()
        else if (win.sidebarOpen)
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
        }
        function onShortcutFromReader(key, ctrl, shift) {
            win.handleForwardedKey(key, ctrl, shift)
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
    Shortcut { sequence: "A"; enabled: !win.typing && backend.hasBook; onActivated: typographyPopup.opened ? typographyPopup.close() : typographyPopup.open() }
    Shortcut { sequence: "+"; enabled: !win.typing && backend.hasBook; onActivated: backend.increaseFontSize() }
    Shortcut { sequence: "="; enabled: !win.typing && backend.hasBook; onActivated: backend.increaseFontSize() }
    Shortcut { sequence: "-"; enabled: !win.typing && backend.hasBook; onActivated: backend.decreaseFontSize() }
    Shortcut { sequence: "0"; enabled: !win.typing && backend.hasBook; onActivated: backend.resetFontSize() }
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
                        id: searchButton
                        objectName: "searchButton"
                        visible: backend.hasBook
                        display: AbstractButton.IconOnly
                        icon.source: "qrc:/icons/search.svg"
                        icon.width: 18
                        icon.height: 18
                        icon.color: (win.sidebarOpen && win.sidebarTab === 2) ? theme.accent : theme.foreground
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
        padding: 24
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
            spacing: 8
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Repeater {
                model: [
                    { keys: "Ctrl+O", action: qsTr("Open a book") },
                    { keys: "Space / →", action: qsTr("Next page") },
                    { keys: "← / Shift+Space", action: qsTr("Previous page") },
                    { keys: "T", action: qsTr("Show or hide contents") },
                    { keys: "/", action: qsTr("Search in book") },
                    { keys: "B", action: qsTr("Bookmark current page") },
                    { keys: "A", action: qsTr("Reading appearance") },
                    { keys: "+ / - / 0", action: qsTr("Adjust or reset font size") },
                    { keys: "F", action: qsTr("Switch font family") },
                    { keys: "M", action: qsTr("Toggle paginated or scrolled view") },
                    { keys: "C", action: qsTr("Switch between one or two pages") },
                    { keys: "[ / ]", action: qsTr("Jump back or forward") },
                    { keys: "Esc", action: qsTr("Close panel or overlay") },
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
