#include "mainwindow.h"

#include <QApplication>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QEvent>
#include <QFontMetrics>
#include <QFrame>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QLinearGradient>
#include <QListWidget>
#include <QLocale>
#include <QMimeData>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QResizeEvent>
#include <QScrollArea>
#include <QShortcut>
#include <QSlider>
#include <QStackedWidget>
#include <QSvgRenderer>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

#include "backend.h"
#include "readerview.h"
#include "theme.h"
#include "translator.h"

namespace {

constexpr const char *kColorIds[4] = {"yellow", "green", "blue", "pink"};
constexpr const char *kFontIds[4] = {"serif", "sans", "mono", "dyslexic"};
constexpr const char *kSpacingIds[3] = {"tight", "normal", "wide"};
constexpr const char *kMarginIds[3] = {"narrow", "normal", "wide"};
constexpr const char *kTransitionIds[4] = {"none", "fade", "swipe", "curl"};

QString cssColor(const QColor &c) {
    if (c.alpha() == 255)
        return c.name(QColor::HexRgb);
    return QStringLiteral("rgba(%1,%2,%3,%4)").arg(c.red()).arg(c.green()).arg(c.blue()).arg(c.alpha());
}

}

class MainWindow::BookmarkRibbon : public QWidget {
public:
    explicit BookmarkRibbon(QWidget *parent = nullptr) : QWidget(parent) {
        setAttribute(Qt::WA_TransparentForMouseEvents, true);
        setAttribute(Qt::WA_TranslucentBackground, true);
        setFixedSize(18, 44);
    }

    void setRibbonColor(const QColor &c) {
        if (m_color != c) {
            m_color = c;
            update();
        }
    }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        QPolygonF poly;
        poly << QPointF(0, 0) << QPointF(width(), 0) << QPointF(width(), height())
             << QPointF(width() * 0.5, height() - 10) << QPointF(0, height());
        p.setPen(Qt::NoPen);
        p.setBrush(m_color);
        p.drawPolygon(poly);

        QLinearGradient g(0, 0, 0, 8);
        g.setColorAt(0.0, QColor(0, 0, 0, 72));
        g.setColorAt(1.0, QColor(0, 0, 0, 0));
        p.fillRect(QRectF(0, 0, width(), 8), g);
    }

private:
    QColor m_color{QStringLiteral("#ffd60a")};
};

class MainWindow::TogglePill : public QPushButton {
public:
    explicit TogglePill(QWidget *parent = nullptr) : QPushButton(parent) {
        setCheckable(true);
        setFixedSize(36, 20);
        setFocusPolicy(Qt::NoFocus);
        setCursor(Qt::PointingHandCursor);
    }

    void setPaletteColors(const QColor &accent, const QColor &accentFg,
                          const QColor &panel, const QColor &border, const QColor &muted) {
        m_accent = accent;
        m_accentFg = accentFg;
        m_panel = panel;
        m_border = border;
        m_muted = muted;
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const bool on = isChecked();
        p.setBrush(on ? m_accent : m_panel);
        p.setPen(QPen(on ? m_accent : m_border, 1));
        p.drawRoundedRect(QRectF(0.5, 0.5, width() - 1.0, height() - 1.0), 9.5, 9.5);
        p.setPen(Qt::NoPen);
        p.setBrush(on ? m_accentFg : m_muted);
        p.drawEllipse(QRectF(on ? 19.0 : 3.0, 3.0, 14.0, 14.0));
    }

private:
    QColor m_accent;
    QColor m_accentFg;
    QColor m_panel;
    QColor m_border;
    QColor m_muted;
};

MainWindow::MainWindow(Backend *backend, Theme *theme, Translator *translator, QWidget *parent)
    : QMainWindow(parent)
    , m_backend(backend)
    , m_theme(theme)
    , m_translator(translator) {
    resize(1120, 760);
    setMinimumSize(640, 460);
    setAcceptDrops(true);

    buildUi();
    setupShortcuts();

    if (qApp)
        qApp->installEventFilter(this);

    connect(m_theme, &Theme::changed, this, &MainWindow::applyTheme);
    connect(m_translator, &Translator::changed, this, &MainWindow::retranslateUi);

    connect(m_backend, &Backend::bookChanged, this, &MainWindow::updateBookState);
    connect(m_backend, &Backend::locationChanged, this, &MainWindow::updateLocationState);
    connect(m_backend, &Backend::tocChanged, this, &MainWindow::updateBookState);
    connect(m_backend, &Backend::bookmarksChanged, this, &MainWindow::updateBookmarksState);
    connect(m_backend, &Backend::highlightsChanged, this, &MainWindow::updateHighlightsList);
    connect(m_backend, &Backend::searchChanged, this, &MainWindow::updateSearchState);
    connect(m_backend, &Backend::styleChanged, this, &MainWindow::updateStyleState);
    connect(m_backend, &Backend::errorChanged, this, &MainWindow::updateErrorState);
    connect(m_backend, &Backend::stubReaderChanged, this, &MainWindow::updateBookState);
    connect(m_backend, &Backend::textSelected, this, &MainWindow::showSelectionPopover);
    connect(m_backend, &Backend::selectionCleared, this, &MainWindow::hideSelectionPopover);
    connect(m_backend, &Backend::highlightActivated, this, &MainWindow::openNoteEditor);

    applyTheme();
    retranslateUi();
    updateBookState();
    updateStyleState();
    updateErrorState();
}

QColor MainWindow::panelColor() const {
    const QVariant v = m_theme->colors().value(QStringLiteral("lighter_background"));
    if (v.isValid() && v.value<QColor>().isValid())
        return v.value<QColor>();
    return m_theme->light() ? m_theme->background().darker(104) : m_theme->background().lighter(115);
}

QColor MainWindow::borderColor() const {
    const QVariant v = m_theme->colors().value(QStringLiteral("selection"));
    if (v.isValid() && v.value<QColor>().isValid())
        return v.value<QColor>();
    return m_theme->light() ? m_theme->background().darker(115) : m_theme->background().lighter(135);
}

QColor MainWindow::mutedColor() const {
    const QVariant m = m_theme->colors().value(QStringLiteral("muted"));
    if (m.isValid() && m.value<QColor>().isValid())
        return m.value<QColor>();
    const QVariant df = m_theme->colors().value(QStringLiteral("dark_foreground"));
    if (df.isValid() && df.value<QColor>().isValid())
        return df.value<QColor>();
    QColor c = m_theme->foreground();
    c.setAlphaF(0.6);
    return c;
}

QIcon MainWindow::tintedIcon(const QString &qrcPath, const QColor &color, int size) const {
    QSvgRenderer svg(qrcPath);
    QPixmap pm(size * 2, size * 2);
    pm.setDevicePixelRatio(2.0);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    svg.render(&p, QRectF(0, 0, size, size));
    p.setCompositionMode(QPainter::CompositionMode_SourceIn);
    p.fillRect(QRectF(0, 0, size, size), color);
    p.end();
    return QIcon(pm);
}

QString MainWindow::highlightHex(const QString &colorId) const {
    if (colorId == QStringLiteral("green")) return QStringLiteral("#4caf7d");
    if (colorId == QStringLiteral("blue")) return QStringLiteral("#5b9bd5");
    if (colorId == QStringLiteral("pink")) return QStringLiteral("#e06c9f");
    return QStringLiteral("#f5c542");
}

QString MainWindow::highlightLabel(const QString &colorId) const {
    if (colorId == QStringLiteral("green")) return tr("Green");
    if (colorId == QStringLiteral("blue")) return tr("Blue");
    if (colorId == QStringLiteral("pink")) return tr("Pink");
    return tr("Yellow");
}

