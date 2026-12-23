#pragma once

#include <QHash>
#include <QImage>
#include <QPointF>
#include <QRectF>
#include <QSizeF>
#include <QString>
#include <QVariantAnimation>
#include <QVector>
#include <QWidget>
#include <functional>
#include <memory>

#include "backend.h"
#include "theme.h"

class Book;

namespace litehtml {
class document;
}

class ReaderView : public QWidget {
    Q_OBJECT

public:
    explicit ReaderView(QWidget *parent = nullptr);
    ~ReaderView() override;

    Backend *backend() const { return m_backend; }
    void setBackend(Backend *backend);

    Theme *theme() const { return m_theme; }
    void setTheme(Theme *theme);

    QString footnoteText() const { return m_footnoteText; }
    void closeFootnote();
    QRectF canvasRectForText(const QString &needle) const;
    QRectF firstImageCanvasRect() const;

signals:
    void footnoteChanged();

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;

private:
    struct TextRun {
        int charStart = 0;
        int charEnd = 0;
        QRectF rect;
        QString text;
        QFont font;
    };

    struct PageSlice {
        double yStart = 0.0;
        double yEnd = 0.0;
    };

    struct BorderBand {
        QRectF rect;
        bool hasTop = false;
        bool hasBottom = false;
    };

    struct HighlightSpan {
        QString cfi;
        int section = -1;
        int charStart = 0;
        int charEnd = 0;
        QString color;
        bool hasNote = false;
        QString text;
        QString prefix;
        QString suffix;
    };

    struct LegacyHighlight {
        QString cfi;
        QString text;
        QString color;
        bool hasNote = false;
        double progress = -1.0;
    };

    struct HistoryEntry {
        bool cover = false;
        int section = 0;
        int charOffset = 0;
    };

    struct LayoutMetrics {
        double padX = 48.0;
        double padY = 36.0;
        double gutter = 56.0;
        double colWidth = 600.0;
        double pageHeight = 600.0;
        bool twoPage = false;
        double leftColX = 48.0;
        double rightColX = 680.0;
    };

    class Container;

    void openBookFromBackend();
    void closeBook();
    void navigate(const QString &action);
    void goToTarget(const QString &target);
    void goToFraction(double fraction);
    void runSearch(const QString &query);
    void clearSearch();
    void syncHighlights();
    void clearSelection();

    void loadSection(int sectionIndex, int targetCharOffset, bool snapToEnd, const QString &fragmentId = QString());
    void relayoutSection(int preserveCharOffset);
    void computePageBreaks();
    LayoutMetrics computeMetrics() const;
    int estimatedPagesForSection(int secIdx, const LayoutMetrics &m) const;
    bool fixedLayoutTransform(QPointF *offsetOut, double *scaleOut) const;
    void resolveLegacyHighlightsForCurrentSection();
    QString buildMasterCss() const;
    QString buildUserCss(double maxImgHeight) const;
    QString resolvedFontFamily() const;

    void renderCurrentFrame(QPainter *painter);
    void paintColumn(QPainter *painter, double colX, double padY, double yStart, double yEnd, double colW);
    void startTransition(int direction, const std::function<void()> &mutate);
    void stopTransition();
    QImage captureFrame();

    void reportRelocate();
    void pushHistory();
    int currentTopCharOffset() const;
    int pageForCharOffset(int charOffset) const;
    int pageForY(double y) const;
    QVector<QRectF> rectsForCharRange(int charStart, int charEnd) const;
    bool canvasToDoc(const QPointF &canvasPt, QPointF *docPtOut, int *slotOut) const;
    QRectF docRectToCanvas(const QRectF &docRect, int slot) const;
    int charOffsetAtDocPoint(const QPointF &docPt) const;
    QRectF selectionCanvasBox(int charStart, int charEnd) const;
    QString extractRangeText(int charStart, int charEnd) const;
    QString hitTestHighlight(const QPointF &docPt, QRectF *boxOut) const;
    void handleAnchorActivated(const QString &url, bool isNoteRef);

    static bool parseLocationToken(const QString &token, int *sectionOut, int *startOut, int *endOut);
    static QString makeLocationToken(int section, int charOffset);
    static QString makeHighlightToken(int section, int charStart, int charEnd);

    Backend *m_backend = nullptr;
    Theme *m_theme = nullptr;
    std::shared_ptr<Book> m_book;
    std::unique_ptr<Container> m_container;
    std::shared_ptr<litehtml::document> m_doc;

    QImage m_coverImage;
    QImage m_currentImagePage;
    QImage m_secondImagePage;
    int m_secondImageSection = -1;
    bool m_fixedSection = false;
    QSizeF m_fixedSize;
    bool m_showingCover = false;
    int m_sectionIndex = -1;
    int m_pageIndex = 0;
    double m_scrollY = 0.0;
    double m_docHeight = 0.0;

    QString m_sectionPlainText;
    QVector<TextRun> m_runs;
    QVector<QRectF> m_imageRects;
    QVector<BorderBand> m_borderRects;
    QVector<PageSlice> m_pages;
    QVector<HighlightSpan> m_highlights;
    QVector<LegacyHighlight> m_legacyHighlights;
    QVector<QPair<int, int>> m_searchMatchesInSection;

    QVector<HistoryEntry> m_history;
    int m_historyPos = -1;

    bool m_dragging = false;
    bool m_justDoubleClicked = false;
    int m_selAnchor = -1;
    int m_selActive = -1;
    QPointF m_pressCanvasPos;
    QString m_footnoteText;

    QVariantAnimation m_transitionAnim;
    bool m_transitionActive = false;
    QString m_transitionMode;
    int m_transitionDir = 1;
    bool m_transitionTwoPage = false;
    double m_transitionProgress = 0.0;
    QImage m_prevSnapshot;
    QImage m_nextSnapshot;

    qint64 m_lastWheelMs = 0;
    QString m_activeSearchQuery;
};
