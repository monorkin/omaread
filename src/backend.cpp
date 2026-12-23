#include "backend.h"

#include <QClipboard>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QFontDatabase>
#include <QFontInfo>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrl>
#include <algorithm>
#include <cmath>

#include "filepicker.h"

namespace {
QString defaultStatePath() {
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return dir + QStringLiteral("/state.json");
}

QString normalizeLocalPath(const QString &pathOrUrl) {
    const QUrl url(pathOrUrl);
    if (url.isLocalFile())
        return QFileInfo(url.toLocalFile()).absoluteFilePath();
    return QFileInfo(pathOrUrl).absoluteFilePath();
}

bool isValidHighlightColor(const QString &color) {
    return color == QStringLiteral("yellow") || color == QStringLiteral("green")
        || color == QStringLiteral("blue") || color == QStringLiteral("pink");
}

void ensureDyslexicFontsLoaded() {
    static bool loaded = false;
    if (loaded)
        return;
    loaded = true;
    QFontDatabase::addApplicationFont(QStringLiteral(":/fonts/opendyslexic-regular.ttf"));
    QFontDatabase::addApplicationFont(QStringLiteral(":/fonts/opendyslexic-bold.ttf"));
    QFontDatabase::addApplicationFont(QStringLiteral(":/fonts/opendyslexic-italic.ttf"));
    QFontDatabase::addApplicationFont(QStringLiteral(":/fonts/opendyslexic-bold-italic.ttf"));
}

void sortHighlightsInBookOrder(QVariantList &list) {
    std::stable_sort(list.begin(), list.end(), [](const QVariant &a, const QVariant &b) {
        const QVariantMap ma = a.toMap();
        const QVariantMap mb = b.toMap();
        const double pa = ma.value(QStringLiteral("progress")).toDouble();
        const double pb = mb.value(QStringLiteral("progress")).toDouble();
        if (std::abs(pa - pb) > 1e-6)
            return pa < pb;
        return ma.value(QStringLiteral("createdAt")).toLongLong()
             < mb.value(QStringLiteral("createdAt")).toLongLong();
    });
}
}

Backend::Backend(FilePicker *filePicker, const QString &statePath, QObject *parent)
    : QObject(parent)
    , m_filePicker(filePicker)
    , m_statePath(statePath.isEmpty() ? defaultStatePath() : statePath) {
    loadState();

    if (m_filePicker) {
        connect(m_filePicker, &FilePicker::openSelected, this, [this](const QUrl &url) {
            openFile(url.isLocalFile() ? url.toLocalFile() : url.toString());
        });
        connect(m_filePicker, &FilePicker::failed, this, [this](const QString &message) {
            setError(message);
        });
    }
}

bool Backend::isSupportedBookPath(const QString &path) {
    const QString lower = path.toLower();
    static const QStringList extensions = {
        QStringLiteral(".epub"),
        QStringLiteral(".mobi"),
        QStringLiteral(".azw"),
        QStringLiteral(".azw3"),
        QStringLiteral(".kf8"),
        QStringLiteral(".fb2"),
        QStringLiteral(".fb2.zip"),
        QStringLiteral(".fbz"),
        QStringLiteral(".cbz"),
    };
    for (const QString &ext : extensions) {
        if (lower.endsWith(ext))
            return true;
    }
    return false;
}

bool Backend::bookmarked() const {
    if (m_currentCfi.isEmpty())
        return false;
    for (const QVariant &entry : m_bookmarks) {
        if (entry.toMap().value(QStringLiteral("cfi")).toString() == m_currentCfi)
            return true;
    }
    return false;
}

void Backend::setFontSize(int size) {
    const int clamped = std::clamp(size, 12, 36);
    if (m_fontSize == clamped)
        return;
    m_fontSize = clamped;
    saveState();
    emit styleChanged();
}

void Backend::setLineSpacing(const QString &spacing) {
    if (spacing != QStringLiteral("tight") && spacing != QStringLiteral("normal")
        && spacing != QStringLiteral("wide"))
        return;
    if (m_lineSpacing == spacing)
        return;
    m_lineSpacing = spacing;
    saveState();
    emit styleChanged();
}