void MainWindow::buildUi() {
    auto *central = new QWidget(this);
    setCentralWidget(central);
    auto *rootLay = new QVBoxLayout(central);
    rootLay->setContentsMargins(0, 0, 0, 0);
    rootLay->setSpacing(0);

    m_topBar = new QFrame(central);
    m_topBar->setObjectName(QStringLiteral("topBar"));
    m_topBar->setFixedHeight(48);
    auto *topLay = new QHBoxLayout(m_topBar);
    topLay->setContentsMargins(16, 0, 16, 0);
    topLay->setSpacing(6);

    auto makeTopIconBtn = [&](const QString &objName) {
        auto *b = new QToolButton(m_topBar);
        b->setObjectName(objName);
        b->setFixedSize(34, 34);
        b->setFocusPolicy(Qt::NoFocus);
        b->setCursor(Qt::PointingHandCursor);
        b->setAutoRaise(true);
        return b;
    };

    m_tocBtn = makeTopIconBtn(QStringLiteral("tocButton"));
    connect(m_tocBtn, &QToolButton::clicked, this, [this]() { setSidebarOpen(!sidebarOpen()); });
    topLay->addWidget(m_tocBtn);

    m_headerTitle = new QLabel(QStringLiteral("Omaread"), m_topBar);
    m_headerTitle->setObjectName(QStringLiteral("headerTitle"));
    m_headerTitle->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    topLay->addWidget(m_headerTitle, 1);

    m_bookmarkBtn = makeTopIconBtn(QStringLiteral("bookmarkButton"));
    connect(m_bookmarkBtn, &QToolButton::clicked, m_backend, &Backend::toggleBookmark);
    topLay->addWidget(m_bookmarkBtn);

    m_highlightsBtn = makeTopIconBtn(QStringLiteral("highlightsButton"));
    connect(m_highlightsBtn, &QToolButton::clicked, this, &MainWindow::toggleHighlights);
    topLay->addWidget(m_highlightsBtn);

    m_searchBtn = makeTopIconBtn(QStringLiteral("searchButton"));
    connect(m_searchBtn, &QToolButton::clicked, this, &MainWindow::openSearch);
    topLay->addWidget(m_searchBtn);

    m_typeBtn = makeTopIconBtn(QStringLiteral("typeButton"));
    m_typeBtn->setFixedWidth(36);
    connect(m_typeBtn, &QToolButton::clicked, this, &MainWindow::toggleAppearance);
    topLay->addWidget(m_typeBtn);

    m_helpBtn = makeTopIconBtn(QStringLiteral("helpButton"));
    m_helpBtn->setText(QStringLiteral("?"));
    connect(m_helpBtn, &QToolButton::clicked, this, &MainWindow::toggleHelp);
    topLay->addWidget(m_helpBtn);

    rootLay->addWidget(m_topBar);

    m_errorBanner = new QFrame(central);
    m_errorBanner->setObjectName(QStringLiteral("errorBanner"));
    m_errorBanner->setFixedHeight(44);
    m_errorBanner->hide();
    auto *errLay = new QHBoxLayout(m_errorBanner);
    errLay->setContentsMargins(16, 0, 12, 0);
    errLay->setSpacing(12);
    m_errorLabel = new QLabel(m_errorBanner);
    m_errorLabel->setObjectName(QStringLiteral("errorLabel"));
    errLay->addWidget(m_errorLabel, 1);
    m_dismissErrorBtn = new QPushButton(m_errorBanner);
    m_dismissErrorBtn->setFocusPolicy(Qt::NoFocus);
    m_dismissErrorBtn->setCursor(Qt::PointingHandCursor);
    connect(m_dismissErrorBtn, &QPushButton::clicked, m_backend, &Backend::dismissError);
    errLay->addWidget(m_dismissErrorBtn);
    rootLay->addWidget(m_errorBanner);

    m_mainStack = new QStackedWidget(central);
    rootLay->addWidget(m_mainStack, 1);

    auto *emptyPage = new QWidget(m_mainStack);
    emptyPage->setObjectName(QStringLiteral("emptyPage"));
    auto *emptyOuter = new QVBoxLayout(emptyPage);
    emptyOuter->addStretch(1);
    auto *emptyBox = new QWidget(emptyPage);
    emptyBox->setMaximumWidth(440);
    auto *emptyLay = new QVBoxLayout(emptyBox);
    emptyLay->setSpacing(14);
    emptyLay->setAlignment(Qt::AlignHCenter);

    m_emptyIcon = new QLabel(emptyBox);
    m_emptyIcon->setFixedSize(64, 64);
    m_emptyIcon->setAlignment(Qt::AlignCenter);
    QSvgRenderer appSvg(QStringLiteral(":/omaread.svg"));
    QPixmap appPm(128, 128);
    appPm.setDevicePixelRatio(2.0);
    appPm.fill(Qt::transparent);
    {
        QPainter p(&appPm);
        appSvg.render(&p, QRectF(0, 0, 64, 64));
    }
    m_emptyIcon->setPixmap(appPm);
    emptyLay->addWidget(m_emptyIcon, 0, Qt::AlignHCenter);

    m_emptyTitle = new QLabel(emptyBox);
    m_emptyTitle->setAlignment(Qt::AlignHCenter);
    QFont etf = m_emptyTitle->font();
    etf.setPixelSize(22);
    etf.setBold(true);
    m_emptyTitle->setFont(etf);
    emptyLay->addWidget(m_emptyTitle);

    m_emptySubtitle = new QLabel(emptyBox);
    m_emptySubtitle->setAlignment(Qt::AlignHCenter);
    m_emptySubtitle->setWordWrap(true);
    emptyLay->addWidget(m_emptySubtitle);

    m_openBtn = new QPushButton(emptyBox);
    m_openBtn->setObjectName(QStringLiteral("openButton"));
    m_openBtn->setFocusPolicy(Qt::NoFocus);
    m_openBtn->setCursor(Qt::PointingHandCursor);
    m_openBtn->setFixedHeight(38);
    connect(m_openBtn, &QPushButton::clicked, m_backend, &Backend::pickBook);
    emptyLay->addWidget(m_openBtn, 0, Qt::AlignHCenter);

    emptyOuter->addWidget(emptyBox, 0, Qt::AlignHCenter);
    emptyOuter->addStretch(1);
    m_mainStack->addWidget(emptyPage);

    auto *readerPage = new QWidget(m_mainStack);
    readerPage->setObjectName(QStringLiteral("readerPage"));
    auto *readerRow = new QHBoxLayout(readerPage);
    readerRow->setContentsMargins(0, 0, 0, 0);
    readerRow->setSpacing(0);

    m_sidebar = new QFrame(readerPage);
    m_sidebar->setObjectName(QStringLiteral("sidebar"));
    m_sidebar->setFixedWidth(320);
    m_sidebar->hide();
    auto *sideLay = new QVBoxLayout(m_sidebar);
    sideLay->setContentsMargins(12, 12, 12, 12);
    sideLay->setSpacing(10);

    m_sidebarTabBar = new QFrame(m_sidebar);
    m_sidebarTabBar->setFixedHeight(34);
    auto *tabLay = new QHBoxLayout(m_sidebarTabBar);
    tabLay->setContentsMargins(3, 3, 3, 3);
    tabLay->setSpacing(2);
    for (int i = 0; i < 4; ++i) {
        auto *tb = new QToolButton(m_sidebarTabBar);
        tb->setObjectName(QStringLiteral("sidebarTab_%1").arg(i));
        tb->setFocusPolicy(Qt::NoFocus);
        tb->setCursor(Qt::PointingHandCursor);
        tb->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        connect(tb, &QToolButton::clicked, this, [this, i]() {
            setSidebarTab(i);
            if (i == 3)
                m_searchField->setFocus();
        });
        tabLay->addWidget(tb, 1);
        m_sidebarTabBtns[i] = tb;
    }
    sideLay->addWidget(m_sidebarTabBar);

    auto *sideHdrRow = new QHBoxLayout();
    sideHdrRow->setContentsMargins(0, 0, 0, 0);
    m_sidebarHeaderLabel = new QLabel(m_sidebar);
    QFont shf = m_sidebarHeaderLabel->font();
    shf.setPixelSize(12);
    shf.setBold(true);
    m_sidebarHeaderLabel->setFont(shf);
    sideHdrRow->addWidget(m_sidebarHeaderLabel, 1);
    m_sidebarCountLabel = new QLabel(m_sidebar);
    sideHdrRow->addWidget(m_sidebarCountLabel);
    sideLay->addLayout(sideHdrRow);

    m_sidebarStack = new QStackedWidget(m_sidebar);
    sideLay->addWidget(m_sidebarStack, 1);

    auto *tocPage = new QWidget(m_sidebarStack);
    auto *tocLay = new QVBoxLayout(tocPage);
    tocLay->setContentsMargins(0, 0, 0, 0);
    m_tocList = new QListWidget(tocPage);
    m_tocList->setObjectName(QStringLiteral("tocList"));
    m_tocList->setFrameShape(QFrame::NoFrame);
    m_tocList->setFocusPolicy(Qt::NoFocus);
    connect(m_tocList, &QListWidget::itemClicked, this, [this](QListWidgetItem *it) {
        if (it)
            m_backend->goToTarget(it->data(Qt::UserRole).toString());
    });
    tocLay->addWidget(m_tocList, 1);
    m_tocEmptyLabel = new QLabel(tocPage);
    m_tocEmptyLabel->setAlignment(Qt::AlignCenter);
    tocLay->addWidget(m_tocEmptyLabel);
    m_sidebarStack->addWidget(tocPage);

    auto *bmPage = new QWidget(m_sidebarStack);
    auto *bmLay = new QVBoxLayout(bmPage);
    bmLay->setContentsMargins(0, 0, 0, 0);
    m_bookmarkList = new QListWidget(bmPage);
    m_bookmarkList->setObjectName(QStringLiteral("bookmarkList"));
    m_bookmarkList->setFrameShape(QFrame::NoFrame);
    m_bookmarkList->setFocusPolicy(Qt::NoFocus);
    connect(m_bookmarkList, &QListWidget::itemClicked, this, [this](QListWidgetItem *it) {
        if (it)
            m_backend->goToTarget(it->data(Qt::UserRole).toString());
    });
    bmLay->addWidget(m_bookmarkList, 1);
    m_bookmarkEmptyLabel = new QLabel(bmPage);
    m_bookmarkEmptyLabel->setAlignment(Qt::AlignCenter);
    m_bookmarkEmptyLabel->setWordWrap(true);
    bmLay->addWidget(m_bookmarkEmptyLabel);
    m_sidebarStack->addWidget(bmPage);

    auto *hlPage = new QWidget(m_sidebarStack);
    auto *hlLay = new QVBoxLayout(hlPage);
    hlLay->setContentsMargins(0, 0, 0, 0);
    hlLay->setSpacing(8);

    auto *hlSearchRow = new QHBoxLayout();
    hlSearchRow->setContentsMargins(0, 0, 0, 0);
    hlSearchRow->setSpacing(0);
    m_highlightSearchField = new QLineEdit(hlPage);
    m_highlightSearchField->setObjectName(QStringLiteral("highlightSearchField"));
    m_highlightSearchField->setFixedHeight(34);
    m_highlightSearchField->installEventFilter(this);
    connect(m_highlightSearchField, &QLineEdit::textChanged, this, [this](const QString &t) {
        m_clearHighlightSearchBtn->setVisible(!t.isEmpty());
        updateHighlightsList();
    });
    m_clearHighlightSearchBtn = new QToolButton(m_highlightSearchField);
    m_clearHighlightSearchBtn->setText(QStringLiteral("×"));
    m_clearHighlightSearchBtn->setFixedSize(22, 22);
    m_clearHighlightSearchBtn->setFocusPolicy(Qt::NoFocus);
    m_clearHighlightSearchBtn->setCursor(Qt::PointingHandCursor);
    m_clearHighlightSearchBtn->hide();
    connect(m_clearHighlightSearchBtn, &QToolButton::clicked, m_highlightSearchField, &QLineEdit::clear);
    hlSearchRow->addWidget(m_highlightSearchField);
    hlLay->addLayout(hlSearchRow);

    m_highlightScroll = new QScrollArea(hlPage);
    m_highlightScroll->setFrameShape(QFrame::NoFrame);
    m_highlightScroll->setWidgetResizable(true);
    m_highlightScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_highlightContainer = new QWidget(m_highlightScroll);
    m_highlightContainer->setObjectName(QStringLiteral("highlightList"));
    m_highlightLayout = new QVBoxLayout(m_highlightContainer);
    m_highlightLayout->setContentsMargins(0, 0, 0, 0);
    m_highlightLayout->setSpacing(8);
    m_highlightLayout->addStretch(1);
    m_highlightScroll->setWidget(m_highlightContainer);
    hlLay->addWidget(m_highlightScroll, 1);

    m_highlightEmptyLabel = new QLabel(hlPage);
    m_highlightEmptyLabel->setAlignment(Qt::AlignCenter);
    m_highlightEmptyLabel->setWordWrap(true);
    hlLay->addWidget(m_highlightEmptyLabel);
    m_sidebarStack->addWidget(hlPage);

    auto *srPage = new QWidget(m_sidebarStack);
    auto *srLay = new QVBoxLayout(srPage);
    srLay->setContentsMargins(0, 0, 0, 0);
    srLay->setSpacing(8);
    m_searchField = new QLineEdit(srPage);
    m_searchField->setObjectName(QStringLiteral("searchField"));
    m_searchField->setFixedHeight(34);
    m_searchField->installEventFilter(this);
    connect(m_searchField, &QLineEdit::returnPressed, this, [this]() {
        m_backend->startSearch(m_searchField->text());
    });
    srLay->addWidget(m_searchField);
    m_searchStatusLabel = new QLabel(srPage);
    m_searchStatusLabel->hide();
    srLay->addWidget(m_searchStatusLabel);
    m_searchList = new QListWidget(srPage);
    m_searchList->setObjectName(QStringLiteral("searchList"));
    m_searchList->setFrameShape(QFrame::NoFrame);
    m_searchList->setFocusPolicy(Qt::NoFocus);
    m_searchList->setWordWrap(true);
    connect(m_searchList, &QListWidget::itemClicked, this, [this](QListWidgetItem *it) {
        if (it)
            m_backend->goToTarget(it->data(Qt::UserRole).toString());
    });
    srLay->addWidget(m_searchList, 1);
    m_sidebarStack->addWidget(srPage);

    readerRow->addWidget(m_sidebar);

    auto *rightCol = new QVBoxLayout();
    rightCol->setContentsMargins(0, 0, 0, 0);
    rightCol->setSpacing(0);

    m_bookCanvas = new QWidget(readerPage);
    m_bookCanvas->setObjectName(QStringLiteral("bookCanvas"));
    m_bookCanvas->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    m_bookCanvas->installEventFilter(this);

    m_readerView = new ReaderView(m_bookCanvas);
    m_readerView->setObjectName(QStringLiteral("readerView"));
    m_readerView->setTheme(m_theme);
    m_readerView->setBackend(m_backend);
    connect(m_readerView, &ReaderView::footnoteChanged, this, &MainWindow::updateFootnoteState);

    m_stubReader = new QWidget(m_bookCanvas);
    m_stubReader->setObjectName(QStringLiteral("stubReader"));
    auto *stubLay = new QVBoxLayout(m_stubReader);
    stubLay->setAlignment(Qt::AlignCenter);
    stubLay->setSpacing(10);
    m_stubTitle = new QLabel(m_stubReader);
    m_stubTitle->setObjectName(QStringLiteral("stubBookTitle"));
    m_stubTitle->setAlignment(Qt::AlignHCenter);
    m_stubTitle->setWordWrap(true);
    stubLay->addWidget(m_stubTitle);
    m_stubAuthor = new QLabel(m_stubReader);
    m_stubAuthor->setAlignment(Qt::AlignHCenter);
    stubLay->addWidget(m_stubAuthor);
    m_stubReader->hide();

    m_ribbon = new BookmarkRibbon(m_bookCanvas);
    m_ribbon->setObjectName(QStringLiteral("pageBookmarkRibbon"));
    m_ribbon->hide();

    m_footnotePopup = new QFrame(m_bookCanvas);
    m_footnotePopup->setObjectName(QStringLiteral("footnotePopup"));
    auto *fnLay = new QVBoxLayout(m_footnotePopup);
    fnLay->setContentsMargins(14, 12, 14, 12);
    m_footnoteLabel = new QLabel(m_footnotePopup);
    m_footnoteLabel->setWordWrap(true);
    fnLay->addWidget(m_footnoteLabel);
    m_footnotePopup->hide();

    m_selectionPopover = new QFrame(m_bookCanvas);
    m_selectionPopover->setObjectName(QStringLiteral("selectionPopover"));
    m_selectionPopover->setFixedHeight(38);
    auto *selLay = new QHBoxLayout(m_selectionPopover);
    selLay->setContentsMargins(8, 4, 8, 4);
    selLay->setSpacing(4);
    for (int i = 0; i < 4; ++i) {
        const QString cid = QString::fromLatin1(kColorIds[i]);
        auto *sw = new QToolButton(m_selectionPopover);
        sw->setObjectName(QStringLiteral("highlightSwatch_%1").arg(cid));
        sw->setFixedSize(24, 24);
        sw->setFocusPolicy(Qt::NoFocus);
        sw->setCursor(Qt::PointingHandCursor);
        connect(sw, &QToolButton::clicked, this, [this, cid]() {
            const QString cfi = m_selCfi;
            const QString text = m_selText;
            const QString ch = m_selChapter;
            const double prog = m_selProgress;
            hideSelectionPopover();
            m_backend->addHighlight(cfi, text, cid, QString(), ch, prog);
        });
        selLay->addWidget(sw);
        m_selSwatchBtns[i] = sw;
    }
    auto *selDiv = new QFrame(m_selectionPopover);
    selDiv->setObjectName(QStringLiteral("selDivider"));
    selDiv->setFixedSize(1, 18);
    selLay->addWidget(selDiv);

    m_selNoteBtn = new QToolButton(m_selectionPopover);
    m_selNoteBtn->setObjectName(QStringLiteral("selectionNoteButton"));
    m_selNoteBtn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_selNoteBtn->setFocusPolicy(Qt::NoFocus);
    m_selNoteBtn->setCursor(Qt::PointingHandCursor);
    m_selNoteBtn->setFixedHeight(26);
    connect(m_selNoteBtn, &QToolButton::clicked, this, [this]() {
        const QRectF r = m_selRect;
        const QString cfi = m_backend->addHighlight(m_selCfi, m_selText, m_backend->highlightColor(),
                                                    QString(), m_selChapter, m_selProgress);
        hideSelectionPopover();
        if (!cfi.isEmpty())
            openNoteEditor(cfi, r.x(), r.y(), r.width(), r.height());
    });
    selLay->addWidget(m_selNoteBtn);

    m_selCopyBtn = new QToolButton(m_selectionPopover);
    m_selCopyBtn->setObjectName(QStringLiteral("selectionCopyButton"));
    m_selCopyBtn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_selCopyBtn->setFocusPolicy(Qt::NoFocus);
    m_selCopyBtn->setCursor(Qt::PointingHandCursor);
    m_selCopyBtn->setFixedHeight(26);
    connect(m_selCopyBtn, &QToolButton::clicked, this, [this]() {
        m_backend->copyText(m_selText);
        hideSelectionPopover();
        m_backend->clearReaderSelection();
    });
    selLay->addWidget(m_selCopyBtn);
    m_selectionPopover->hide();

    rightCol->addWidget(m_bookCanvas, 1);

    m_bottomBar = new QFrame(readerPage);
    m_bottomBar->setObjectName(QStringLiteral("bottomBar"));
    m_bottomBar->setFixedHeight(38);
    auto *botLay = new QHBoxLayout(m_bottomBar);
    botLay->setContentsMargins(16, 0, 16, 0);
    botLay->setSpacing(12);
    QFont metaFont = font();
    metaFont.setPixelSize(12);
    m_locationLabel = new QLabel(m_bottomBar);
    m_locationLabel->setFont(metaFont);
    m_locationLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    botLay->addWidget(m_locationLabel);
    m_progressSlider = new QSlider(Qt::Horizontal, m_bottomBar);
    m_progressSlider->setObjectName(QStringLiteral("progressSlider"));
    m_progressSlider->setRange(0, 1000);
    m_progressSlider->setFocusPolicy(Qt::NoFocus);
    connect(m_progressSlider, &QSlider::sliderMoved, this, [this](int v) {
        m_backend->goToFraction(v / 1000.0);
    });
    botLay->addWidget(m_progressSlider, 1);
    m_progressPercent = new QLabel(m_bottomBar);
    m_progressPercent->setObjectName(QStringLiteral("progressPercent"));
    m_progressPercent->setFont(metaFont);
    m_progressPercent->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_progressPercent->setFixedWidth(QFontMetrics(metaFont).horizontalAdvance(QStringLiteral("100%")) + 4);
    botLay->addWidget(m_progressPercent);
    rightCol->addWidget(m_bottomBar);

    readerRow->addLayout(rightCol, 1);
    m_mainStack->addWidget(readerPage);

    m_dropOverlay = new QFrame(central);
    m_dropOverlay->setObjectName(QStringLiteral("dropOverlay"));
    auto *dropLay = new QVBoxLayout(m_dropOverlay);
    m_dropLabel = new QLabel(m_dropOverlay);
    m_dropLabel->setAlignment(Qt::AlignCenter);
    QFont dlf = m_dropLabel->font();
    dlf.setPixelSize(20);
    dlf.setBold(true);
    m_dropLabel->setFont(dlf);
    dropLay->addWidget(m_dropLabel);
    m_dropOverlay->hide();
}

