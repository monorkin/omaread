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
#include <QSet>
#include <QStandardPaths>
#include <QUrl>
#include <algorithm>
#include <cmath>

#include "bookstore.h"
#include "filepicker.h"

namespace {

QString defaultConfigPath() {
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
    return dir + QStringLiteral("/config.json");
}

QString defaultDbPath() {
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return dir + QStringLiteral("/books.db");
}

QString defaultLegacyStatePath() {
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

}

Backend::Backend(FilePicker *filePicker, const QString &configPath,
                 const QString &dbPath, QObject *parent)
    : QObject(parent)
    , m_filePicker(filePicker)
    , m_store(std::make_unique<BookStore>()) {
    QString legacyPath;
    if (configPath.isEmpty() && dbPath.isEmpty()) {
        m_configPath = defaultConfigPath();
        m_dbPath = defaultDbPath();
        legacyPath = defaultLegacyStatePath();
    } else {
        m_configPath = configPath.isEmpty() ? defaultConfigPath() : configPath;
        if (!dbPath.isEmpty()) {
            m_dbPath = dbPath;
        } else {
            const QFileInfo ci(m_configPath);
            m_dbPath = ci.absolutePath() + QStringLiteral("/books.db");
        }
        legacyPath = QFileInfo(m_dbPath).absolutePath() + QStringLiteral("/state.json");
    }

    m_store->open(m_dbPath);
    migrateLegacyStateIfNeeded(legacyPath);
    loadConfig();

    if (m_filePicker) {
        connect(m_filePicker, &FilePicker::openSelected, this, [this](const QUrl &url) {
            openFile(url.isLocalFile() ? url.toLocalFile() : url.toString());
        });
        connect(m_filePicker, &FilePicker::failed, this, [this](const QString &message) {
            setError(message);
        });
    }
}

Backend::~Backend() = default;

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
    saveConfig();
    emit styleChanged();
}

void Backend::setLineSpacing(const QString &spacing) {
    if (spacing != QStringLiteral("tight") && spacing != QStringLiteral("normal")
        && spacing != QStringLiteral("wide"))
        return;
    if (m_lineSpacing == spacing)
        return;
    m_lineSpacing = spacing;
    saveConfig();
    emit styleChanged();
}

void Backend::setMargins(const QString &margins) {
    if (margins != QStringLiteral("narrow") && margins != QStringLiteral("normal")
        && margins != QStringLiteral("wide"))
        return;
    if (m_margins == margins)
        return;
    m_margins = margins;
    saveConfig();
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
    saveConfig();
    emit styleChanged();
}

void Backend::setPaginated(bool paginated) {
    if (m_paginated == paginated)
        return;
    m_paginated = paginated;
    saveConfig();
    emit styleChanged();
}

void Backend::setPageColumns(int columns) {
    const int clamped = columns <= 1 ? 1 : 2;
    if (m_pageColumns == clamped)
        return;
    m_pageColumns = clamped;
    saveConfig();
    emit styleChanged();
}

void Backend::setPageTransition(const QString &transition) {
    if (transition != QStringLiteral("none") && transition != QStringLiteral("fade")
        && transition != QStringLiteral("swipe") && transition != QStringLiteral("curl"))
        return;
    if (m_pageTransition == transition)
        return;
    m_pageTransition = transition;
    saveConfig();
    emit styleChanged();
}

void Backend::setJustify(bool justify) {
    if (m_justify == justify)
        return;
    m_justify = justify;
    saveConfig();
    emit styleChanged();
}

void Backend::setHighlightColor(const QString &color) {
    if (!isValidHighlightColor(color) || m_highlightColor == color)
        return;
    m_highlightColor = color;
    saveConfig();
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

    const QString computedId = BookStore::computeBookId(path);
    m_bookId = computedId.isEmpty() ? (QStringLiteral("path:") + path) : computedId;
    const QVariantMap saved = m_store ? m_store->loadPosition(m_bookId) : QVariantMap();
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
    m_pendingSelCfi.clear();
    m_pendingSelPrefix.clear();
    m_pendingSelSuffix.clear();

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
    if (m_bookId.isEmpty() || m_currentCfi.isEmpty() || !m_store)
        return;

    reloadCurrentBookmarks();
    for (const QVariant &entry : m_bookmarks) {
        if (entry.toMap().value(QStringLiteral("cfi")).toString() == m_currentCfi) {
            m_store->deleteBookmark(m_bookId, m_currentCfi);
            reloadCurrentBookmarks();
            emit bookmarksChanged();
            return;
        }
    }

    const QString label = m_chapterTitle.isEmpty() ? m_bookTitle : m_chapterTitle;
    m_store->upsertBookmark(m_bookId, m_bookPath, m_currentCfi, label,
                            m_progress, QDateTime::currentSecsSinceEpoch());
    reloadCurrentBookmarks();
    emit bookmarksChanged();
}