void Backend::setMargins(const QString &margins) {
    if (margins != QStringLiteral("narrow") && margins != QStringLiteral("normal")
        && margins != QStringLiteral("wide"))
        return;
    if (m_margins == margins)
        return;
    m_margins = margins;
    saveState();
    emit styleChanged();
}

void Backend::setFontFamily(const QString &family) {
    if (family != QStringLiteral("serif") && family != QStringLiteral("sans")
        && family != QStringLiteral("mono") && family != QStringLiteral("dyslexic"))
        return;
    if (family == QStringLiteral("dyslexic"))
        ensureDyslexicFontsLoaded();
    if (m_fontFamily == family)
        return;
    m_fontFamily = family;
    saveState();
    emit styleChanged();
}

void Backend::setPaginated(bool paginated) {
    if (m_paginated == paginated)
        return;
    m_paginated = paginated;
    saveState();
    emit styleChanged();
}

void Backend::setPageColumns(int columns) {
    const int clamped = columns <= 1 ? 1 : 2;
    if (m_pageColumns == clamped)
        return;
    m_pageColumns = clamped;
    saveState();
    emit styleChanged();
}

void Backend::setPageTransition(const QString &transition) {
    if (transition != QStringLiteral("none") && transition != QStringLiteral("fade")
        && transition != QStringLiteral("swipe") && transition != QStringLiteral("curl"))
        return;
    if (m_pageTransition == transition)
        return;
    m_pageTransition = transition;
    saveState();
    emit styleChanged();
}

void Backend::setJustify(bool justify) {
    if (m_justify == justify)
        return;
    m_justify = justify;
    saveState();
    emit styleChanged();
}

void Backend::setHighlightColor(const QString &color) {
    if (!isValidHighlightColor(color) || m_highlightColor == color)
        return;
    m_highlightColor = color;
    saveState();
    emit styleChanged();
}

void Backend::setStubReader(bool stub) {
    if (m_stubReader == stub)
        return;
    m_stubReader = stub;
    emit stubReaderChanged();
}

void Backend::pickBook() {
    if (!m_filePicker) {
        setError(tr("No file picker is available."));
        return;
    }
    m_filePicker->openBook();
}

bool Backend::openFile(const QString &pathOrUrl) {
    const QString path = normalizeLocalPath(pathOrUrl);
    const QFileInfo info(path);
    if (!info.exists() || !info.isFile()) {
        setError(tr("Could not open %1: file not found.")
                     .arg(info.fileName().isEmpty() ? pathOrUrl : info.fileName()));
        return false;
    }
    if (!isSupportedBookPath(path)) {
        setError(tr("Unsupported book format: %1").arg(info.fileName()));
        return false;
    }

    dismissError();

    const QVariantMap saved = m_positionsByBook.value(path).toMap();
    m_bookPath = path;
    m_bookTitle = info.completeBaseName();
    m_bookAuthor.clear();
    m_currentCfi = saved.value(QStringLiteral("cfi")).toString();
    m_progress = saved.value(QStringLiteral("progress")).toDouble();
    m_chapterTitle.clear();
    m_locationLabel.clear();
    m_canGoBack = false;
    m_canGoForward = false;
    m_toc.clear();
    m_searchResults.clear();
    m_searching = false;

    m_loading = !m_stubReader;
    reloadCurrentBookmarks();
    reloadCurrentHighlights();

    emit bookChanged();
    emit loadingChanged();
    emit locationChanged();
    emit tocChanged();
    emit bookmarksChanged();
    emit highlightsChanged();
    emit searchChanged();
    emit selectionCleared();

    if (!m_stubReader)
        emit readerOpenRequested(m_bookPath, m_currentCfi);
    return true;
}