void MainWindow::ensureAppearancePopup() {
    if (m_appearancePopup)
        return;
    m_appearancePopup = new QFrame(centralWidget());
    m_appearancePopup->setObjectName(QStringLiteral("typographyPopup"));
    m_appearancePopup->setFixedWidth(348);

    auto *lay = new QVBoxLayout(m_appearancePopup);
    lay->setContentsMargins(16, 16, 16, 16);
    lay->setSpacing(11);

    auto *hdrRow = new QHBoxLayout();
    m_appTitleLabel = new QLabel(m_appearancePopup);
    QFont atf = m_appTitleLabel->font();
    atf.setPixelSize(13);
    atf.setBold(true);
    m_appTitleLabel->setFont(atf);
    hdrRow->addWidget(m_appTitleLabel, 1);

    auto *stepper = new QFrame(m_appearancePopup);
    stepper->setProperty("segBar", true);
    stepper->setFixedSize(118, 30);
    auto *stepLay = new QHBoxLayout(stepper);
    stepLay->setContentsMargins(2, 2, 2, 2);
    stepLay->setSpacing(0);
    m_decSizeBtn = new QPushButton(QStringLiteral("A−"), stepper);
    m_decSizeBtn->setFocusPolicy(Qt::NoFocus);
    m_decSizeBtn->setCursor(Qt::PointingHandCursor);
    connect(m_decSizeBtn, &QPushButton::clicked, m_backend, &Backend::decreaseFontSize);
    m_resetSizeBtn = new QPushButton(stepper);
    m_resetSizeBtn->setObjectName(QStringLiteral("fontSizeLabel"));
    m_resetSizeBtn->setFixedWidth(38);
    m_resetSizeBtn->setFocusPolicy(Qt::NoFocus);
    m_resetSizeBtn->setCursor(Qt::PointingHandCursor);
    connect(m_resetSizeBtn, &QPushButton::clicked, m_backend, &Backend::resetFontSize);
    m_incSizeBtn = new QPushButton(QStringLiteral("A+"), stepper);
    m_incSizeBtn->setFocusPolicy(Qt::NoFocus);
    m_incSizeBtn->setCursor(Qt::PointingHandCursor);
    connect(m_incSizeBtn, &QPushButton::clicked, m_backend, &Backend::increaseFontSize);
    stepLay->addWidget(m_decSizeBtn, 1);
    stepLay->addWidget(m_resetSizeBtn);
    stepLay->addWidget(m_incSizeBtn, 1);
    hdrRow->addWidget(stepper);
    lay->addLayout(hdrRow);

    auto addSegGroup = [&](QLabel *&titleOut, QPushButton **btns, int count, int barHeight) {
        auto *col = new QVBoxLayout();
        col->setSpacing(5);
        titleOut = new QLabel(m_appearancePopup);
        titleOut->setProperty("sectionLabel", true);
        col->addWidget(titleOut);
        auto *bar = new QFrame(m_appearancePopup);
        bar->setProperty("segBar", true);
        bar->setFixedHeight(barHeight);
        auto *row = new QHBoxLayout(bar);
        row->setContentsMargins(3, 3, 3, 3);
        row->setSpacing(2);
        for (int i = 0; i < count; ++i) {
            auto *b = new QPushButton(bar);
            b->setFocusPolicy(Qt::NoFocus);
            b->setCursor(Qt::PointingHandCursor);
            b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
            row->addWidget(b, 1);
            btns[i] = b;
        }
        col->addWidget(bar);
        lay->addLayout(col);
        return bar;
    };

    addSegGroup(m_fontLabel, m_fontBtns, 4, 34);
    for (int i = 0; i < 4; ++i) {
        const QString fid = QString::fromLatin1(kFontIds[i]);
        m_fontBtns[i]->setObjectName(QStringLiteral("fontButton_%1").arg(fid));
        connect(m_fontBtns[i], &QPushButton::clicked, this, [this, fid]() {
            m_backend->setFontFamily(fid);
        });
    }
    if (auto *barLay = qobject_cast<QHBoxLayout *>(m_fontBtns[0]->parentWidget()->layout())) {
        barLay->setStretch(0, 2);
        barLay->setStretch(1, 2);
        barLay->setStretch(2, 2);
        barLay->setStretch(3, 3);
    }

    addSegGroup(m_spacingLabel, m_spacingBtns, 3, 32);
    for (int i = 0; i < 3; ++i) {
        const QString sid = QString::fromLatin1(kSpacingIds[i]);
        connect(m_spacingBtns[i], &QPushButton::clicked, this, [this, sid]() {
            m_backend->setLineSpacing(sid);
        });
    }

    addSegGroup(m_marginsLabel, m_marginsBtns, 3, 32);
    for (int i = 0; i < 3; ++i) {
        const QString mid = QString::fromLatin1(kMarginIds[i]);
        connect(m_marginsBtns[i], &QPushButton::clicked, this, [this, mid]() {
            m_backend->setMargins(mid);
        });
    }

    auto *divider = new QFrame(m_appearancePopup);
    divider->setProperty("divider", true);
    divider->setFixedHeight(1);
    lay->addWidget(divider);

    addSegGroup(m_layoutLabel, m_layoutBtns, 3, 32);
    m_layoutBtns[0]->setObjectName(QStringLiteral("onePageButton"));
    m_layoutBtns[1]->setObjectName(QStringLiteral("twoPagesButton"));
    m_layoutBtns[2]->setObjectName(QStringLiteral("scrolledButton"));
    connect(m_layoutBtns[0], &QPushButton::clicked, this, [this]() {
        m_backend->setPaginated(true);
        m_backend->setPageColumns(1);
    });
    connect(m_layoutBtns[1], &QPushButton::clicked, this, [this]() {
        m_backend->setPaginated(true);
        m_backend->setPageColumns(2);
    });
    connect(m_layoutBtns[2], &QPushButton::clicked, this, [this]() {
        m_backend->setPaginated(false);
    });

    m_transitionSection = new QWidget(m_appearancePopup);
    auto *trCol = new QVBoxLayout(m_transitionSection);
    trCol->setContentsMargins(0, 0, 0, 0);
    trCol->setSpacing(5);
    m_transitionLabel = new QLabel(m_transitionSection);
    m_transitionLabel->setProperty("sectionLabel", true);
    trCol->addWidget(m_transitionLabel);
    auto *trBar = new QFrame(m_transitionSection);
    trBar->setProperty("segBar", true);
    trBar->setFixedHeight(32);
    auto *trRow = new QHBoxLayout(trBar);
    trRow->setContentsMargins(3, 3, 3, 3);
    trRow->setSpacing(2);
    for (int i = 0; i < 4; ++i) {
        const QString tid = QString::fromLatin1(kTransitionIds[i]);
        auto *b = new QPushButton(trBar);
        b->setFocusPolicy(Qt::NoFocus);
        b->setCursor(Qt::PointingHandCursor);
        b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        connect(b, &QPushButton::clicked, this, [this, tid]() {
            m_backend->setPageTransition(tid);
        });
        trRow->addWidget(b, 1);
        m_transitionBtns[i] = b;
    }
    trCol->addWidget(trBar);
    lay->addWidget(m_transitionSection);

    auto *justRow = new QHBoxLayout();
    m_justifyLabel = new QLabel(m_appearancePopup);
    justRow->addWidget(m_justifyLabel, 1);
    m_justifyToggle = new TogglePill(m_appearancePopup);
    connect(m_justifyToggle, &QPushButton::clicked, m_backend, &Backend::toggleJustify);
    justRow->addWidget(m_justifyToggle);
    lay->addLayout(justRow);

    m_appearancePopup->hide();
    retranslateUi();
    applyTheme();
    updateStyleState();
}