void Backend::removeBookmark(const QString &cfi) {
    if (m_bookId.isEmpty() || cfi.isEmpty() || !m_store)
        return;
    m_store->deleteBookmark(m_bookId, cfi);
    reloadCurrentBookmarks();
    emit bookmarksChanged();
}

QString Backend::addHighlight(const QString &cfi, const QString &text, const QString &color,
                              const QString &note, const QString &chapter, double progress,
                              const QString &prefix, const QString &suffix) {
    if (m_bookId.isEmpty() || cfi.isEmpty() || !m_store)
        return {};

    const QString chosenColor = isValidHighlightColor(color) ? color : m_highlightColor;
    if (chosenColor != m_highlightColor) {
        m_highlightColor = chosenColor;
        saveConfig();
        emit styleChanged();
    }

    const QString cleanText = text.simplified();
    const QString cleanNote = note.trimmed();
    const QString cleanChapter = chapter.trimmed().isEmpty()
        ? (m_chapterTitle.isEmpty() ? m_bookTitle : m_chapterTitle)
        : chapter.trimmed();
    const double clampedProgress = std::clamp(progress, 0.0, 1.0);

    QString cleanPrefix = prefix.simplified();
    QString cleanSuffix = suffix.simplified();
    if (cleanPrefix.isEmpty() && cleanSuffix.isEmpty() && cfi == m_pendingSelCfi) {
        cleanPrefix = m_pendingSelPrefix;
        cleanSuffix = m_pendingSelSuffix;
    }

    m_store->upsertHighlight(m_bookId, m_bookPath, cfi, cleanText, cleanPrefix, cleanSuffix,
                             cleanNote, chosenColor, cleanChapter, clampedProgress,
                             QDateTime::currentSecsSinceEpoch());
    reloadCurrentHighlights();
    emit highlightsChanged();
    emit readerHighlightsChanged(highlightsJson());
    emit readerClearSelectionRequested();
    return cfi;
}

void Backend::updateHighlight(const QString &cfi, const QString &color, const QString &note) {
    if (m_bookId.isEmpty() || cfi.isEmpty() || !m_store)
        return;

    const QVariantMap existing = highlightByCfi(cfi);
    if (existing.isEmpty())
        return;

    const QString chosenColor = isValidHighlightColor(color)
        ? color
        : existing.value(QStringLiteral("color")).toString();
    if (isValidHighlightColor(chosenColor) && m_highlightColor != chosenColor) {
        m_highlightColor = chosenColor;
        saveConfig();
        emit styleChanged();
    }

    const QString cleanNote = note.trimmed();
    if (existing.value(QStringLiteral("color")).toString() == chosenColor
        && existing.value(QStringLiteral("note")).toString() == cleanNote)
        return;

    m_store->updateHighlight(m_bookId, cfi, chosenColor, cleanNote);
    reloadCurrentHighlights();
    emit highlightsChanged();
    emit readerHighlightsChanged(highlightsJson());
}

void Backend::removeHighlight(const QString &cfi) {
    if (m_bookId.isEmpty() || cfi.isEmpty() || !m_store)
        return;
    m_store->deleteHighlight(m_bookId, cfi);
    reloadCurrentHighlights();
    emit highlightsChanged();
    emit readerHighlightsChanged(highlightsJson());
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

    if (m_store && !m_bookId.isEmpty())
        m_store->saveBookMetadata(m_bookId, m_bookPath, m_bookTitle, m_bookAuthor);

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

    if (m_store && !m_bookId.isEmpty())
        m_store->savePosition(m_bookId, m_bookPath, m_currentCfi, m_progress);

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
                             double progress, double x, double y, double width, double height,
                             const QString &prefix, const QString &suffix) {
    if (cfi.isEmpty() || text.trimmed().isEmpty())
        return;
    m_pendingSelCfi = cfi;
    m_pendingSelPrefix = prefix.simplified();
    m_pendingSelSuffix = suffix.simplified();
    emit textSelected(cfi, text.simplified(), chapter.trimmed(),
                      std::clamp(progress, 0.0, 1.0), x, y, width, height);
}