bool Backend::openDroppedData(const QList<QUrl> &urls, const QString &uriList,
                              const QString &plainText) {
    auto extractFromLines = [](const QString &text) -> QStringList {
        QStringList out;
        for (const QString &rawLine : text.split('\n', Qt::SkipEmptyParts)) {
            const QString line = rawLine.trimmed();
            if (line.isEmpty() || line.startsWith('#'))
                continue;
            out.append(line);
        }
        return out;
    };

    QStringList candidates;
    for (const QUrl &url : urls) {
        if (url.isLocalFile())
            candidates.append(url.toLocalFile());
        else if (!url.isEmpty())
            candidates.append(url.toString());
    }
    if (candidates.isEmpty() && !uriList.isEmpty())
        candidates.append(extractFromLines(uriList));
    if (candidates.isEmpty() && !plainText.isEmpty())
        candidates.append(extractFromLines(plainText));

    if (candidates.isEmpty())
        return false;

    for (const QString &candidate : candidates) {
        const QString local = normalizeLocalPath(candidate);
        if (isSupportedBookPath(local))
            return openFile(local);
    }
    return openFile(candidates.first());
}

void Backend::nextPage() { emit readerNavigate(QStringLiteral("next")); }
void Backend::prevPage() { emit readerNavigate(QStringLiteral("prev")); }
void Backend::goLeft() { emit readerNavigate(QStringLiteral("left")); }
void Backend::goRight() { emit readerNavigate(QStringLiteral("right")); }
void Backend::goBack() { emit readerNavigate(QStringLiteral("back")); }
void Backend::goForward() { emit readerNavigate(QStringLiteral("forward")); }

void Backend::goToTarget(const QString &target) {
    if (!target.isEmpty())
        emit readerGoTo(target);
}

void Backend::goToFraction(double fraction) {
    emit readerGoToFraction(std::clamp(fraction, 0.0, 1.0));
}

void Backend::increaseFontSize() { setFontSize(m_fontSize + 2); }
void Backend::decreaseFontSize() { setFontSize(m_fontSize - 2); }
void Backend::resetFontSize() { setFontSize(19); }

void Backend::cycleFontFamily() {
    if (m_fontFamily == QStringLiteral("serif"))
        setFontFamily(QStringLiteral("sans"));
    else if (m_fontFamily == QStringLiteral("sans"))
        setFontFamily(QStringLiteral("mono"));
    else if (m_fontFamily == QStringLiteral("mono"))
        setFontFamily(QStringLiteral("dyslexic"));
    else
        setFontFamily(QStringLiteral("serif"));
}

void Backend::togglePaginated() { setPaginated(!m_paginated); }
void Backend::togglePageColumns() { setPageColumns(m_pageColumns == 1 ? 2 : 1); }
void Backend::toggleJustify() { setJustify(!m_justify); }

void Backend::toggleBookmark() {
    if (m_bookPath.isEmpty() || m_currentCfi.isEmpty())
        return;

    for (int i = 0; i < m_bookmarks.size(); ++i) {
        if (m_bookmarks[i].toMap().value(QStringLiteral("cfi")).toString() == m_currentCfi) {
            m_bookmarks.removeAt(i);
            m_bookmarksByBook.insert(m_bookPath, m_bookmarks);
            saveState();
            emit bookmarksChanged();
            return;
        }
    }

    QVariantMap bookmark;
    bookmark.insert(QStringLiteral("cfi"), m_currentCfi);
    bookmark.insert(QStringLiteral("label"),
                    m_chapterTitle.isEmpty() ? m_bookTitle : m_chapterTitle);
    bookmark.insert(QStringLiteral("progress"), m_progress);
    bookmark.insert(QStringLiteral("createdAt"), QDateTime::currentSecsSinceEpoch());
    m_bookmarks.prepend(bookmark);
    m_bookmarksByBook.insert(m_bookPath, m_bookmarks);
    saveState();
    emit bookmarksChanged();
}

void Backend::removeBookmark(const QString &cfi) {
    if (m_bookPath.isEmpty())
        return;
    for (int i = m_bookmarks.size() - 1; i >= 0; --i) {
        if (m_bookmarks[i].toMap().value(QStringLiteral("cfi")).toString() == cfi) {
            m_bookmarks.removeAt(i);
            m_bookmarksByBook.insert(m_bookPath, m_bookmarks);
            saveState();
            emit bookmarksChanged();
            return;
        }
    }
}