void MainWindow::ensureNotePopup() {
    if (m_notePopover)
        return;
    m_notePopover = new QFrame(m_bookCanvas);
    m_notePopover->setObjectName(QStringLiteral("notePopover"));
    m_notePopover->setFixedWidth(324);

    auto *lay = new QVBoxLayout(m_notePopover);
    lay->setContentsMargins(14, 14, 14, 14);
    lay->setSpacing(10);

    auto *topRow = new QHBoxLayout();
    topRow->setSpacing(4);
    for (int i = 0; i < 4; ++i) {
        const QString cid = QString::fromLatin1(kColorIds[i]);
        auto *sw = new QToolButton(m_notePopover);
        sw->setObjectName(QStringLiteral("editSwatch_%1").arg(cid));
        sw->setFixedSize(26, 26);
        sw->setFocusPolicy(Qt::NoFocus);
        sw->setCursor(Qt::PointingHandCursor);
        connect(sw, &QToolButton::clicked, this, [this, cid]() {
            m_noteColor = cid;
            m_backend->updateHighlight(m_noteCfi, m_noteColor, m_noteField->toPlainText());
            applyTheme();
        });
        topRow->addWidget(sw);
        m_noteSwatchBtns[i] = sw;
    }
    topRow->addStretch(1);
    m_noteDeleteBtn = new QToolButton(m_notePopover);
    m_noteDeleteBtn->setObjectName(QStringLiteral("deleteHighlightButton"));
    m_noteDeleteBtn->setFixedSize(26, 26);
    m_noteDeleteBtn->setFocusPolicy(Qt::NoFocus);
    m_noteDeleteBtn->setCursor(Qt::PointingHandCursor);
    connect(m_noteDeleteBtn, &QToolButton::clicked, this, [this]() {
        m_noteDeleting = true;
        m_backend->removeHighlight(m_noteCfi);
        closeNoteEditor(false);
    });
    topRow->addWidget(m_noteDeleteBtn);
    lay->addLayout(topRow);

    auto *quoteRow = new QHBoxLayout();
    quoteRow->setSpacing(8);
    m_noteQuoteBar = new QFrame(m_notePopover);
    m_noteQuoteBar->setFixedWidth(3);
    quoteRow->addWidget(m_noteQuoteBar);
    m_noteQuoteLabel = new QLabel(m_notePopover);
    m_noteQuoteLabel->setWordWrap(true);
    m_noteQuoteLabel->setMaximumHeight(38);
    quoteRow->addWidget(m_noteQuoteLabel, 1);
    lay->addLayout(quoteRow);

    m_noteField = new QPlainTextEdit(m_notePopover);
    m_noteField->setObjectName(QStringLiteral("noteField"));
    m_noteField->setFixedHeight(92);
    m_noteField->installEventFilter(this);
    lay->addWidget(m_noteField);

    auto *footRow = new QHBoxLayout();
    auto *hint = new QLabel(QStringLiteral("Ctrl+Enter"), m_notePopover);
    hint->setProperty("mutedText", true);
    footRow->addWidget(hint, 1);
    m_noteSaveBtn = new QPushButton(m_notePopover);
    m_noteSaveBtn->setObjectName(QStringLiteral("saveNoteButton"));
    m_noteSaveBtn->setFocusPolicy(Qt::NoFocus);
    m_noteSaveBtn->setCursor(Qt::PointingHandCursor);
    m_noteSaveBtn->setFixedHeight(28);
    connect(m_noteSaveBtn, &QPushButton::clicked, this, [this]() { closeNoteEditor(true); });
    footRow->addWidget(m_noteSaveBtn);
    lay->addLayout(footRow);

    m_notePopover->hide();
    retranslateUi();
    applyTheme();
}

void MainWindow::ensureHelpOverlay() {
    if (m_helpScrim)
        return;
    m_helpScrim = new QWidget(centralWidget());
    m_helpScrim->setObjectName(QStringLiteral("help"));
    auto *scrimLay = new QVBoxLayout(m_helpScrim);
    scrimLay->setAlignment(Qt::AlignCenter);

    m_helpCard = new QFrame(m_helpScrim);
    auto *cardLay = new QVBoxLayout(m_helpCard);
    cardLay->setContentsMargins(20, 20, 20, 20);
    cardLay->setSpacing(7);

    const QVector<QPair<QString, QString>> items = {
        {QStringLiteral("Ctrl+O"), QStringLiteral("Open a book")},
        {QStringLiteral("Space, →, PgDn, J, L"), QStringLiteral("Next page")},
        {QStringLiteral("Shift+Space, ←, PgUp, K, H"), QStringLiteral("Previous page")},
        {QStringLiteral("[, ]"), QStringLiteral("Jump back or forward")},
        {QStringLiteral("T"), QStringLiteral("Show or hide contents")},
        {QStringLiteral("B"), QStringLiteral("Bookmark current page")},
        {QStringLiteral("N"), QStringLiteral("Show or hide highlights")},
        {QStringLiteral("/, Ctrl+F"), QStringLiteral("Search in book")},
        {QStringLiteral("Ctrl+Enter"), QStringLiteral("Save highlight note")},
        {QStringLiteral("A"), QStringLiteral("Reading appearance")},
        {QStringLiteral("+, -, 0 (Ctrl)"), QStringLiteral("Adjust or reset font size")},
        {QStringLiteral("F"), QStringLiteral("Switch font family")},
        {QStringLiteral("M"), QStringLiteral("Toggle paginated or scrolled view")},
        {QStringLiteral("C"), QStringLiteral("Switch between one or two pages")},
        {QStringLiteral("Esc"), QStringLiteral("Close panel or overlay")},
        {QStringLiteral("?"), QStringLiteral("Show or hide the shortcuts")},
        {QStringLiteral("Q, Ctrl+Q"), QStringLiteral("Quit")},
    };

    for (const auto &[keys, actionKey] : items) {
        auto *row = new QHBoxLayout();
        row->setSpacing(24);
        auto *kLbl = new QLabel(keys, m_helpCard);
        kLbl->setFixedWidth(210);
        kLbl->setProperty("accentKey", true);
        QFont kf = kLbl->font();
        kf.setBold(true);
        kLbl->setFont(kf);
        auto *aLbl = new QLabel(m_helpCard);
        row->addWidget(kLbl);
        row->addWidget(aLbl, 1);
        cardLay->addLayout(row);
        m_helpRows.append({aLbl, actionKey});
    }

    scrimLay->addWidget(m_helpCard, 0, Qt::AlignCenter);
    m_helpScrim->hide();
    retranslateUi();
    applyTheme();
}

void MainWindow::setupShortcuts() {
    auto add = [&](const QString &seq, bool needsBook, bool allowWhileTyping, std::function<void()> fn) {
        auto *sc = new QShortcut(QKeySequence(seq), this);
        sc->setContext(Qt::WindowShortcut);
        connect(sc, &QShortcut::activated, this, [this, needsBook, allowWhileTyping, fn = std::move(fn)]() {
            if (!allowWhileTyping && isTyping())
                return;
            if (needsBook && !m_backend->hasBook())
                return;
            fn();
        });
    };

    add(QStringLiteral("?"), false, false, [this]() { toggleHelp(); });
    add(QStringLiteral("Q"), false, false, []() { QCoreApplication::quit(); });
    add(QStringLiteral("Ctrl+Q"), false, true, []() { QCoreApplication::quit(); });
    add(QStringLiteral("Ctrl+O"), false, true, [this]() { m_backend->pickBook(); });
    add(QStringLiteral("Escape"), false, true, [this]() { handleEscape(); });

    add(QStringLiteral("Space"), true, false, [this]() { m_backend->nextPage(); });
    add(QStringLiteral("Shift+Space"), true, false, [this]() { m_backend->prevPage(); });
    add(QStringLiteral("Right"), true, false, [this]() { m_backend->goRight(); });
    add(QStringLiteral("Left"), true, false, [this]() { m_backend->goLeft(); });
    add(QStringLiteral("PgDown"), true, false, [this]() { m_backend->nextPage(); });
    add(QStringLiteral("PgUp"), true, false, [this]() { m_backend->prevPage(); });
    add(QStringLiteral("L"), true, false, [this]() { m_backend->nextPage(); });
    add(QStringLiteral("H"), true, false, [this]() { m_backend->prevPage(); });
    add(QStringLiteral("J"), true, false, [this]() { m_backend->nextPage(); });
    add(QStringLiteral("K"), true, false, [this]() { m_backend->prevPage(); });
    add(QStringLiteral("["), true, false, [this]() { m_backend->goBack(); });
    add(QStringLiteral("]"), true, false, [this]() { m_backend->goForward(); });
    add(QStringLiteral("T"), true, false, [this]() { setSidebarOpen(!sidebarOpen()); });
    add(QStringLiteral("/"), true, false, [this]() { openSearch(); });
    add(QStringLiteral("Ctrl+F"), true, true, [this]() { openSearch(); });
    add(QStringLiteral("B"), true, false, [this]() { m_backend->toggleBookmark(); });
    add(QStringLiteral("N"), true, false, [this]() { toggleHighlights(); });
    add(QStringLiteral("A"), true, false, [this]() { toggleAppearance(); });
    add(QStringLiteral("+"), true, false, [this]() { m_backend->increaseFontSize(); });
    add(QStringLiteral("="), true, false, [this]() { m_backend->increaseFontSize(); });
    add(QStringLiteral("-"), true, false, [this]() { m_backend->decreaseFontSize(); });
    add(QStringLiteral("0"), true, false, [this]() { m_backend->resetFontSize(); });
    add(QStringLiteral("Ctrl++"), true, true, [this]() { m_backend->increaseFontSize(); });
    add(QStringLiteral("Ctrl+="), true, true, [this]() { m_backend->increaseFontSize(); });
    add(QStringLiteral("Ctrl+-"), true, true, [this]() { m_backend->decreaseFontSize(); });
    add(QStringLiteral("Ctrl+0"), true, true, [this]() { m_backend->resetFontSize(); });
    add(QStringLiteral("F"), true, false, [this]() { m_backend->cycleFontFamily(); });
    add(QStringLiteral("M"), true, false, [this]() { m_backend->togglePaginated(); });
    add(QStringLiteral("C"), true, false, [this]() {
        if (m_backend->paginated())
            m_backend->togglePageColumns();
    });
}

