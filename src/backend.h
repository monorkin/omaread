#pragma once

#include <QObject>
#include <QString>
#include <QUrl>
#include <QVariantList>

class BookSchemeHandler;
class FilePicker;

class Backend : public QObject {
    Q_OBJECT

    Q_PROPERTY(bool hasBook READ hasBook NOTIFY bookChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged)
    Q_PROPERTY(QString bookPath READ bookPath NOTIFY bookChanged)
    Q_PROPERTY(QString bookUrl READ bookUrl NOTIFY bookChanged)
    Q_PROPERTY(QString bookTitle READ bookTitle NOTIFY bookChanged)
    Q_PROPERTY(QString bookAuthor READ bookAuthor NOTIFY bookChanged)
    Q_PROPERTY(QString chapterTitle READ chapterTitle NOTIFY locationChanged)
    Q_PROPERTY(double progress READ progress NOTIFY locationChanged)
    Q_PROPERTY(QString locationLabel READ locationLabel NOTIFY locationChanged)
    Q_PROPERTY(QString currentCfi READ currentCfi NOTIFY locationChanged)
    Q_PROPERTY(bool canGoBack READ canGoBack NOTIFY locationChanged)
    Q_PROPERTY(bool canGoForward READ canGoForward NOTIFY locationChanged)
    Q_PROPERTY(bool bookmarked READ bookmarked NOTIFY bookmarksChanged)
    Q_PROPERTY(QVariantList toc READ toc NOTIFY tocChanged)
    Q_PROPERTY(QVariantList bookmarks READ bookmarks NOTIFY bookmarksChanged)
    Q_PROPERTY(QVariantList recentBooks READ recentBooks NOTIFY recentBooksChanged)
    Q_PROPERTY(QVariantList searchResults READ searchResults NOTIFY searchChanged)
    Q_PROPERTY(bool searching READ searching NOTIFY searchChanged)
    Q_PROPERTY(QString errorMessage READ errorMessage NOTIFY errorChanged)

    Q_PROPERTY(int fontSize READ fontSize WRITE setFontSize NOTIFY styleChanged)
    Q_PROPERTY(double lineHeight READ lineHeight WRITE setLineHeight NOTIFY styleChanged)
    Q_PROPERTY(QString fontFamily READ fontFamily WRITE setFontFamily NOTIFY styleChanged)
    Q_PROPERTY(int maxColumnWidth READ maxColumnWidth WRITE setMaxColumnWidth NOTIFY styleChanged)
    Q_PROPERTY(bool paginated READ paginated WRITE setPaginated NOTIFY styleChanged)
    Q_PROPERTY(bool justify READ justify WRITE setJustify NOTIFY styleChanged)

    Q_PROPERTY(bool stubReader READ stubReader WRITE setStubReader NOTIFY stubReaderChanged)

public:
    explicit Backend(BookSchemeHandler *schemeHandler = nullptr,
                     FilePicker *filePicker = nullptr,
                     const QString &statePath = QString(),
                     QObject *parent = nullptr);

    bool hasBook() const { return !m_bookPath.isEmpty(); }
    bool loading() const { return m_loading; }
    QString bookPath() const { return m_bookPath; }
    QString bookUrl() const { return m_bookUrl; }
    QString bookTitle() const { return m_bookTitle; }
    QString bookAuthor() const { return m_bookAuthor; }
    QString chapterTitle() const { return m_chapterTitle; }
    double progress() const { return m_progress; }
    QString locationLabel() const { return m_locationLabel; }
    QString currentCfi() const { return m_currentCfi; }
    bool canGoBack() const { return m_canGoBack; }
    bool canGoForward() const { return m_canGoForward; }
    bool bookmarked() const;
    QVariantList toc() const { return m_toc; }
    QVariantList bookmarks() const { return m_bookmarks; }
    QVariantList recentBooks() const { return m_recentBooks; }
    QVariantList searchResults() const { return m_searchResults; }
    bool searching() const { return m_searching; }
    QString errorMessage() const { return m_errorMessage; }

    int fontSize() const { return m_fontSize; }
    double lineHeight() const { return m_lineHeight; }
    QString fontFamily() const { return m_fontFamily; }
    int maxColumnWidth() const { return m_maxColumnWidth; }
    bool paginated() const { return m_paginated; }
    bool justify() const { return m_justify; }
    bool stubReader() const { return m_stubReader; }