QString Backend::addHighlight(const QString &cfi, const QString &text, const QString &color,
                              const QString &note, const QString &chapter, double progress) {
    if (m_bookPath.isEmpty() || cfi.isEmpty())
        return {};

    const QString chosenColor = isValidHighlightColor(color) ? color : m_highlightColor;
    if (chosenColor != m_highlightColor) {
        m_highlightColor = chosenColor;
        emit styleChanged();
    }

    const QString cleanText = text.simplified();
    const QString cleanNote = note.trimmed();
    const QString cleanChapter = chapter.trimmed().isEmpty()
        ? (m_chapterTitle.isEmpty() ? m_bookTitle : m_chapterTitle)
        : chapter.trimmed();
    const double clampedProgress = std::clamp(progress, 0.0, 1.0);

    bool updated = false;
    for (int i = 0; i < m_highlights.size(); ++i) {
        QVariantMap existing = m_highlights[i].toMap();
        if (existing.value(QStringLiteral("cfi")).toString() == cfi) {
            existing.insert(QStringLiteral("color"), chosenColor);
            if (!cleanText.isEmpty())
                existing.insert(QStringLiteral("text"), cleanText);
            if (!cleanNote.isEmpty())
                existing.insert(QStringLiteral("note"), cleanNote);
            m_highlights[i] = existing;
            updated = true;
            break;
        }
    }

    if (!updated) {
        QVariantMap hl;
        hl.insert(QStringLiteral("cfi"), cfi);
        hl.insert(QStringLiteral("text"), cleanText);
        hl.insert(QStringLiteral("note"), cleanNote);
        hl.insert(QStringLiteral("color"), chosenColor);
        hl.insert(QStringLiteral("chapter"), cleanChapter);
        hl.insert(QStringLiteral("progress"), clampedProgress);
        hl.insert(QStringLiteral("createdAt"), QDateTime::currentSecsSinceEpoch());
        m_highlights.append(hl);
        sortHighlightsInBookOrder(m_highlights);
    }

    m_highlightsByBook.insert(m_bookPath, m_highlights);
    saveState();
    emit highlightsChanged();
    emit readerHighlightsChanged(highlightsJson());
    emit readerClearSelectionRequested();
    return cfi;
}

void Backend::updateHighlight(const QString &cfi, const QString &color, const QString &note) {
    if (m_bookPath.isEmpty() || cfi.isEmpty())
        return;

    for (int i = 0; i < m_highlights.size(); ++i) {
        QVariantMap hl = m_highlights[i].toMap();
        if (hl.value(QStringLiteral("cfi")).toString() != cfi)
            continue;

        bool changed = false;
        if (isValidHighlightColor(color) && hl.value(QStringLiteral("color")).toString() != color) {
            hl.insert(QStringLiteral("color"), color);
            changed = true;
            if (m_highlightColor != color) {
                m_highlightColor = color;
                emit styleChanged();
            }
        }
        const QString cleanNote = note.trimmed();
        if (hl.value(QStringLiteral("note")).toString() != cleanNote) {
            hl.insert(QStringLiteral("note"), cleanNote);
            changed = true;
        }
        if (changed) {
            m_highlights[i] = hl;
            m_highlightsByBook.insert(m_bookPath, m_highlights);
            saveState();
            emit highlightsChanged();
            emit readerHighlightsChanged(highlightsJson());
        }
        return;
    }
}

void Backend::removeHighlight(const QString &cfi) {
    if (m_bookPath.isEmpty() || cfi.isEmpty())
        return;
    for (int i = m_highlights.size() - 1; i >= 0; --i) {
        if (m_highlights[i].toMap().value(QStringLiteral("cfi")).toString() == cfi) {
            m_highlights.removeAt(i);
            m_highlightsByBook.insert(m_bookPath, m_highlights);
            saveState();
            emit highlightsChanged();
            emit readerHighlightsChanged(highlightsJson());
            return;
        }
    }
}

QVariantMap Backend::highlightByCfi(const QString &cfi) const {
    for (const QVariant &entry : m_highlights) {
        const QVariantMap map = entry.toMap();
        if (map.value(QStringLiteral("cfi")).toString() == cfi)
            return map;
    }
    return {};
}

