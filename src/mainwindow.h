#pragma once

#include <QMainWindow>
#include <QPointer>
#include <QRectF>
#include <QString>
#include <QVariantList>
#include <QVector>

class Backend;
class QFrame;
class QHBoxLayout;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QScrollArea;
class QSlider;
class QStackedWidget;
class QToolButton;
class QVBoxLayout;
class ReaderView;
class Theme;
class Translator;

class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    MainWindow(Backend *backend, Theme *theme, Translator *translator, QWidget *parent = nullptr);

    void triggerKeySequence(const QString &seqText);
    bool sidebarOpen() const;
    int sidebarTab() const { return m_sidebarTab; }
    bool appearanceOpen() const;
    bool notePopupOpen() const;
    bool helpOpen() const;

protected:
    void resizeEvent(QResizeEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dragLeaveEvent(QDragLeaveEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    class BookmarkRibbon;
    class TogglePill;

    void buildUi();
    void setupShortcuts();
    void ensureAppearancePopup();
    void ensureNotePopup();
    void ensureHelpOverlay();

    void applyTheme();
    void retranslateUi();
    void updateBookState();
    void updateLocationState();
    void updateBookmarksState();
    void updateHighlightsList();
    void updateSearchState();
    void updateStyleState();
    void updateErrorState();
    void updateFootnoteState();
    void updateRibbonGeometry();
    void updateOverlayGeometries();

    void setSidebarOpen(bool open);
    void setSidebarTab(int tab);
    void openSearch();
    void toggleHighlights();
    void toggleAppearance();
    void toggleHelp();
    void handleEscape();
    bool isTyping() const;

    void showSelectionPopover(const QString &cfi, const QString &text, const QString &chapter,
                              double progress, double x, double y, double w, double h);
    void hideSelectionPopover();
    void openNoteEditor(const QString &cfi, double anchorX, double anchorY, double anchorW, double anchorH);
    void closeNoteEditor(bool save);

    QColor panelColor() const;
    QColor borderColor() const;
    QColor mutedColor() const;
    QIcon tintedIcon(const QString &qrcPath, const QColor &color, int size = 18) const;
    QString highlightHex(const QString &colorId) const;
    QString highlightLabel(const QString &colorId) const;

    Backend *m_backend = nullptr;
    Theme *m_theme = nullptr;
    Translator *m_translator = nullptr;

    QFrame *m_topBar = nullptr;
    QToolButton *m_tocBtn = nullptr;
    QLabel *m_headerTitle = nullptr;
    QToolButton *m_bookmarkBtn = nullptr;
    QToolButton *m_highlightsBtn = nullptr;
    QToolButton *m_searchBtn = nullptr;
    QToolButton *m_typeBtn = nullptr;
    QToolButton *m_helpBtn = nullptr;

    QFrame *m_errorBanner = nullptr;
    QLabel *m_errorLabel = nullptr;
    QPushButton *m_dismissErrorBtn = nullptr;

    QStackedWidget *m_mainStack = nullptr;
    QLabel *m_emptyIcon = nullptr;
    QLabel *m_emptyTitle = nullptr;
    QLabel *m_emptySubtitle = nullptr;
    QPushButton *m_openBtn = nullptr;

    QFrame *m_sidebar = nullptr;
    int m_sidebarTab = 0;
    QFrame *m_sidebarTabBar = nullptr;
    QToolButton *m_sidebarTabBtns[4] = {};
    QLabel *m_sidebarHeaderLabel = nullptr;
    QLabel *m_sidebarCountLabel = nullptr;
    QStackedWidget *m_sidebarStack = nullptr;

    QListWidget *m_tocList = nullptr;
    QLabel *m_tocEmptyLabel = nullptr;

    QListWidget *m_bookmarkList = nullptr;
    QLabel *m_bookmarkEmptyLabel = nullptr;

    QLineEdit *m_highlightSearchField = nullptr;
    QToolButton *m_clearHighlightSearchBtn = nullptr;
    QScrollArea *m_highlightScroll = nullptr;
    QWidget *m_highlightContainer = nullptr;
    QVBoxLayout *m_highlightLayout = nullptr;
    QLabel *m_highlightEmptyLabel = nullptr;
    int m_filteredHighlightCount = 0;

    QLineEdit *m_searchField = nullptr;
    QLabel *m_searchStatusLabel = nullptr;
    QListWidget *m_searchList = nullptr;

    QWidget *m_bookCanvas = nullptr;
    ReaderView *m_readerView = nullptr;
    BookmarkRibbon *m_ribbon = nullptr;
    QWidget *m_stubReader = nullptr;
    QLabel *m_stubTitle = nullptr;
    QLabel *m_stubAuthor = nullptr;

    QFrame *m_footnotePopup = nullptr;
    QLabel *m_footnoteLabel = nullptr;

    QFrame *m_selectionPopover = nullptr;
    QToolButton *m_selSwatchBtns[4] = {};
    QToolButton *m_selNoteBtn = nullptr;
    QToolButton *m_selCopyBtn = nullptr;
    bool m_hasSelection = false;
    QString m_selCfi;
    QString m_selText;
    QString m_selChapter;
    double m_selProgress = 0.0;
    QRectF m_selRect;

    QFrame *m_notePopover = nullptr;
    QToolButton *m_noteSwatchBtns[4] = {};
    QToolButton *m_noteDeleteBtn = nullptr;
    QFrame *m_noteQuoteBar = nullptr;
    QLabel *m_noteQuoteLabel = nullptr;
    QPlainTextEdit *m_noteField = nullptr;
    QPushButton *m_noteSaveBtn = nullptr;
    QString m_noteCfi;
    QString m_noteColor;
    bool m_noteDeleting = false;

    QFrame *m_appearancePopup = nullptr;
    QLabel *m_appTitleLabel = nullptr;
    QPushButton *m_decSizeBtn = nullptr;
    QPushButton *m_resetSizeBtn = nullptr;
    QPushButton *m_incSizeBtn = nullptr;
    QLabel *m_fontLabel = nullptr;
    QPushButton *m_fontBtns[4] = {};
    QLabel *m_spacingLabel = nullptr;
    QPushButton *m_spacingBtns[3] = {};
    QLabel *m_marginsLabel = nullptr;
    QPushButton *m_marginsBtns[3] = {};
    QLabel *m_layoutLabel = nullptr;
    QPushButton *m_layoutBtns[3] = {};
    QWidget *m_transitionSection = nullptr;
    QLabel *m_transitionLabel = nullptr;
    QPushButton *m_transitionBtns[4] = {};
    QLabel *m_justifyLabel = nullptr;
    TogglePill *m_justifyToggle = nullptr;

    QWidget *m_helpScrim = nullptr;
    QFrame *m_helpCard = nullptr;
    QVector<QPair<QLabel *, QString>> m_helpRows;

    QFrame *m_dropOverlay = nullptr;
    QLabel *m_dropLabel = nullptr;

    QFrame *m_bottomBar = nullptr;
    QLabel *m_locationLabel = nullptr;
    QSlider *m_progressSlider = nullptr;
    QLabel *m_progressPercent = nullptr;
    int m_locationLabelWidth = 0;

    QString m_lastBookPath;
};