void MainWindow::triggerKeySequence(const QString &seqText) {
    const QKeySequence target(seqText);
    for (QShortcut *sc : findChildren<QShortcut *>()) {
        if (sc->key() == target) {
            emit sc->activated();
            return;
        }
    }
}

bool MainWindow::sidebarOpen() const { return m_sidebar && m_sidebar->isVisible(); }
bool MainWindow::appearanceOpen() const { return m_appearancePopup && m_appearancePopup->isVisible(); }
bool MainWindow::notePopupOpen() const { return m_notePopover && m_notePopover->isVisible(); }
bool MainWindow::helpOpen() const { return m_helpScrim && m_helpScrim->isVisible(); }

bool MainWindow::isTyping() const {
    return (m_searchField && m_searchField->isVisible() && m_searchField->hasFocus())
        || (m_highlightSearchField && m_highlightSearchField->isVisible() && m_highlightSearchField->hasFocus())
        || (m_noteField && m_noteField->isVisible() && m_noteField->hasFocus());
}

void MainWindow::setSidebarOpen(bool open) {
    m_sidebar->setVisible(open);
    applyTheme();
    updateOverlayGeometries();
}

void MainWindow::setSidebarTab(int tab) {
    m_sidebarTab = std::clamp(tab, 0, 3);
    m_sidebarStack->setCurrentIndex(m_sidebarTab);
    retranslateUi();
    applyTheme();
}

void MainWindow::openSearch() {
    if (!m_backend->hasBook())
        return;
    setSidebarTab(3);
    setSidebarOpen(true);
    m_searchField->setFocus();
    m_searchField->selectAll();
}

void MainWindow::toggleHighlights() {
    if (!m_backend->hasBook())
        return;
    if (sidebarOpen() && m_sidebarTab == 2) {
        setSidebarOpen(false);
    } else {
        setSidebarTab(2);
        setSidebarOpen(true);
    }
}

void MainWindow::toggleAppearance() {
    if (!m_backend->hasBook())
        return;
    ensureAppearancePopup();
    if (m_appearancePopup->isVisible()) {
        m_appearancePopup->hide();
    } else {
        updateStyleState();
        m_appearancePopup->adjustSize();
        m_appearancePopup->show();
        m_appearancePopup->raise();
        updateOverlayGeometries();
    }
}

void MainWindow::toggleHelp() {
    ensureHelpOverlay();
    if (m_helpScrim->isVisible()) {
        m_helpScrim->hide();
    } else {
        m_helpScrim->show();
        m_helpScrim->raise();
        updateOverlayGeometries();
    }
}

void MainWindow::handleEscape() {
    if (helpOpen()) {
        m_helpScrim->hide();
    } else if (notePopupOpen()) {
        closeNoteEditor(true);
    } else if (appearanceOpen()) {
        m_appearancePopup->hide();
    } else if (!m_readerView->footnoteText().isEmpty()) {
        m_readerView->closeFootnote();
    } else if (m_hasSelection) {
        hideSelectionPopover();
        m_backend->clearReaderSelection();
    } else if (sidebarOpen()) {
        if (m_highlightSearchField && m_highlightSearchField->isVisible() && m_highlightSearchField->hasFocus()
            && !m_highlightSearchField->text().isEmpty()) {
            m_highlightSearchField->clear();
        } else {
            if (m_searchField)
                m_searchField->clearFocus();
            if (m_highlightSearchField)
                m_highlightSearchField->clearFocus();
            setSidebarOpen(false);
        }
    }
}

void MainWindow::showSelectionPopover(const QString &cfi, const QString &text, const QString &chapter,
                                      double progress, double x, double y, double w, double h) {
    if (!m_backend->hasBook() || notePopupOpen())
        return;
    m_selCfi = cfi;
    m_selText = text;
    m_selChapter = chapter;
    m_selProgress = progress;
    m_selRect = QRectF(x, y, w, h);
    m_hasSelection = true;

    m_selectionPopover->adjustSize();
    const int pw = m_selectionPopover->width();
    const int ph = m_selectionPopover->height();
    const int px = std::clamp(static_cast<int>(std::round(x + w * 0.5 - pw * 0.5)),
                              12, std::max(12, m_bookCanvas->width() - pw - 12));
    int py = static_cast<int>(std::round(y - ph - 10));
    if (py < 12)
        py = std::clamp(static_cast<int>(std::round(y + h + 10)),
                        12, std::max(12, m_bookCanvas->height() - ph - 12));
    m_selectionPopover->move(px, py);
    m_selectionPopover->show();
    m_selectionPopover->raise();
}

void MainWindow::hideSelectionPopover() {
    m_hasSelection = false;
    if (m_selectionPopover)
        m_selectionPopover->hide();
}

void MainWindow::openNoteEditor(const QString &cfi, double anchorX, double anchorY, double anchorW, double anchorH) {
    const QVariantMap hl = m_backend->highlightByCfi(cfi);
    if (hl.isEmpty())
        return;
    hideSelectionPopover();
    ensureNotePopup();
    m_noteDeleting = false;
    m_noteCfi = hl.value(QStringLiteral("cfi")).toString();
    m_noteColor = hl.value(QStringLiteral("color")).toString();
    if (m_noteColor.isEmpty())
        m_noteColor = QStringLiteral("yellow");
    m_noteQuoteLabel->setText(hl.value(QStringLiteral("text")).toString());
    m_noteField->setPlainText(hl.value(QStringLiteral("note")).toString());
    applyTheme();
    m_notePopover->adjustSize();

    const int popW = m_notePopover->width();
    const int popH = std::max(210, m_notePopover->height());
    int px = std::max(12, (m_bookCanvas->width() - popW) / 2);
    int py = std::min(48, std::max(12, (m_bookCanvas->height() - popH) / 3));
    if (anchorX >= 0 && anchorY >= 0) {
        px = std::clamp(static_cast<int>(std::round(anchorX + anchorW * 0.5 - popW * 0.5)),
                        12, std::max(12, m_bookCanvas->width() - popW - 12));
        const int below = static_cast<int>(std::round(anchorY + anchorH + 10));
        const int above = static_cast<int>(std::round(anchorY - popH - 10));
        py = (below + popH <= m_bookCanvas->height() - 12)
            ? below
            : std::clamp(above, 12, std::max(12, m_bookCanvas->height() - popH - 12));
    }
    m_notePopover->move(px, py);
    m_notePopover->show();
    m_notePopover->raise();
    m_noteField->setFocus();
    QTextCursor tc = m_noteField->textCursor();
    tc.movePosition(QTextCursor::End);
    m_noteField->setTextCursor(tc);
}

void MainWindow::closeNoteEditor(bool save) {
    if (!m_notePopover || !m_notePopover->isVisible())
        return;
    if (save && !m_noteDeleting && !m_noteCfi.isEmpty())
        m_backend->updateHighlight(m_noteCfi, m_noteColor, m_noteField->toPlainText());
    m_noteField->clearFocus();
    m_notePopover->hide();
    if (m_readerView->isVisible())
        m_readerView->setFocus();
}

void MainWindow::updateBookState() {
    const bool hasBook = m_backend->hasBook();
    const bool stub = m_backend->stubReader();

    if (m_backend->bookPath() != m_lastBookPath) {
        m_lastBookPath = m_backend->bookPath();
        m_locationLabelWidth = 0;
        m_highlightSearchField->clear();
    }

    m_mainStack->setCurrentIndex(hasBook ? 1 : 0);
    m_tocBtn->setVisible(hasBook);
    m_bookmarkBtn->setVisible(hasBook);
    m_highlightsBtn->setVisible(hasBook);
    m_searchBtn->setVisible(hasBook);
    m_typeBtn->setVisible(hasBook);

    m_readerView->setVisible(hasBook && !stub);
    m_stubReader->setVisible(hasBook && stub);
    m_stubTitle->setText(m_backend->bookTitle());
    m_stubAuthor->setText(m_backend->bookAuthor());
    m_stubAuthor->setVisible(!m_backend->bookAuthor().isEmpty());

    setWindowTitle(hasBook && !m_backend->bookTitle().isEmpty()
                       ? m_backend->bookTitle() + QStringLiteral(" — Omaread")
                       : QStringLiteral("Omaread"));

    m_tocList->clear();
    for (const QVariant &entry : m_backend->toc()) {
        const QVariantMap map = entry.toMap();
        const int depth = std::min(map.value(QStringLiteral("depth")).toInt(), 4);
        const QString prefix(depth * 3, QChar(' '));
        auto *item = new QListWidgetItem(prefix + map.value(QStringLiteral("label")).toString(), m_tocList);
        item->setData(Qt::UserRole, map.value(QStringLiteral("href")).toString());
        item->setSizeHint(QSize(0, 34));
    }
    m_tocList->setVisible(m_tocList->count() > 0);
    m_tocEmptyLabel->setVisible(m_tocList->count() == 0);

    updateLocationState();
    updateBookmarksState();
    updateHighlightsList();
    updateSearchState();
    updateOverlayGeometries();
}

void MainWindow::updateLocationState() {
    const bool hasBook = m_backend->hasBook();
    if (hasBook) {
        const QString title = m_backend->chapterTitle().isEmpty()
            ? m_backend->bookTitle()
            : (m_backend->bookTitle() + QStringLiteral("  ·  ") + m_backend->chapterTitle());
        m_headerTitle->setText(title);
        m_headerTitle->setAlignment(Qt::AlignCenter);
    } else {
        m_headerTitle->setText(QStringLiteral("Omaread"));
        m_headerTitle->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    }

    QFont hf = m_headerTitle->font();
    hf.setPixelSize(hasBook ? 14 : 18);
    hf.setBold(!hasBook);
    m_headerTitle->setFont(hf);

    const QString locText = m_backend->locationLabel();
    m_locationLabel->setText(locText);
    m_locationLabel->setVisible(!locText.isEmpty());
    if (!locText.isEmpty()) {
        const QFontMetrics fm(m_locationLabel->font());
        const QString totalPart = locText.contains('/') ? locText.section('/', 1).trimmed() : QString();
        int desired = fm.horizontalAdvance(locText) + 4;
        if (!totalPart.isEmpty()) {
            const int digits = std::max<int>(2, totalPart.size());
            const QString maxNum(digits, QChar('8'));
            const QString sample = QStringLiteral("%1–%1 / %1").arg(maxNum);
            desired = std::max(desired, fm.horizontalAdvance(sample) + 4);
        }
        if (desired > m_locationLabelWidth) {
            m_locationLabelWidth = desired;
            m_locationLabel->setFixedWidth(m_locationLabelWidth);
        } else if (m_locationLabelWidth > 0 && m_locationLabel->width() != m_locationLabelWidth) {
            m_locationLabel->setFixedWidth(m_locationLabelWidth);
        }
    }
    if (!m_progressSlider->isSliderDown())
        m_progressSlider->setValue(static_cast<int>(std::round(m_backend->progress() * 1000.0)));
    const int pct = static_cast<int>(std::round(m_backend->progress() * 100.0));
    m_progressPercent->setText(QLocale().toString(pct) + QStringLiteral("%"));

    updateBookmarksState();
}

