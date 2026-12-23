#pragma once

#include <QObject>
#include <QString>
#include <QUrl>
#include <QVariantList>
#include <memory>

class BookStore;
class FilePicker;

class Backend : public QObject {
    Q_OBJECT

    Q_PROPERTY(bool hasBook READ hasBook NOTIFY bookChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged)
    Q_PROPERTY(QString bookPath READ bookPath NOTIFY bookChanged)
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
    Q_PROPERTY(QVariantList highlights READ highlights NOTIFY highlightsChanged)
    Q_PROPERTY(QVariantList searchResults READ searchResults NOTIFY searchChanged)
    Q_PROPERTY(bool searching READ searching NOTIFY searchChanged)
    Q_PROPERTY(QString errorMessage READ errorMessage NOTIFY errorChanged)

    Q_PROPERTY(int fontSize READ fontSize WRITE setFontSize NOTIFY styleChanged)
    Q_PROPERTY(QString lineSpacing READ lineSpacing WRITE setLineSpacing NOTIFY styleChanged)
    Q_PROPERTY(QString margins READ margins WRITE setMargins NOTIFY styleChanged)
    Q_PROPERTY(QString fontFamily READ fontFamily WRITE setFontFamily NOTIFY styleChanged)
    Q_PROPERTY(bool paginated READ paginated WRITE setPaginated NOTIFY styleChanged)
    Q_PROPERTY(int pageColumns READ pageColumns WRITE setPageColumns NOTIFY styleChanged)
    Q_PROPERTY(QString pageTransition READ pageTransition WRITE setPageTransition NOTIFY styleChanged)
    Q_PROPERTY(bool justify READ justify WRITE setJustify NOTIFY styleChanged)
    Q_PROPERTY(QString highlightColor READ highlightColor WRITE setHighlightColor NOTIFY styleChanged)

    Q_PROPERTY(bool stubReader READ stubReader WRITE setStubReader NOTIFY stubReaderChanged)

public:
    explicit Backend(FilePicker *filePicker = nullptr,
                     const QString &configPath = QString(),
                     const QString &dbPath = QString(),
                     QObject *parent = nullptr);
    ~Backend() override;

    QString configPath() const { return m_configPath; }
    QString dbPath() const { return m_dbPath; }
    QString bookId() const { return m_bookId; }

    bool hasBook() const { return !m_bookPath.isEmpty(); }
    bool loading() const { return m_loading; }
    QString bookPath() const { return m_bookPath; }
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
    QVariantList highlights() const { return m_highlights; }
    QVariantList searchResults() const { return m_searchResults; }
    bool searching() const { return m_searching; }
    QString errorMessage() const { return m_errorMessage; }

    int fontSize() const { return m_fontSize; }
    QString lineSpacing() const { return m_lineSpacing; }
    QString margins() const { return m_margins; }
    QString fontFamily() const { return m_fontFamily; }
    bool paginated() const { return m_paginated; }
    int pageColumns() const { return m_pageColumns; }
    QString pageTransition() const { return m_pageTransition; }
    bool justify() const { return m_justify; }
    QString highlightColor() const { return m_highlightColor; }
    bool stubReader() const { return m_stubReader; }

    void setFontSize(int size);
    void setLineSpacing(const QString &spacing);
    void setMargins(const QString &margins);
    void setFontFamily(const QString &family);
    void setPaginated(bool paginated);
    void setPageColumns(int columns);
    void setPageTransition(const QString &transition);
    void setJustify(bool justify);
    void setHighlightColor(const QString &color);
    void setStubReader(bool stub);

    Q_INVOKABLE void pickBook();
    Q_INVOKABLE bool openFile(const QString &pathOrUrl);
    Q_INVOKABLE bool openDroppedData(const QList<QUrl> &urls, const QString &uriList,
                                     const QString &plainText);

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
    Q_INVOKABLE void cycleFontFamily();
    Q_INVOKABLE void togglePaginated();
    Q_INVOKABLE void togglePageColumns();
    Q_INVOKABLE void toggleJustify();