QString Backend::highlightsJson() const {
    QJsonArray arr;
    for (const QVariant &entry : m_highlights) {
        const QVariantMap m = entry.toMap();
        QJsonObject obj;
        obj.insert(QStringLiteral("cfi"), m.value(QStringLiteral("cfi")).toString());
        obj.insert(QStringLiteral("color"), m.value(QStringLiteral("color")).toString());
        obj.insert(QStringLiteral("note"), m.value(QStringLiteral("note")).toString());
        arr.append(obj);
    }
    return QString::fromUtf8(QJsonDocument(arr).toJson(QJsonDocument::Compact));
}

void Backend::copyText(const QString &text) const {
    if (text.isEmpty())
        return;
    if (QClipboard *clipboard = QGuiApplication::clipboard())
        clipboard->setText(text);
}

void Backend::clearReaderSelection() {
    emit readerClearSelectionRequested();
}

void Backend::startSearch(const QString &query) {
    const QString trimmed = query.trimmed();
    m_searchResults.clear();
    if (trimmed.isEmpty() || !hasBook()) {
        m_searching = false;
        emit searchChanged();
        emit readerClearSearchRequested();
        return;
    }
    m_searching = true;
    emit searchChanged();
    emit readerSearchRequested(trimmed);
}

void Backend::clearSearch() {
    m_searchResults.clear();
    m_searching = false;
    emit searchChanged();
    emit readerClearSearchRequested();
}

void Backend::dismissError() {
    if (m_errorMessage.isEmpty())
        return;
    m_errorMessage.clear();
    emit errorChanged();
}

QString Backend::previewFontFamily(const QString &key) const {
    auto pickFirst = [](const QStringList &candidates, QFont::StyleHint hint) {
        for (const QString &family : candidates) {
            if (QFontDatabase::hasFamily(family))
                return family;
        }
        QFont fallback;
        fallback.setStyleHint(hint);
        return QFontInfo(fallback).family();
    };

    if (key == QStringLiteral("serif")) {
        return pickFirst({QStringLiteral("Literata"), QStringLiteral("Source Serif 4"),
                          QStringLiteral("Noto Serif"), QStringLiteral("Georgia"),
                          QStringLiteral("Liberation Serif"), QStringLiteral("DejaVu Serif")},
                         QFont::Serif);
    }
    if (key == QStringLiteral("sans")) {
        return pickFirst({QStringLiteral("Inter"), QStringLiteral("Noto Sans"),
                          QStringLiteral("Liberation Sans"), QStringLiteral("DejaVu Sans")},
                         QFont::SansSerif);
    }
    if (key == QStringLiteral("mono")) {
        return pickFirst({QStringLiteral("JetBrains Mono"), QStringLiteral("JetBrainsMono Nerd Font"),
                          QStringLiteral("Fira Code"), QStringLiteral("Noto Sans Mono"),
                          QStringLiteral("Liberation Mono"), QStringLiteral("DejaVu Sans Mono")},
                         QFont::Monospace);
    }
    if (key == QStringLiteral("dyslexic")) {
        ensureDyslexicFontsLoaded();
        return QStringLiteral("OpenDyslexic");
    }
    return {};
}

void Backend::onReaderReady() {
    emit styleChanged();
    if (hasBook() && !m_stubReader)
        emit readerOpenRequested(m_bookPath, m_currentCfi);
}

void Backend::onBookLoaded(const QString &title, const QString &author, const QString &tocJson) {
    if (!title.trimmed().isEmpty())
        m_bookTitle = title.trimmed();
    m_bookAuthor = author.trimmed();

    m_toc.clear();
    const QJsonArray arr = QJsonDocument::fromJson(tocJson.toUtf8()).array();
    for (const QJsonValue &val : arr) {
        const QJsonObject obj = val.toObject();
        QVariantMap item;
        item.insert(QStringLiteral("label"), obj.value(QStringLiteral("label")).toString());
        item.insert(QStringLiteral("href"), obj.value(QStringLiteral("href")).toString());
        item.insert(QStringLiteral("depth"), obj.value(QStringLiteral("depth")).toInt());
        m_toc.append(item);
    }

    m_loading = false;
    emit bookChanged();
    emit loadingChanged();
    emit tocChanged();
}