void MainWindow::updateBookmarksState() {
    const bool bm = m_backend->bookmarked();
    const QColor ic = bm ? m_theme->accent() : m_theme->foreground();
    m_bookmarkBtn->setIcon(tintedIcon(
        bm ? QStringLiteral(":/icons/bookmark-filled.svg") : QStringLiteral(":/icons/bookmark.svg"),
        ic, 18));
    m_bookmarkBtn->setToolTip(bm ? tr("Bookmarked") : tr("Bookmark"));

    m_bookmarkList->clear();
    for (const QVariant &entry : m_backend->bookmarks()) {
        const QVariantMap map = entry.toMap();
        const int pct = static_cast<int>(std::round(map.value(QStringLiteral("progress")).toDouble() * 100.0));
        auto *item = new QListWidgetItem(
            QStringLiteral("%1   %2%").arg(map.value(QStringLiteral("label")).toString()).arg(pct),
            m_bookmarkList);
        item->setData(Qt::UserRole, map.value(QStringLiteral("cfi")).toString());
        item->setSizeHint(QSize(0, 42));
    }
    m_bookmarkList->setVisible(m_bookmarkList->count() > 0);
    m_bookmarkEmptyLabel->setVisible(m_bookmarkList->count() == 0);

    const bool showRibbon = m_backend->hasBook() && bm
                            && m_backend->currentCfi() != QLatin1String("omaread:cover");
    m_ribbon->setVisible(showRibbon);
    if (showRibbon) {
        updateRibbonGeometry();
        m_ribbon->raise();
    }

    if (m_sidebarTab == 1) {
        m_sidebarCountLabel->setVisible(m_bookmarkList->count() > 0);
        m_sidebarCountLabel->setText(QString::number(m_bookmarkList->count()));
    }
}

void MainWindow::updateHighlightsList() {
    while (m_highlightLayout->count() > 1) {
        QLayoutItem *li = m_highlightLayout->takeAt(0);
        if (li->widget())
            li->widget()->deleteLater();
        delete li;
    }

    const QVariantList all = m_backend->highlights();
    const QString q = m_highlightSearchField->text().trimmed().toLower();
    const QStringList terms = q.isEmpty() ? QStringList() : q.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);

    const QColor bg = m_theme->background();
    const QColor panel = panelColor();
    const QColor border = borderColor();
    const QColor fg = m_theme->foreground();
    const QColor muted = mutedColor();
    const int rad = std::min(4, m_theme->radius());

    m_filteredHighlightCount = 0;
    for (const QVariant &entry : all) {
        const QVariantMap hl = entry.toMap();
        const QString cfi = hl.value(QStringLiteral("cfi")).toString();
        const QString text = hl.value(QStringLiteral("text")).toString();
        const QString note = hl.value(QStringLiteral("note")).toString();
        const QString chapter = hl.value(QStringLiteral("chapter")).toString();
        const QString colorId = hl.value(QStringLiteral("color")).toString();
        const double prog = hl.value(QStringLiteral("progress")).toDouble();

        if (!terms.isEmpty()) {
            const QString hay = (text + " " + note + " " + chapter).toLower();
            bool matched = true;
            for (const QString &t : terms) {
                if (!hay.contains(t)) {
                    matched = false;
                    break;
                }
            }
            if (!matched)
                continue;
        }
        ++m_filteredHighlightCount;

        auto *card = new QFrame(m_highlightContainer);
        card->setCursor(Qt::PointingHandCursor);
        card->setProperty("hlCfi", cfi);
        card->installEventFilter(this);
        card->setStyleSheet(QStringLiteral(
            "QFrame { background: %1; border: 1px solid %2; border-left: 3px solid %3; border-radius: %4px; }"
            "QFrame:hover { background: %5; }"
        ).arg(cssColor(bg), cssColor(border), highlightHex(colorId)).arg(rad).arg(cssColor(border)));

        auto *cLay = new QVBoxLayout(card);
        cLay->setContentsMargins(10, 8, 8, 8);
        cLay->setSpacing(6);

        auto *hdr = new QHBoxLayout();
        hdr->setSpacing(4);
        auto *chLbl = new QLabel(chapter, card);
        chLbl->setStyleSheet(QStringLiteral("border: none; background: transparent; color: %1; font-size: 11px;").arg(cssColor(muted)));
        hdr->addWidget(chLbl, 1);

        auto *pctLbl = new QLabel(QStringLiteral("%1%").arg(static_cast<int>(std::round(prog * 100.0))), card);
        pctLbl->setStyleSheet(QStringLiteral("border: none; background: transparent; color: %1; font-size: 10px;").arg(cssColor(muted)));
        hdr->addWidget(pctLbl);

        auto *editBtn = new QToolButton(card);
        editBtn->setFixedSize(22, 22);
        editBtn->setFocusPolicy(Qt::NoFocus);
        editBtn->setCursor(Qt::PointingHandCursor);
        editBtn->setIcon(tintedIcon(QStringLiteral(":/icons/highlights.svg"), muted, 13));
        editBtn->setToolTip(note.isEmpty() ? tr("Add note") : tr("Edit note"));
        editBtn->setStyleSheet(QStringLiteral("QToolButton { border: none; background: transparent; border-radius: 3px; } QToolButton:hover { background: %1; }").arg(cssColor(panel)));
        connect(editBtn, &QToolButton::clicked, this, [this, cfi]() {
            m_backend->goToTarget(cfi);
            openNoteEditor(cfi, -1, -1, 0, 0);
        });
        hdr->addWidget(editBtn);

        auto *delBtn = new QToolButton(card);
        delBtn->setFixedSize(22, 22);
        delBtn->setFocusPolicy(Qt::NoFocus);
        delBtn->setCursor(Qt::PointingHandCursor);
        delBtn->setIcon(tintedIcon(QStringLiteral(":/icons/trash.svg"), muted, 13));
        delBtn->setToolTip(tr("Delete highlight"));
        delBtn->setStyleSheet(QStringLiteral("QToolButton { border: none; background: transparent; border-radius: 3px; } QToolButton:hover { background: %1; }").arg(cssColor(panel)));
        connect(delBtn, &QToolButton::clicked, this, [this, cfi]() {
            m_backend->removeHighlight(cfi);
        });
        hdr->addWidget(delBtn);
        cLay->addLayout(hdr);

        auto *qLbl = new QLabel(text, card);
        qLbl->setWordWrap(true);
        qLbl->setMaximumHeight(54);
        qLbl->setStyleSheet(QStringLiteral("border: none; background: transparent; color: %1; font-size: 12px;").arg(cssColor(fg)));
        cLay->addWidget(qLbl);

        if (!note.isEmpty()) {
            auto *nBox = new QLabel(note, card);
            nBox->setWordWrap(true);
            nBox->setStyleSheet(QStringLiteral(
                "QLabel { border: none; background: %1; color: %2; font-size: 12px; padding: 6px; border-radius: %3px; }"
            ).arg(cssColor(panel), cssColor(fg)).arg(std::max(2, rad - 1)));
            cLay->addWidget(nBox);
        }

        m_highlightLayout->insertWidget(m_highlightLayout->count() - 1, card);
    }

    m_highlightContainer->setProperty("count", m_filteredHighlightCount);
    m_highlightScroll->setVisible(m_filteredHighlightCount > 0);
    m_highlightEmptyLabel->setVisible(m_filteredHighlightCount == 0);
    m_highlightEmptyLabel->setText(all.isEmpty()
                                       ? tr("Select text in the book to highlight or add a note")
                                       : tr("No matching highlights"));

    if (m_sidebarTab == 2) {
        m_sidebarCountLabel->setVisible(!all.isEmpty());
        m_sidebarCountLabel->setText(q.isEmpty()
                                         ? QString::number(all.size())
                                         : QStringLiteral("%1 / %2").arg(m_filteredHighlightCount).arg(all.size()));
    }
}

void MainWindow::updateSearchState() {
    const QVariantList results = m_backend->searchResults();
    const bool showStatus = m_backend->searching() || !results.isEmpty();
    m_searchStatusLabel->setVisible(showStatus);
    m_searchStatusLabel->setText(m_backend->searching()
                                     ? tr("Searching…")
                                     : tr("%Ln matches", "", results.size()));

    m_searchList->clear();
    for (const QVariant &entry : results) {
        const QVariantMap map = entry.toMap();
        const QString lbl = map.value(QStringLiteral("label")).toString();
        const QString ex = map.value(QStringLiteral("excerpt")).toString();
        auto *item = new QListWidgetItem(lbl.isEmpty() ? ex : (lbl + "\n" + ex), m_searchList);
        item->setData(Qt::UserRole, map.value(QStringLiteral("cfi")).toString());
    }
}

void MainWindow::updateStyleState() {
    QFont stf = m_stubTitle->font();
    stf.setPixelSize(m_backend->fontSize() + 6);
    stf.setBold(true);
    m_stubTitle->setFont(stf);

    updateRibbonGeometry();

    if (!m_appearancePopup)
        return;

    m_resetSizeBtn->setText(QString::number(m_backend->fontSize()));
    m_transitionSection->setVisible(m_backend->paginated());
    m_justifyToggle->setChecked(m_backend->justify());

    const QColor accent = m_theme->accent();
    const QColor accentFg = m_theme->accentForeground();
    const QColor fg = m_theme->foreground();
    const QColor border = borderColor();
    const int r = std::max(0, std::min(3, m_theme->radius() - 1));

    auto styleSeg = [&](QPushButton *b, bool selected, const QString &fontFamily = QString(), int px = 12) {
        if (!fontFamily.isEmpty()) {
            QFont f(fontFamily);
            f.setPixelSize(px);
            b->setFont(f);
        } else {
            QFont f = b->font();
            f.setPixelSize(px);
            b->setFont(f);
        }
        b->setStyleSheet(QStringLiteral(
            "QPushButton { background: %1; color: %2; border: none; border-radius: %3px; padding: 0 4px; }"
            "QPushButton:hover { background: %4; }"
        ).arg(selected ? cssColor(accent) : QStringLiteral("transparent"),
              selected ? cssColor(accentFg) : cssColor(fg))
         .arg(r)
         .arg(selected ? cssColor(accent) : cssColor(border)));
    };

    for (int i = 0; i < 4; ++i) {
        const QString fid = QString::fromLatin1(kFontIds[i]);
        const int sz = (i == 0) ? 13 : (i == 3 ? 11 : 12);
        styleSeg(m_fontBtns[i], m_backend->fontFamily() == fid, m_backend->previewFontFamily(fid), sz);
    }
    for (int i = 0; i < 3; ++i)
        styleSeg(m_spacingBtns[i], m_backend->lineSpacing() == QLatin1String(kSpacingIds[i]));
    for (int i = 0; i < 3; ++i)
        styleSeg(m_marginsBtns[i], m_backend->margins() == QLatin1String(kMarginIds[i]));

    styleSeg(m_layoutBtns[0], m_backend->paginated() && m_backend->pageColumns() == 1);
    styleSeg(m_layoutBtns[1], m_backend->paginated() && m_backend->pageColumns() == 2);
    styleSeg(m_layoutBtns[2], !m_backend->paginated());

    for (int i = 0; i < 4; ++i)
        styleSeg(m_transitionBtns[i], m_backend->pageTransition() == QLatin1String(kTransitionIds[i]));

    m_appearancePopup->adjustSize();
    updateOverlayGeometries();
}

void MainWindow::updateErrorState() {
    const QString msg = m_backend->errorMessage();
    m_errorLabel->setText(msg);
    m_errorBanner->setVisible(!msg.isEmpty());
}

void MainWindow::updateFootnoteState() {
    const QString txt = m_readerView->footnoteText();
    m_footnoteLabel->setText(txt);
    m_footnotePopup->setVisible(!txt.isEmpty());
    if (!txt.isEmpty()) {
        updateOverlayGeometries();
        m_footnotePopup->raise();
    }
}

void MainWindow::updateRibbonGeometry() {
    if (!m_ribbon || !m_bookCanvas)
        return;
    const bool twoPage = m_backend->paginated() && m_backend->pageColumns() == 2
                         && m_bookCanvas->width() > m_bookCanvas->height();
    const bool rtl = QGuiApplication::layoutDirection() == Qt::RightToLeft;
    const int rx = twoPage
        ? (m_bookCanvas->width() - m_ribbon->width()) / 2
        : (rtl ? 32 : std::max(0, m_bookCanvas->width() - m_ribbon->width() - 32));
    m_ribbon->move(rx, 0);
}