    void setFontSize(int size);
    void setLineHeight(double height);
    void setFontFamily(const QString &family);
    void setMaxColumnWidth(int width);
    void setPaginated(bool paginated);
    void setJustify(bool justify);
    void setStubReader(bool stub);

    Q_INVOKABLE void pickBook();
    Q_INVOKABLE bool openFile(const QString &pathOrUrl);
    Q_INVOKABLE void closeBook();
    Q_INVOKABLE void removeRecentBook(const QString &path);

    Q_INVOKABLE void nextPage();
    Q_INVOKABLE void prevPage();
    Q_INVOKABLE void goLeft();
    Q_INVOKABLE void goRight();
    Q_INVOKABLE void goBack();
    Q_INVOKABLE void goForward();
    Q_INVOKABLE void goToTarget(const QString &target);
    Q_INVOKABLE void goToFraction(double fraction);

    Q_INVOKABLE void increaseFontSize();
    Q_INVOKABLE void decreaseFontSize();
    Q_INVOKABLE void resetFontSize();
    Q_INVOKABLE void increaseLineHeight();
    Q_INVOKABLE void decreaseLineHeight();
    Q_INVOKABLE void cycleFontFamily();
    Q_INVOKABLE void togglePaginated();
    Q_INVOKABLE void toggleJustify();

    Q_INVOKABLE void toggleBookmark();
    Q_INVOKABLE void removeBookmark(const QString &cfi);

    Q_INVOKABLE void startSearch(const QString &query);
    Q_INVOKABLE void clearSearch();
    Q_INVOKABLE void dismissError();

    // Slots invoked by the bundled reader over QWebChannel.
    Q_INVOKABLE void onReaderReady();
    Q_INVOKABLE void onBookLoaded(const QString &title, const QString &author, const QString &tocJson);
    Q_INVOKABLE void onRelocate(const QString &cfi, double fraction, const QString &chapterLabel,
                                const QString &locationLabel, bool canGoBack, bool canGoForward);
    Q_INVOKABLE void onBookError(const QString &message);
    Q_INVOKABLE void onSearchResultBatch(const QString &resultsJson, bool done);
    Q_INVOKABLE void onReaderKey(const QString &key, bool ctrl, bool shift);

    static bool isSupportedBookPath(const QString &path);

signals:
    void bookChanged();
    void loadingChanged();
    void locationChanged();
    void tocChanged();
    void bookmarksChanged();
    void recentBooksChanged();
    void searchChanged();
    void errorChanged();
    void styleChanged();
    void stubReaderChanged();

    void readerOpenRequested(const QString &bookUrl, const QString &initialCfi);
    void readerCloseRequested();
    void readerNavigate(const QString &action);
    void readerGoTo(const QString &target);
    void readerGoToFraction(double fraction);
    void readerSearchRequested(const QString &query);
    void readerClearSearchRequested();
    void shortcutFromReader(const QString &key, bool ctrl, bool shift);

private:
    void loadState();
    void saveState() const;
    void setError(const QString &message);
    void upsertRecentBook(const QString &path, const QString &title, const QString &author,
                          const QString &cfi, double progress);
    QVariantMap findRecentBook(const QString &path) const;
    void reloadCurrentBookmarks();

    BookSchemeHandler *m_schemeHandler = nullptr;
    FilePicker *m_filePicker = nullptr;
    QString m_statePath;

    bool m_readerReady = false;
    bool m_loading = false;
    bool m_stubReader = false;

    QString m_bookPath;
    QString m_bookUrl;
    QString m_bookToken;
    QString m_bookTitle;
    QString m_bookAuthor;
    QString m_chapterTitle;
    double m_progress = 0.0;
    QString m_locationLabel;
    QString m_currentCfi;
    bool m_canGoBack = false;
    bool m_canGoForward = false;

    QVariantList m_toc;
    QVariantList m_bookmarks;
    QVariantList m_recentBooks;
    QVariantMap m_bookmarksByBook;
    QVariantList m_searchResults;
    bool m_searching = false;
    QString m_errorMessage;

    int m_fontSize = 19;
    double m_lineHeight = 1.55;
    QString m_fontFamily = QStringLiteral("serif");
    int m_maxColumnWidth = 720;
    bool m_paginated = true;
    bool m_justify = true;
};