void Backend::onRelocate(const QString &cfi, double fraction, const QString &chapterLabel,
                         const QString &locationLabel, bool canGoBack, bool canGoForward) {
    m_currentCfi = cfi;
    m_progress = std::clamp(fraction, 0.0, 1.0);
    m_chapterTitle = chapterLabel;
    m_locationLabel = locationLabel;
    m_canGoBack = canGoBack;
    m_canGoForward = canGoForward;

    if (!m_bookPath.isEmpty()) {
        saveCurrentPosition();
        saveState();
    }

    emit locationChanged();
    emit bookmarksChanged();
}

void Backend::onBookError(const QString &message) {
    m_loading = false;
    emit loadingChanged();
    setError(tr("Could not open book: %1").arg(message));
}

void Backend::onSearchResultBatch(const QString &resultsJson, bool done) {
    m_searchResults.clear();
    const QJsonArray arr = QJsonDocument::fromJson(resultsJson.toUtf8()).array();
    for (const QJsonValue &val : arr) {
        const QJsonObject obj = val.toObject();
        QVariantMap item;
        item.insert(QStringLiteral("cfi"), obj.value(QStringLiteral("cfi")).toString());
        item.insert(QStringLiteral("label"), obj.value(QStringLiteral("label")).toString());
        item.insert(QStringLiteral("excerpt"), obj.value(QStringLiteral("excerpt")).toString());
        m_searchResults.append(item);
    }
    m_searching = !done;
    emit searchChanged();
}

void Backend::onReaderKey(const QString &key, bool ctrl, bool shift) {
    emit shortcutFromReader(key, ctrl, shift);
}

void Backend::onTextSelected(const QString &cfi, const QString &text, const QString &chapter,
                             double progress, double x, double y, double width, double height) {
    if (cfi.isEmpty() || text.trimmed().isEmpty())
        return;
    emit textSelected(cfi, text.simplified(), chapter.trimmed(),
                      std::clamp(progress, 0.0, 1.0), x, y, width, height);
}

void Backend::onSelectionCleared() {
    emit selectionCleared();
}

void Backend::onHighlightActivated(const QString &cfi, double x, double y,
                                   double width, double height) {
    if (cfi.isEmpty() || highlightByCfi(cfi).isEmpty())
        return;
    emit highlightActivated(cfi, x, y, width, height);
}

void Backend::setError(const QString &message) {
    if (m_errorMessage == message)
        return;
    m_errorMessage = message;
    emit errorChanged();
}

void Backend::saveCurrentPosition() {
    QVariantMap pos;
    pos.insert(QStringLiteral("cfi"), m_currentCfi);
    pos.insert(QStringLiteral("progress"), m_progress);
    m_positionsByBook.insert(m_bookPath, pos);
}

void Backend::reloadCurrentBookmarks() {
    m_bookmarks = m_bookPath.isEmpty()
                      ? QVariantList()
                      : m_bookmarksByBook.value(m_bookPath).toList();
}

void Backend::reloadCurrentHighlights() {
    m_highlights = m_bookPath.isEmpty()
                       ? QVariantList()
                       : m_highlightsByBook.value(m_bookPath).toList();
}