void MainWindow::updateOverlayGeometries() {
    if (m_bookCanvas) {
        m_readerView->setGeometry(m_bookCanvas->rect());
        m_stubReader->setGeometry(m_bookCanvas->rect());
        updateRibbonGeometry();

        if (m_footnotePopup->isVisible()) {
            const int fw = std::min(560, std::max(200, m_bookCanvas->width() - 48));
            m_footnotePopup->setFixedWidth(fw);
            m_footnotePopup->adjustSize();
            m_footnotePopup->move((m_bookCanvas->width() - m_footnotePopup->width()) / 2,
                                  std::max(12, m_bookCanvas->height() - m_footnotePopup->height() - 20));
        }
    }

    if (m_highlightSearchField && m_clearHighlightSearchBtn) {
        m_clearHighlightSearchBtn->move(m_highlightSearchField->width() - 28,
                                        (m_highlightSearchField->height() - 22) / 2);
    }

    if (m_appearancePopup) {
        m_appearancePopup->adjustSize();
        const bool rtl = QGuiApplication::layoutDirection() == Qt::RightToLeft;
        const int maxX = std::max(16, centralWidget()->width() - m_appearancePopup->width() - 16);
        int x = rtl ? 16 : maxX;
        if (m_typeBtn && m_typeBtn->isVisible()) {
            const QPoint btnPos = m_typeBtn->mapTo(centralWidget(), QPoint(0, m_typeBtn->height()));
            const int desired = rtl ? btnPos.x() : (btnPos.x() + m_typeBtn->width() - m_appearancePopup->width());
            x = std::clamp(desired, 16, maxX);
        }
        m_appearancePopup->move(x, m_topBar ? (m_topBar->height() + 6) : 54);
    }

    if (m_helpScrim && m_helpScrim->isVisible())
        m_helpScrim->setGeometry(centralWidget()->rect());

    if (m_dropOverlay && m_dropOverlay->isVisible())
        m_dropOverlay->setGeometry(centralWidget()->rect().adjusted(12, 12, -12, -12));
}

void MainWindow::applyTheme() {
    const QColor bg = m_theme->background();
    const QColor fg = m_theme->foreground();
    const QColor accent = m_theme->accent();
    const QColor accentFg = m_theme->accentForeground();
    const QColor panel = panelColor();
    const QColor border = borderColor();
    const QColor muted = mutedColor();
    const QColor red = m_theme->colors().value(QStringLiteral("red"), QColor("#b00020")).value<QColor>();
    const int rad = m_theme->radius();
    const int srad = std::min(4, rad);

    setStyleSheet(QStringLiteral(
        "QMainWindow, QWidget { background: %1; color: %2; }"
        "QFrame#topBar { background: %3; border-bottom: 1px solid %4; }"
        "QFrame#bottomBar { background: %1; border-top: 1px solid %4; }"
        "QFrame#sidebar { background: %3; border-right: 1px solid %4; }"
        "QFrame#errorBanner { background: %5; }"
        "QFrame#errorBanner QLabel, QFrame#errorBanner QPushButton { background: transparent; color: white; border: none; }"
        "QToolButton { background: transparent; color: %2; border: none; border-radius: %6px; }"
        "QToolButton:hover { background: %4; }"
        "QListWidget { background: transparent; border: none; outline: none; color: %2; }"
        "QListWidget::item { padding: 6px 8px; border-radius: %6px; }"
        "QListWidget::item:hover { background: %4; }"
        "QListWidget::item:selected { background: %4; color: %2; }"
        "QLineEdit { background: %1; color: %2; border: 1px solid %4; border-radius: %6px; padding: 0 10px; font-size: 13px; }"
        "QLineEdit:focus { border-color: %7; }"
        "QPlainTextEdit { background: %3; color: %2; border: 1px solid %4; border-radius: %6px; padding: 6px; font-size: 13px; }"
        "QPlainTextEdit:focus { border-color: %7; }"
        "QScrollArea { background: transparent; border: none; }"
        "QScrollBar:vertical { background: transparent; width: 6px; margin: 2px 0; }"
        "QScrollBar::handle:vertical { background: %4; min-height: 24px; border-radius: 3px; }"
        "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; border: none; }"
        "QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: transparent; }"
        "QScrollBar:horizontal { background: transparent; height: 6px; margin: 0 2px; }"
        "QScrollBar::handle:horizontal { background: %4; min-width: 24px; border-radius: 3px; }"
        "QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal { width: 0; border: none; }"
        "QScrollBar::add-page:horizontal, QScrollBar::sub-page:horizontal { background: transparent; }"
        "QSlider::groove:horizontal { height: 4px; background: %4; border-radius: 2px; }"
        "QSlider::sub-page:horizontal { background: %7; border-radius: 2px; }"
        "QSlider::handle:horizontal { width: 12px; height: 12px; margin: -4px 0; border-radius: 6px; background: %7; }"
    ).arg(cssColor(bg), cssColor(fg), cssColor(panel), cssColor(border),
          cssColor(red)).arg(srad).arg(cssColor(accent)));

    m_headerTitle->setStyleSheet(QStringLiteral("background: transparent; color: %1;")
                                     .arg(cssColor(m_backend->hasBook() ? muted : fg)));
    m_emptySubtitle->setStyleSheet(QStringLiteral("color: %1;").arg(cssColor(muted)));
    m_openBtn->setStyleSheet(QStringLiteral(
        "QPushButton { background: %1; color: %2; border: none; border-radius: %3px; padding: 0 22px; font-weight: bold; }"
    ).arg(cssColor(accent), cssColor(accentFg)).arg(rad));
    m_openBtn->setProperty("accentFg", accentFg);

    m_tocBtn->setIcon(tintedIcon(QStringLiteral(":/icons/contents.svg"),
                                 sidebarOpen() ? accent : fg, 18));
    m_highlightsBtn->setIcon(tintedIcon(QStringLiteral(":/icons/highlights.svg"),
                                        (sidebarOpen() && m_sidebarTab == 2) ? accent : fg, 18));
    m_searchBtn->setIcon(tintedIcon(QStringLiteral(":/icons/search.svg"),
                                    (sidebarOpen() && m_sidebarTab == 3) ? accent : fg, 18));

    m_sidebarTabBar->setStyleSheet(QStringLiteral(
        "QFrame { background: %1; border: 1px solid %2; border-radius: %3px; }"
    ).arg(cssColor(bg), cssColor(border)).arg(srad));

    const QString tabIcons[4] = {
        QStringLiteral(":/icons/contents.svg"),
        QStringLiteral(":/icons/bookmark.svg"),
        QStringLiteral(":/icons/highlights.svg"),
        QStringLiteral(":/icons/search.svg"),
    };
    for (int i = 0; i < 4; ++i) {
        const bool sel = (m_sidebarTab == i);
        m_sidebarTabBtns[i]->setIcon(tintedIcon(tabIcons[i], sel ? accentFg : fg, 16));
        m_sidebarTabBtns[i]->setStyleSheet(QStringLiteral(
            "QToolButton { background: %1; border: none; border-radius: %2px; }"
            "QToolButton:hover { background: %3; }"
        ).arg(sel ? cssColor(accent) : QStringLiteral("transparent"))
         .arg(std::max(0, srad - 1))
         .arg(sel ? cssColor(accent) : cssColor(border)));
    }

    m_sidebarHeaderLabel->setStyleSheet(QStringLiteral("background: transparent; color: %1;").arg(cssColor(fg)));
    m_sidebarCountLabel->setStyleSheet(QStringLiteral("background: transparent; color: %1; font-size: 11px;").arg(cssColor(muted)));
    m_tocEmptyLabel->setStyleSheet(QStringLiteral("background: transparent; color: %1;").arg(cssColor(muted)));
    m_bookmarkEmptyLabel->setStyleSheet(QStringLiteral("background: transparent; color: %1;").arg(cssColor(muted)));
    m_highlightEmptyLabel->setStyleSheet(QStringLiteral("background: transparent; color: %1;").arg(cssColor(muted)));
    m_searchStatusLabel->setStyleSheet(QStringLiteral("background: transparent; color: %1; font-size: 12px;").arg(cssColor(muted)));
    m_locationLabel->setStyleSheet(QStringLiteral("background: transparent; color: %1; font-size: 12px;").arg(cssColor(muted)));
    m_progressPercent->setStyleSheet(QStringLiteral("background: transparent; color: %1; font-size: 12px;").arg(cssColor(muted)));
    m_stubAuthor->setStyleSheet(QStringLiteral("background: transparent; color: %1;").arg(cssColor(muted)));
    m_highlightContainer->setStyleSheet(QStringLiteral("background: transparent;"));

    m_ribbon->setRibbonColor(accent);

    m_footnotePopup->setStyleSheet(QStringLiteral(
        "QFrame#footnotePopup { background: %1; border: 1px solid %2; border-radius: %3px; }"
        "QFrame#footnotePopup QLabel { background: transparent; color: %4; font-size: 14px; }"
    ).arg(cssColor(bg), cssColor(border)).arg(std::max(4, std::min(6, rad))).arg(cssColor(fg)));

    m_selectionPopover->setStyleSheet(QStringLiteral(
        "QFrame#selectionPopover { background: %1; border: 1px solid %2; border-radius: %3px; }"
        "QFrame#selDivider { background: %2; border: none; }"
    ).arg(cssColor(bg), cssColor(border)).arg(std::max(4, std::min(8, rad))));

    for (int i = 0; i < 4; ++i) {
        const QString hex = highlightHex(QString::fromLatin1(kColorIds[i]));
        m_selSwatchBtns[i]->setStyleSheet(QStringLiteral(
            "QToolButton { background: %1; border: 2px solid %2; border-radius: 10px; margin: 2px; }"
            "QToolButton:hover { border-color: %3; }"
        ).arg(hex, cssColor(bg), cssColor(fg)));
    }
    m_selNoteBtn->setIcon(tintedIcon(QStringLiteral(":/icons/highlights.svg"), fg, 13));
    m_selCopyBtn->setIcon(tintedIcon(QStringLiteral(":/icons/copy.svg"), fg, 13));

    QColor dropBg = bg;
    dropBg.setAlphaF(0.88);
    m_dropOverlay->setStyleSheet(QStringLiteral(
        "QFrame#dropOverlay { background: %1; border: 2px solid %2; border-radius: %3px; }"
        "QFrame#dropOverlay QLabel { background: transparent; color: %4; }"
    ).arg(cssColor(dropBg), cssColor(accent)).arg(rad).arg(cssColor(fg)));

    if (m_appearancePopup) {
        m_appearancePopup->setStyleSheet(QStringLiteral(
            "QFrame#typographyPopup { background: %1; border: 1px solid %2; border-radius: %3px; }"
            "QFrame[segBar=\"true\"] { background: %4; border: 1px solid %2; border-radius: %5px; }"
            "QFrame[divider=\"true\"] { background: %2; border: none; }"
            "QLabel[sectionLabel=\"true\"] { background: transparent; color: %6; font-size: 11px; }"
            "QLabel { background: transparent; color: %7; }"
        ).arg(cssColor(bg), cssColor(border)).arg(rad).arg(cssColor(panel)).arg(srad)
         .arg(cssColor(muted), cssColor(fg)));
        const QString stepBtnStyle = QStringLiteral(
            "QPushButton { background: transparent; color: %1; border: none; border-radius: %2px; font-weight: bold; font-size: 11px; }"
            "QPushButton:hover { background: %3; }"
        ).arg(cssColor(fg)).arg(std::max(0, srad - 1)).arg(cssColor(border));
        m_decSizeBtn->setStyleSheet(stepBtnStyle);
        m_resetSizeBtn->setStyleSheet(stepBtnStyle);
        m_incSizeBtn->setStyleSheet(stepBtnStyle);
        m_justifyToggle->setPaletteColors(accent, accentFg, panel, border, muted);
        updateStyleState();
    }

    if (m_notePopover) {
        m_notePopover->setStyleSheet(QStringLiteral(
            "QFrame#notePopover { background: %1; border: 1px solid %2; border-radius: %3px; }"
            "QLabel[mutedText=\"true\"] { background: transparent; color: %4; font-size: 11px; }"
        ).arg(cssColor(bg), cssColor(border)).arg(rad).arg(cssColor(muted)));
        for (int i = 0; i < 4; ++i) {
            const QString cid = QString::fromLatin1(kColorIds[i]);
            const bool sel = (m_noteColor == cid);
            m_noteSwatchBtns[i]->setStyleSheet(QStringLiteral(
                "QToolButton { background: %1; border: 2px solid %2; border-radius: 10px; margin: 2px; }"
            ).arg(highlightHex(cid), sel ? cssColor(fg) : cssColor(bg)));
        }
        m_noteDeleteBtn->setIcon(tintedIcon(QStringLiteral(":/icons/trash.svg"), muted, 15));
        m_noteQuoteBar->setStyleSheet(QStringLiteral("background: %1; border: none; border-radius: 1px;")
                                          .arg(highlightHex(m_noteColor)));
        m_noteQuoteLabel->setStyleSheet(QStringLiteral("background: transparent; color: %1; font-size: 12px;")
                                            .arg(cssColor(muted)));
        m_noteSaveBtn->setStyleSheet(QStringLiteral(
            "QPushButton { background: %1; color: %2; border: none; border-radius: %3px; padding: 0 14px; font-weight: bold; font-size: 12px; }"
        ).arg(cssColor(accent), cssColor(accentFg)).arg(std::max(2, srad - 1)));
    }

    if (m_helpScrim) {
        QColor scrim = m_theme->light() ? fg : QColor(0, 0, 0);
        scrim.setAlphaF(m_theme->light() ? 0.22 : 0.55);
        m_helpScrim->setStyleSheet(QStringLiteral("QWidget#help { background: %1; }").arg(cssColor(scrim)));
        m_helpCard->setStyleSheet(QStringLiteral(
            "QFrame { background: %1; border: 1px solid %2; border-radius: %3px; }"
            "QLabel { background: transparent; color: %4; border: none; }"
            "QLabel[accentKey=\"true\"] { color: %5; }"
        ).arg(cssColor(bg), cssColor(border)).arg(rad).arg(cssColor(fg), cssColor(accent)));
    }

    updateBookmarksState();
    updateHighlightsList();
}