void Backend::onSelectionCleared() {
    m_pendingSelCfi.clear();
    m_pendingSelPrefix.clear();
    m_pendingSelSuffix.clear();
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

void Backend::reloadCurrentBookmarks() {
    m_bookmarks = (m_store && !m_bookId.isEmpty())
        ? m_store->loadBookmarks(m_bookId)
        : QVariantList();
}

void Backend::reloadCurrentHighlights() {
    m_highlights = (m_store && !m_bookId.isEmpty())
        ? m_store->loadHighlights(m_bookId)
        : QVariantList();
}

void Backend::applyStyleObject(const QJsonObject &style) {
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
}

void Backend::loadConfig() {
    QFile file(m_configPath);
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
    if (root.contains(QStringLiteral("style")) && root.value(QStringLiteral("style")).isObject())
        applyStyleObject(root.value(QStringLiteral("style")).toObject());
    else
        applyStyleObject(root);
}

void Backend::saveConfig() const {
    if (m_configPath.isEmpty())
        return;
    const QFileInfo info(m_configPath);
    QDir().mkpath(info.absolutePath());

    QJsonObject cfg;
    cfg.insert(QStringLiteral("fontSize"), m_fontSize);
    cfg.insert(QStringLiteral("lineSpacing"), m_lineSpacing);
    cfg.insert(QStringLiteral("margins"), m_margins);
    cfg.insert(QStringLiteral("fontFamily"), m_fontFamily);
    cfg.insert(QStringLiteral("paginated"), m_paginated);
    cfg.insert(QStringLiteral("pageColumns"), m_pageColumns);
    cfg.insert(QStringLiteral("pageTransition"), m_pageTransition);
    cfg.insert(QStringLiteral("justify"), m_justify);
    cfg.insert(QStringLiteral("highlightColor"), m_highlightColor);

    QSaveFile file(m_configPath);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly))
        return;
    file.write(QJsonDocument(cfg).toJson(QJsonDocument::Indented));
    file.commit();
}

void Backend::migrateLegacyStateIfNeeded(const QString &legacyStatePath) {
    if (!m_store || !m_store->isOpen() || legacyStatePath.isEmpty())
        return;
    if (m_store->metaValue(QStringLiteral("migrated_state_json")) == QStringLiteral("1"))
        return;
    QFile legacyFile(legacyStatePath);
    if (!legacyFile.exists() || !legacyFile.open(QIODevice::ReadOnly))
        return;
    const QJsonObject root = QJsonDocument::fromJson(legacyFile.readAll()).object();
    if (root.isEmpty())
        return;

    if (!QFileInfo::exists(m_configPath) && root.value(QStringLiteral("style")).isObject()) {
        applyStyleObject(root.value(QStringLiteral("style")).toObject());
        saveConfig();
    }

    const QJsonObject positionsObj = root.value(QStringLiteral("positions")).toObject();
    const QJsonObject bookmarksObj = root.value(QStringLiteral("bookmarks")).toObject();
    const QJsonObject highlightsObj = root.value(QStringLiteral("highlights")).toObject();

    QSet<QString> allPaths;
    for (auto it = positionsObj.begin(); it != positionsObj.end(); ++it)
        allPaths.insert(it.key());
    for (auto it = bookmarksObj.begin(); it != bookmarksObj.end(); ++it)
        allPaths.insert(it.key());
    for (auto it = highlightsObj.begin(); it != highlightsObj.end(); ++it)
        allPaths.insert(it.key());

    if (!m_store->beginTransaction())
        return;

    for (const QString &bookPath : allPaths) {
        const QString computed = BookStore::computeBookId(bookPath);
        const QString bookId = computed.isEmpty() ? (QStringLiteral("path:") + bookPath) : computed;

        if (positionsObj.contains(bookPath)) {
            const QJsonObject p = positionsObj.value(bookPath).toObject();
            m_store->savePosition(bookId, bookPath,
                                  p.value(QStringLiteral("cfi")).toString(),
                                  p.value(QStringLiteral("progress")).toDouble());
        }
        if (bookmarksObj.contains(bookPath)) {
            for (const QJsonValue &val : bookmarksObj.value(bookPath).toArray()) {
                const QJsonObject bm = val.toObject();
                const QString cfi = bm.value(QStringLiteral("cfi")).toString();
                if (cfi.isEmpty())
                    continue;
                m_store->upsertBookmark(bookId, bookPath, cfi,
                                        bm.value(QStringLiteral("label")).toString(),
                                        bm.value(QStringLiteral("progress")).toDouble(),
                                        bm.value(QStringLiteral("createdAt")).toInteger());
            }
        }
        if (highlightsObj.contains(bookPath)) {
            for (const QJsonValue &val : highlightsObj.value(bookPath).toArray()) {
                const QJsonObject hl = val.toObject();
                const QString cfi = hl.value(QStringLiteral("cfi")).toString();
                if (cfi.isEmpty())
                    continue;
                const QString rawColor = hl.value(QStringLiteral("color")).toString();
                const QString color = isValidHighlightColor(rawColor) ? rawColor : QStringLiteral("yellow");
                m_store->upsertHighlight(bookId, bookPath, cfi,
                                         hl.value(QStringLiteral("text")).toString(),
                                         QString(), QString(),
                                         hl.value(QStringLiteral("note")).toString(),
                                         color,
                                         hl.value(QStringLiteral("chapter")).toString(),
                                         hl.value(QStringLiteral("progress")).toDouble(),
                                         hl.value(QStringLiteral("createdAt")).toInteger());
            }
        }
    }

    m_store->setMetaValue(QStringLiteral("migrated_state_json"), QStringLiteral("1"));
    m_store->commitTransaction();
}