void Backend::loadState() {
    QFile file(m_statePath);
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();

    const QJsonObject style = root.value(QStringLiteral("style")).toObject();
    if (style.contains(QStringLiteral("fontSize")))
        m_fontSize = std::clamp(style.value(QStringLiteral("fontSize")).toInt(19), 12, 36);
    if (style.contains(QStringLiteral("lineSpacing"))) {
        const QString s = style.value(QStringLiteral("lineSpacing")).toString();
        if (s == QStringLiteral("tight") || s == QStringLiteral("normal") || s == QStringLiteral("wide"))
            m_lineSpacing = s;
    } else if (style.contains(QStringLiteral("lineHeight"))) {
        const double lh = style.value(QStringLiteral("lineHeight")).toDouble(1.55);
        m_lineSpacing = lh < 1.45 ? QStringLiteral("tight")
                      : lh > 1.75 ? QStringLiteral("wide")
                                  : QStringLiteral("normal");
    }
    if (style.contains(QStringLiteral("margins"))) {
        const QString m = style.value(QStringLiteral("margins")).toString();
        if (m == QStringLiteral("narrow") || m == QStringLiteral("normal") || m == QStringLiteral("wide"))
            m_margins = m;
    }
    if (style.contains(QStringLiteral("fontFamily"))) {
        const QString f = style.value(QStringLiteral("fontFamily")).toString();
        if (f == QStringLiteral("serif") || f == QStringLiteral("sans")
            || f == QStringLiteral("mono") || f == QStringLiteral("dyslexic")) {
            m_fontFamily = f;
            if (f == QStringLiteral("dyslexic"))
                ensureDyslexicFontsLoaded();
        }
    }
    if (style.contains(QStringLiteral("paginated")))
        m_paginated = style.value(QStringLiteral("paginated")).toBool(true);
    if (style.contains(QStringLiteral("pageColumns")))
        m_pageColumns = style.value(QStringLiteral("pageColumns")).toInt(2) <= 1 ? 1 : 2;
    if (style.contains(QStringLiteral("pageTransition"))) {
        const QString t = style.value(QStringLiteral("pageTransition")).toString();
        if (t == QStringLiteral("none") || t == QStringLiteral("fade")
            || t == QStringLiteral("swipe") || t == QStringLiteral("curl"))
            m_pageTransition = t;
    }
    if (style.contains(QStringLiteral("justify")))
        m_justify = style.value(QStringLiteral("justify")).toBool(true);
    if (style.contains(QStringLiteral("highlightColor"))) {
        const QString c = style.value(QStringLiteral("highlightColor")).toString();
        if (isValidHighlightColor(c))
            m_highlightColor = c;
    }

    m_positionsByBook.clear();
    const QJsonObject positionsObj = root.value(QStringLiteral("positions")).toObject();
    for (auto it = positionsObj.begin(); it != positionsObj.end(); ++it) {
        const QJsonObject obj = it.value().toObject();
        QVariantMap pos;
        pos.insert(QStringLiteral("cfi"), obj.value(QStringLiteral("cfi")).toString());
        pos.insert(QStringLiteral("progress"), obj.value(QStringLiteral("progress")).toDouble());
        m_positionsByBook.insert(it.key(), pos);
    }

    m_bookmarksByBook.clear();
    const QJsonObject bookmarksObj = root.value(QStringLiteral("bookmarks")).toObject();
    for (auto it = bookmarksObj.begin(); it != bookmarksObj.end(); ++it) {
        QVariantList list;
        for (const QJsonValue &val : it.value().toArray()) {
            const QJsonObject obj = val.toObject();
            QVariantMap bm;
            bm.insert(QStringLiteral("cfi"), obj.value(QStringLiteral("cfi")).toString());
            bm.insert(QStringLiteral("label"), obj.value(QStringLiteral("label")).toString());
            bm.insert(QStringLiteral("progress"), obj.value(QStringLiteral("progress")).toDouble());
            bm.insert(QStringLiteral("createdAt"), obj.value(QStringLiteral("createdAt")).toInteger());
            list.append(bm);
        }
        m_bookmarksByBook.insert(it.key(), list);
    }

    m_highlightsByBook.clear();
    const QJsonObject highlightsObj = root.value(QStringLiteral("highlights")).toObject();
    for (auto it = highlightsObj.begin(); it != highlightsObj.end(); ++it) {
        QVariantList list;
        for (const QJsonValue &val : it.value().toArray()) {
            const QJsonObject obj = val.toObject();
            const QString cfi = obj.value(QStringLiteral("cfi")).toString();
            if (cfi.isEmpty())
                continue;
            QVariantMap hl;
            hl.insert(QStringLiteral("cfi"), cfi);
            hl.insert(QStringLiteral("text"), obj.value(QStringLiteral("text")).toString());
            hl.insert(QStringLiteral("note"), obj.value(QStringLiteral("note")).toString());
            const QString color = obj.value(QStringLiteral("color")).toString();
            hl.insert(QStringLiteral("color"), isValidHighlightColor(color) ? color : QStringLiteral("yellow"));
            hl.insert(QStringLiteral("chapter"), obj.value(QStringLiteral("chapter")).toString());
            hl.insert(QStringLiteral("progress"), obj.value(QStringLiteral("progress")).toDouble());
            hl.insert(QStringLiteral("createdAt"), obj.value(QStringLiteral("createdAt")).toInteger());
            list.append(hl);
        }
        sortHighlightsInBookOrder(list);
        m_highlightsByBook.insert(it.key(), list);
    }
}