void MainWindow::retranslateUi() {
    m_tocBtn->setToolTip(tr("Contents"));
    m_highlightsBtn->setToolTip(tr("Highlights"));
    m_searchBtn->setToolTip(tr("Search"));
    m_typeBtn->setText(tr("Aa"));
    m_dismissErrorBtn->setText(tr("Dismiss"));

    m_emptyTitle->setText(tr("Drop a book here"));
    m_emptySubtitle->setText(tr("Drag an EPUB, MOBI, AZW3, FB2, or CBZ file onto this window, or press Ctrl+O."));
    m_openBtn->setText(tr("Open Book"));
    m_dropLabel->setText(tr("Drop to open book"));

    m_sidebarTabBtns[0]->setToolTip(tr("Contents"));
    m_sidebarTabBtns[1]->setToolTip(tr("Bookmarks"));
    m_sidebarTabBtns[2]->setToolTip(tr("Highlights"));
    m_sidebarTabBtns[3]->setToolTip(tr("Search"));

    const QString headers[4] = {tr("Contents"), tr("Bookmarks"), tr("Highlights"), tr("Search")};
    m_sidebarHeaderLabel->setText(headers[m_sidebarTab]);
    m_sidebarCountLabel->setVisible(
        (m_sidebarTab == 1 && m_bookmarkList->count() > 0)
        || (m_sidebarTab == 2 && !m_backend->highlights().isEmpty()));
    if (m_sidebarTab == 1)
        m_sidebarCountLabel->setText(QString::number(m_bookmarkList->count()));
    else if (m_sidebarTab == 2) {
        const int total = m_backend->highlights().size();
        m_sidebarCountLabel->setText(m_highlightSearchField->text().trimmed().isEmpty()
                                         ? QString::number(total)
                                         : QStringLiteral("%1 / %2").arg(m_filteredHighlightCount).arg(total));
    }

    m_tocEmptyLabel->setText(tr("No table of contents"));
    m_bookmarkEmptyLabel->setText(tr("Press B to bookmark this page"));
    m_highlightSearchField->setPlaceholderText(tr("Search highlights"));
    m_searchField->setPlaceholderText(tr("Search in book"));

    for (int i = 0; i < 4; ++i)
        m_selSwatchBtns[i]->setToolTip(highlightLabel(QString::fromLatin1(kColorIds[i])));
    m_selNoteBtn->setText(tr("Note"));
    m_selCopyBtn->setText(tr("Copy"));

    if (m_appearancePopup) {
        m_appTitleLabel->setText(tr("Reading appearance"));
        m_fontLabel->setText(tr("Font"));
        m_fontBtns[0]->setText(tr("Serif"));
        m_fontBtns[1]->setText(tr("Sans"));
        m_fontBtns[2]->setText(tr("Mono"));
        m_fontBtns[3]->setText(tr("Dyslexic"));
        m_spacingLabel->setText(tr("Line spacing"));
        m_spacingBtns[0]->setText(tr("Tight"));
        m_spacingBtns[1]->setText(tr("Normal"));
        m_spacingBtns[2]->setText(tr("Wide"));
        m_marginsLabel->setText(tr("Margins"));
        m_marginsBtns[0]->setText(tr("Narrow"));
        m_marginsBtns[1]->setText(tr("Normal"));
        m_marginsBtns[2]->setText(tr("Wide"));
        m_layoutLabel->setText(tr("Layout"));
        m_layoutBtns[0]->setText(tr("1 page"));
        m_layoutBtns[1]->setText(tr("2 pages"));
        m_layoutBtns[2]->setText(tr("Scrolled"));
        m_transitionLabel->setText(tr("Page transition"));
        m_transitionBtns[0]->setText(tr("None"));
        m_transitionBtns[1]->setText(tr("Fade"));
        m_transitionBtns[2]->setText(tr("Swipe"));
        m_transitionBtns[3]->setText(tr("Curl"));
        m_justifyLabel->setText(tr("Justify text"));
    }

    if (m_notePopover) {
        for (int i = 0; i < 4; ++i)
            m_noteSwatchBtns[i]->setToolTip(highlightLabel(QString::fromLatin1(kColorIds[i])));
        m_noteDeleteBtn->setToolTip(tr("Delete highlight"));
        m_noteField->setPlaceholderText(tr("Add a note…"));
        m_noteSaveBtn->setText(tr("Save"));
    }

    if (m_helpScrim) {
        const QHash<QString, QString> trMap = {
            {QStringLiteral("Open a book"), tr("Open a book")},
            {QStringLiteral("Next page"), tr("Next page")},
            {QStringLiteral("Previous page"), tr("Previous page")},
            {QStringLiteral("Jump back or forward"), tr("Jump back or forward")},
            {QStringLiteral("Show or hide contents"), tr("Show or hide contents")},
            {QStringLiteral("Bookmark current page"), tr("Bookmark current page")},
            {QStringLiteral("Show or hide highlights"), tr("Show or hide highlights")},
            {QStringLiteral("Search in book"), tr("Search in book")},
            {QStringLiteral("Save highlight note"), tr("Save highlight note")},
            {QStringLiteral("Reading appearance"), tr("Reading appearance")},
            {QStringLiteral("Adjust or reset font size"), tr("Adjust or reset font size")},
            {QStringLiteral("Switch font family"), tr("Switch font family")},
            {QStringLiteral("Toggle paginated or scrolled view"), tr("Toggle paginated or scrolled view")},
            {QStringLiteral("Switch between one or two pages"), tr("Switch between one or two pages")},
            {QStringLiteral("Close panel or overlay"), tr("Close panel or overlay")},
            {QStringLiteral("Show or hide the shortcuts"), tr("Show or hide the shortcuts")},
            {QStringLiteral("Quit"), tr("Quit")},
        };
        for (const auto &[lbl, key] : m_helpRows)
            lbl->setText(trMap.value(key, key));
    }

    updateBookmarksState();
    updateHighlightsList();
    updateSearchState();
}

void MainWindow::resizeEvent(QResizeEvent *event) {
    QMainWindow::resizeEvent(event);
    updateOverlayGeometries();
}

void MainWindow::dragEnterEvent(QDragEnterEvent *event) {
    const QMimeData *mime = event->mimeData();
    if (mime && (mime->hasUrls() || mime->hasText() || mime->hasFormat(QStringLiteral("text/uri-list")))) {
        event->acceptProposedAction();
        m_dropOverlay->show();
        m_dropOverlay->raise();
        updateOverlayGeometries();
    }
}

void MainWindow::dragLeaveEvent(QDragLeaveEvent *) {
    m_dropOverlay->hide();
}

void MainWindow::dropEvent(QDropEvent *event) {
    m_dropOverlay->hide();
    const QMimeData *mime = event->mimeData();
    if (!mime)
        return;
    const QString uriList = mime->hasFormat(QStringLiteral("text/uri-list"))
        ? QString::fromUtf8(mime->data(QStringLiteral("text/uri-list")))
        : QString();
    if (m_backend->openDroppedData(mime->urls(), uriList, mime->hasText() ? mime->text() : QString()))
        event->acceptProposedAction();
}

bool MainWindow::eventFilter(QObject *watched, QEvent *event) {
    if (event->type() == QEvent::Resize
        && (watched == m_bookCanvas || watched == m_highlightSearchField)) {
        updateOverlayGeometries();
        return false;
    }

    if (event->type() == QEvent::KeyPress) {
        auto *ke = static_cast<QKeyEvent *>(event);
        if (watched == m_searchField && ke->key() == Qt::Key_Escape) {
            m_searchField->clearFocus();
            setSidebarOpen(false);
            return true;
        }
        if (watched == m_highlightSearchField && ke->key() == Qt::Key_Escape) {
            if (!m_highlightSearchField->text().isEmpty()) {
                m_highlightSearchField->clear();
            } else {
                m_highlightSearchField->clearFocus();
                setSidebarOpen(false);
            }
            return true;
        }
        if (watched == m_noteField) {
            if (ke->key() == Qt::Key_Escape) {
                closeNoteEditor(true);
                return true;
            }
            if ((ke->modifiers() & Qt::ControlModifier)
                && (ke->key() == Qt::Key_Return || ke->key() == Qt::Key_Enter)) {
                closeNoteEditor(true);
                return true;
            }
        }
    }

    if (event->type() == QEvent::MouseButtonPress) {
        auto *me = static_cast<QMouseEvent *>(event);
        if (watched && watched->property("hlCfi").isValid()) {
            m_backend->goToTarget(watched->property("hlCfi").toString());
            return true;
        }
        if (auto *w = qobject_cast<QWidget *>(watched)) {
            if (helpOpen() && !m_helpCard->isAncestorOf(w) && w != m_helpCard) {
                m_helpScrim->hide();
                return true;
            }
            if (appearanceOpen() && !m_appearancePopup->isAncestorOf(w) && w != m_appearancePopup && w != m_typeBtn)
                m_appearancePopup->hide();
            if (notePopupOpen() && !m_notePopover->isAncestorOf(w) && w != m_notePopover)
                closeNoteEditor(true);
        }
        Q_UNUSED(me);
    }

    return QMainWindow::eventFilter(watched, event);
}
