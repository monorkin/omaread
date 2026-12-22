import QtQuick
import QtWebChannel
import QtWebEngine

Item {
    id: root

    function pushStyle() {
        const payload = JSON.stringify({
            background: theme.background.toString(),
            foreground: theme.foreground.toString(),
            accent: theme.accent.toString(),
            selection: (theme.colors.selection || theme.accent).toString(),
            light: theme.light,
            fontSize: backend.fontSize,
            lineSpacing: backend.lineSpacing,
            margins: backend.margins,
            fontFamily: backend.fontFamily,
            paginated: backend.paginated,
            pageColumns: backend.pageColumns,
            pageTransition: backend.pageTransition,
            justify: backend.justify
        })
        webView.runJavaScript("window.omaread && window.omaread.updateStyle(" + payload + ");")
    }

    WebChannel {
        id: channel
        registeredObjects: [channelAdapter]
    }

    QtObject {
        id: channelAdapter
        WebChannel.id: "backend"

        function onReaderReady() {
            root.pushStyle()
            backend.onReaderReady()
        }
        function onBookLoaded(title, author, tocJson) {
            backend.onBookLoaded(title, author, tocJson)
        }
        function onRelocate(cfi, fraction, chapterLabel, locationLabel, canGoBack, canGoForward) {
            backend.onRelocate(cfi, fraction, chapterLabel, locationLabel, canGoBack, canGoForward)
        }
        function onBookError(message) {
            backend.onBookError(message)
        }
        function onSearchResultBatch(resultsJson, done) {
            backend.onSearchResultBatch(resultsJson, done)
        }
        function onReaderKey(key, ctrl, shift) {
            backend.onReaderKey(key, ctrl, shift)
        }
        function onTextSelected(cfi, text, chapter, progress, x, y, width, height) {
            backend.onTextSelected(cfi, text, chapter, progress, x, y, width, height)
        }
        function onSelectionCleared() {
            backend.onSelectionCleared()
        }
        function onHighlightActivated(cfi, x, y, width, height) {
            backend.onHighlightActivated(cfi, x, y, width, height)
        }
    }

    WebEngineView {
        id: webView
        anchors.fill: parent
        url: "omaread://app/reader.html"
        webChannel: channel
        backgroundColor: theme.background
        settings.localContentCanAccessRemoteUrls: false
        settings.localContentCanAccessFileUrls: false
        settings.javascriptCanOpenWindows: false
        settings.accelerated2dCanvasEnabled: true

        onNavigationRequested: function(request) {
            const target = request.url.toString()
            if (target.startsWith("file://")) {
                request.reject()
                backend.openFile(target)
            }
        }
    }

    Connections {
        target: backend

        function onReaderOpenRequested(bookUrl, initialCfi) {
            root.pushStyle()
            webView.runJavaScript("window.omaread && window.omaread.openBook("
                                  + JSON.stringify(bookUrl) + ", "
                                  + JSON.stringify(initialCfi) + ", "
                                  + JSON.stringify(backend.highlightsJson()) + ");")
        }
        function onReaderCloseRequested() {
            webView.runJavaScript("window.omaread && window.omaread.closeBook();")
        }
        function onReaderNavigate(action) {
            webView.runJavaScript("window.omaread && window.omaread.navigate(" + JSON.stringify(action) + ");")
        }
        function onReaderGoTo(target) {
            webView.runJavaScript("window.omaread && window.omaread.goTo(" + JSON.stringify(target) + ");")
        }
        function onReaderGoToFraction(fraction) {
            webView.runJavaScript("window.omaread && window.omaread.goToFraction(" + fraction + ");")
        }
        function onReaderSearchRequested(query) {
            webView.runJavaScript("window.omaread && window.omaread.search(" + JSON.stringify(query) + ");")
        }
        function onReaderClearSearchRequested() {
            webView.runJavaScript("window.omaread && window.omaread.clearSearch();")
        }
        function onReaderHighlightsChanged(highlightsJson) {
            webView.runJavaScript("window.omaread && window.omaread.setHighlights("
                                  + JSON.stringify(highlightsJson) + ");")
        }
        function onReaderClearSelectionRequested() {
            webView.runJavaScript("window.omaread && window.omaread.clearSelection();")
        }
        function onStyleChanged() {
            root.pushStyle()
        }
    }

    Connections {
        target: theme

        function onChanged() {
            root.pushStyle()
        }
    }
}