    Q_INVOKABLE void toggleBookmark();
    Q_INVOKABLE void removeBookmark(const QString &cfi);

    Q_INVOKABLE QString addHighlight(const QString &cfi, const QString &text,
                                     const QString &color, const QString &note,
                                     const QString &chapter, double progress,
                                     const QString &prefix = QString(),
                                     const QString &suffix = QString());
    Q_INVOKABLE void updateHighlight(const QString &cfi, const QString &color, const QString &note);
    Q_INVOKABLE void removeHighlight(const QString &cfi);
    Q_INVOKABLE QVariantMap highlightByCfi(const QString &cfi) const;
    Q_INVOKABLE QString highlightsJson() const;
    Q_INVOKABLE void copyText(const QString &text) const;
    Q_INVOKABLE void clearReaderSelection();

    Q_INVOKABLE void startSearch(const QString &query);
    Q_INVOKABLE void clearSearch();
    Q_INVOKABLE void dismissError();
    Q_INVOKABLE QString previewFontFamily(const QString &key) const;

    Q_INVOKABLE void onReaderReady();
    Q_INVOKABLE void onBookLoaded(const QString &title, const QString &author, const QString &tocJson);
    Q_INVOKABLE void onRelocate(const QString &cfi, double fraction, const QString &chapterLabel,
                                const QString &locationLabel, bool canGoBack, bool canGoForward);
    Q_INVOKABLE void onBookError(const QString &message);
    Q_INVOKABLE void onSearchResultBatch(const QString &resultsJson, bool done);
    Q_INVOKABLE void onReaderKey(const QString &key, bool ctrl, bool shift);
    Q_INVOKABLE void onTextSelected(const QString &cfi, const QString &text, const QString &chapter,
                                    double progress, double x, double y, double width, double height,
                                    const QString &prefix = QString(), const QString &suffix = QString());
    Q_INVOKABLE void onSelectionCleared();
    Q_INVOKABLE void onHighlightActivated(const QString &cfi, double x, double y,
                                          double width, double height);

    static bool isSupportedBookPath(const QString &path);

signals:
    void bookChanged();
    void loadingChanged();
    void locationChanged();
    void tocChanged();
    void bookmarksChanged();
    void highlightsChanged();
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
    void readerHighlightsChanged(const QString &highlightsJson);
    void readerClearSelectionRequested();
    void shortcutFromReader(const QString &key, bool ctrl, bool shift);
    void textSelected(const QString &cfi, const QString &text, const QString &chapter,
                      double progress, double x, double y, double width, double height);
    void selectionCleared();
    void highlightActivated(const QString &cfi, double x, double y, double width, double height);

private:
    void loadConfig();
    void saveConfig() const;
    void applyStyleObject(const QJsonObject &style);
    void migrateLegacyStateIfNeeded(const QString &legacyStatePath);
    void setError(const QString &message);
    void reloadCurrentBookmarks();
    void reloadCurrentHighlights();

    FilePicker *m_filePicker = nullptr;
    QString m_configPath;
    QString m_dbPath;
    std::unique_ptr<BookStore> m_store;

    bool m_loading = false;
    bool m_stubReader = false;

    QString m_bookPath;
    QString m_bookId;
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
    QVariantList m_highlights;
    QVariantList m_searchResults;
    bool m_searching = false;
    QString m_errorMessage;
    QString m_pendingSelCfi;
    QString m_pendingSelPrefix;
    QString m_pendingSelSuffix;

    int m_fontSize = 19;
    QString m_lineSpacing = QStringLiteral("normal");
    QString m_margins = QStringLiteral("normal");
    QString m_fontFamily = QStringLiteral("serif");
    bool m_paginated = true;
    int m_pageColumns = 2;
    QString m_pageTransition = QStringLiteral("none");
    bool m_justify = true;
    QString m_highlightColor = QStringLiteral("yellow");
};