void Backend::saveState() const {
    const QFileInfo info(m_statePath);
    QDir().mkpath(info.absolutePath());

    QJsonObject style;
    style.insert(QStringLiteral("fontSize"), m_fontSize);
    style.insert(QStringLiteral("lineSpacing"), m_lineSpacing);
    style.insert(QStringLiteral("margins"), m_margins);
    style.insert(QStringLiteral("fontFamily"), m_fontFamily);
    style.insert(QStringLiteral("paginated"), m_paginated);
    style.insert(QStringLiteral("pageColumns"), m_pageColumns);
    style.insert(QStringLiteral("pageTransition"), m_pageTransition);
    style.insert(QStringLiteral("justify"), m_justify);
    style.insert(QStringLiteral("highlightColor"), m_highlightColor);

    QJsonObject positionsObj;
    for (auto it = m_positionsByBook.begin(); it != m_positionsByBook.end(); ++it) {
        const QVariantMap m = it.value().toMap();
        QJsonObject obj;
        obj.insert(QStringLiteral("cfi"), m.value(QStringLiteral("cfi")).toString());
        obj.insert(QStringLiteral("progress"), m.value(QStringLiteral("progress")).toDouble());
        positionsObj.insert(it.key(), obj);
    }

    QJsonObject bookmarksObj;
    for (auto it = m_bookmarksByBook.begin(); it != m_bookmarksByBook.end(); ++it) {
        QJsonArray arr;
        for (const QVariant &item : it.value().toList()) {
            const QVariantMap m = item.toMap();
            QJsonObject obj;
            obj.insert(QStringLiteral("cfi"), m.value(QStringLiteral("cfi")).toString());
            obj.insert(QStringLiteral("label"), m.value(QStringLiteral("label")).toString());
            obj.insert(QStringLiteral("progress"), m.value(QStringLiteral("progress")).toDouble());
            obj.insert(QStringLiteral("createdAt"), m.value(QStringLiteral("createdAt")).toLongLong());
            arr.append(obj);
        }
        if (!arr.isEmpty())
            bookmarksObj.insert(it.key(), arr);
    }

    QJsonObject highlightsObj;
    for (auto it = m_highlightsByBook.begin(); it != m_highlightsByBook.end(); ++it) {
        QJsonArray arr;
        for (const QVariant &item : it.value().toList()) {
            const QVariantMap m = item.toMap();
            QJsonObject obj;
            obj.insert(QStringLiteral("cfi"), m.value(QStringLiteral("cfi")).toString());
            obj.insert(QStringLiteral("text"), m.value(QStringLiteral("text")).toString());
            obj.insert(QStringLiteral("note"), m.value(QStringLiteral("note")).toString());
            obj.insert(QStringLiteral("color"), m.value(QStringLiteral("color")).toString());
            obj.insert(QStringLiteral("chapter"), m.value(QStringLiteral("chapter")).toString());
            obj.insert(QStringLiteral("progress"), m.value(QStringLiteral("progress")).toDouble());
            obj.insert(QStringLiteral("createdAt"), m.value(QStringLiteral("createdAt")).toLongLong());
            arr.append(obj);
        }
        if (!arr.isEmpty())
            highlightsObj.insert(it.key(), arr);
    }

    QJsonObject root;
    root.insert(QStringLiteral("style"), style);
    root.insert(QStringLiteral("positions"), positionsObj);
    root.insert(QStringLiteral("bookmarks"), bookmarksObj);
    root.insert(QStringLiteral("highlights"), highlightsObj);

    QSaveFile file(m_statePath);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly))
        return;
    file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    file.commit();
}
