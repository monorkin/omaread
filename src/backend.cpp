#include "backend.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrl>
#include <algorithm>
#include <cmath>

#include "bookschemehandler.h"
#include "filepicker.h"

namespace {
QString defaultStatePath() {
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return dir + QStringLiteral("/state.json");
}

QString formatLabelForPath(const QString &path) {
    const QString lower = path.toLower();
    if (lower.endsWith(QStringLiteral(".fb2.zip")))
        return QStringLiteral("FB2");
    const QString ext = QFileInfo(path).suffix().toUpper();
    return ext.isEmpty() ? QStringLiteral("BOOK") : ext;
}

QString normalizeLocalPath(const QString &pathOrUrl) {
    const QUrl url(pathOrUrl);
    if (url.isLocalFile())
        return QFileInfo(url.toLocalFile()).absoluteFilePath();
    return QFileInfo(pathOrUrl).absoluteFilePath();
}
} // namespace

Backend::Backend(BookSchemeHandler *schemeHandler, FilePicker *filePicker,
                 const QString &statePath, QObject *parent)
    : QObject(parent)
    , m_schemeHandler(schemeHandler)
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

void Backend::setLineHeight(double height) {
    const double clamped = std::round(std::clamp(height, 1.2, 2.2) * 20.0) / 20.0;
    if (qFuzzyCompare(m_lineHeight, clamped))
        return;
    m_lineHeight = clamped;
    saveState();
    emit styleChanged();
}

void Backend::setFontFamily(const QString &family) {
    if (family != QStringLiteral("serif") && family != QStringLiteral("sans")
        && family != QStringLiteral("mono"))
        return;
    if (m_fontFamily == family)
        return;
    m_fontFamily = family;
    saveState();
    emit styleChanged();
}

void Backend::setMaxColumnWidth(int width) {
    const int clamped = std::clamp(width, 500, 1100);
    if (m_maxColumnWidth == clamped)
        return;
    m_maxColumnWidth = clamped;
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

void Backend::setJustify(bool justify) {
    if (m_justify == justify)
        return;
    m_justify = justify;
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
        setError(tr("Could not open %1: file not found.").arg(info.fileName().isEmpty() ? pathOrUrl : info.fileName()));
        return false;
    }
    if (!isSupportedBookPath(path)) {
        setError(tr("Unsupported book format: %1").arg(info.fileName()));
        return false;
    }

    dismissError();

    if (m_schemeHandler && !m_bookToken.isEmpty()) {
        m_schemeHandler->unregisterBook(m_bookToken);
        m_bookToken.clear();
    }

    const QVariantMap previous = findRecentBook(path);
    m_bookPath = path;
    m_bookTitle = previous.value(QStringLiteral("title")).toString();
    if (m_bookTitle.isEmpty())
        m_bookTitle = info.completeBaseName();
    m_bookAuthor = previous.value(QStringLiteral("author")).toString();
    m_currentCfi = previous.value(QStringLiteral("lastCfi")).toString();
    m_progress = previous.value(QStringLiteral("progress")).toDouble();
    m_chapterTitle.clear();
    m_locationLabel.clear();
    m_canGoBack = false;
    m_canGoForward = false;
    m_toc.clear();
    m_searchResults.clear();
    m_searching = false;

    if (m_schemeHandler) {
        m_bookUrl = m_schemeHandler->registerBook(path);
        const QUrl parsed(m_bookUrl);
        const QStringList parts = parsed.path().split('/', Qt::SkipEmptyParts);
        if (parts.size() >= 2 && parts[0] == QStringLiteral("book"))
            m_bookToken = parts[1];
    } else {
        m_bookUrl = QUrl::fromLocalFile(path).toString();
    }

    m_loading = !m_stubReader;
    reloadCurrentBookmarks();
    upsertRecentBook(m_bookPath, m_bookTitle, m_bookAuthor, m_currentCfi, m_progress);
    saveState();

    emit bookChanged();
    emit loadingChanged();
    emit locationChanged();
    emit tocChanged();
    emit bookmarksChanged();
    emit searchChanged();

    if (m_readerReady && !m_stubReader)
        emit readerOpenRequested(m_bookUrl, m_currentCfi);
    return true;
}

void Backend::closeBook() {
    if (m_bookPath.isEmpty())
        return;

    if (m_schemeHandler && !m_bookToken.isEmpty()) {
        m_schemeHandler->unregisterBook(m_bookToken);
        m_bookToken.clear();
    }

    m_bookPath.clear();
    m_bookUrl.clear();
    m_bookTitle.clear();
    m_bookAuthor.clear();
    m_chapterTitle.clear();
    m_locationLabel.clear();
    m_currentCfi.clear();
    m_progress = 0.0;
    m_canGoBack = false;
    m_canGoForward = false;
    m_loading = false;
    m_toc.clear();
    m_bookmarks.clear();
    m_searchResults.clear();
    m_searching = false;

    emit readerCloseRequested();
    emit bookChanged();
    emit loadingChanged();
    emit locationChanged();
    emit tocChanged();
    emit bookmarksChanged();
    emit searchChanged();
}

void Backend::removeRecentBook(const QString &path) {
    bool removed = false;
    for (int i = m_recentBooks.size() - 1; i >= 0; --i) {
        if (m_recentBooks[i].toMap().value(QStringLiteral("path")).toString() == path) {
            m_recentBooks.removeAt(i);
            removed = true;
        }
    }
    if (!removed)
        return;
    m_bookmarksByBook.remove(path);
    saveState();
    emit recentBooksChanged();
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
void Backend::increaseLineHeight() { setLineHeight(m_lineHeight + 0.1); }
void Backend::decreaseLineHeight() { setLineHeight(m_lineHeight - 0.1); }

void Backend::cycleFontFamily() {
    if (m_fontFamily == QStringLiteral("serif"))
        setFontFamily(QStringLiteral("sans"));
    else if (m_fontFamily == QStringLiteral("sans"))
        setFontFamily(QStringLiteral("mono"));
    else
        setFontFamily(QStringLiteral("serif"));
}

void Backend::togglePaginated() { setPaginated(!m_paginated); }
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

void Backend::onReaderReady() {
    m_readerReady = true;
    emit styleChanged();
    if (hasBook() && !m_stubReader)
        emit readerOpenRequested(m_bookUrl, m_currentCfi);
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
    upsertRecentBook(m_bookPath, m_bookTitle, m_bookAuthor, m_currentCfi, m_progress);
    saveState();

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
        upsertRecentBook(m_bookPath, m_bookTitle, m_bookAuthor, m_currentCfi, m_progress);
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

void Backend::setError(const QString &message) {
    if (m_errorMessage == message)
        return;
    m_errorMessage = message;
    emit errorChanged();
}

void Backend::upsertRecentBook(const QString &path, const QString &title, const QString &author,
                               const QString &cfi, double progress) {
    QVariantMap entry;
    entry.insert(QStringLiteral("path"), path);
    entry.insert(QStringLiteral("title"), title);
    entry.insert(QStringLiteral("author"), author);
    entry.insert(QStringLiteral("format"), formatLabelForPath(path));
    entry.insert(QStringLiteral("lastCfi"), cfi);
    entry.insert(QStringLiteral("progress"), progress);
    entry.insert(QStringLiteral("lastOpened"), QDateTime::currentSecsSinceEpoch());

    for (int i = m_recentBooks.size() - 1; i >= 0; --i) {
        if (m_recentBooks[i].toMap().value(QStringLiteral("path")).toString() == path)
            m_recentBooks.removeAt(i);
    }
    m_recentBooks.prepend(entry);
    while (m_recentBooks.size() > 50)
        m_recentBooks.removeLast();

    emit recentBooksChanged();
}

QVariantMap Backend::findRecentBook(const QString &path) const {
    for (const QVariant &item : m_recentBooks) {
        const QVariantMap map = item.toMap();
        if (map.value(QStringLiteral("path")).toString() == path)
            return map;
    }
    return {};
}

void Backend::reloadCurrentBookmarks() {
    m_bookmarks = m_bookPath.isEmpty()
                      ? QVariantList()
                      : m_bookmarksByBook.value(m_bookPath).toList();
}

void Backend::loadState() {
    QFile file(m_statePath);
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();

    const QJsonObject style = root.value(QStringLiteral("style")).toObject();
    if (style.contains(QStringLiteral("fontSize")))
        m_fontSize = std::clamp(style.value(QStringLiteral("fontSize")).toInt(19), 12, 36);
    if (style.contains(QStringLiteral("lineHeight")))
        m_lineHeight = std::clamp(style.value(QStringLiteral("lineHeight")).toDouble(1.55), 1.2, 2.2);
    if (style.contains(QStringLiteral("fontFamily"))) {
        const QString f = style.value(QStringLiteral("fontFamily")).toString();
        if (f == QStringLiteral("serif") || f == QStringLiteral("sans") || f == QStringLiteral("mono"))
            m_fontFamily = f;
    }
    if (style.contains(QStringLiteral("maxColumnWidth")))
        m_maxColumnWidth = std::clamp(style.value(QStringLiteral("maxColumnWidth")).toInt(720), 500, 1100);
    if (style.contains(QStringLiteral("paginated")))
        m_paginated = style.value(QStringLiteral("paginated")).toBool(true);
    if (style.contains(QStringLiteral("justify")))
        m_justify = style.value(QStringLiteral("justify")).toBool(true);

    m_recentBooks.clear();
    const QJsonArray recents = root.value(QStringLiteral("recentBooks")).toArray();
    for (const QJsonValue &val : recents) {
        const QJsonObject obj = val.toObject();
        const QString path = obj.value(QStringLiteral("path")).toString();
        if (path.isEmpty())
            continue;
        QVariantMap entry;
        entry.insert(QStringLiteral("path"), path);
        entry.insert(QStringLiteral("title"), obj.value(QStringLiteral("title")).toString());
        entry.insert(QStringLiteral("author"), obj.value(QStringLiteral("author")).toString());
        entry.insert(QStringLiteral("format"),
                     obj.value(QStringLiteral("format")).toString(formatLabelForPath(path)));
        entry.insert(QStringLiteral("lastCfi"), obj.value(QStringLiteral("lastCfi")).toString());
        entry.insert(QStringLiteral("progress"), obj.value(QStringLiteral("progress")).toDouble());
        entry.insert(QStringLiteral("lastOpened"), obj.value(QStringLiteral("lastOpened")).toInteger());
        m_recentBooks.append(entry);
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
}

void Backend::saveState() const {
    const QFileInfo info(m_statePath);
    QDir().mkpath(info.absolutePath());

    QJsonObject style;
    style.insert(QStringLiteral("fontSize"), m_fontSize);
    style.insert(QStringLiteral("lineHeight"), m_lineHeight);
    style.insert(QStringLiteral("fontFamily"), m_fontFamily);
    style.insert(QStringLiteral("maxColumnWidth"), m_maxColumnWidth);
    style.insert(QStringLiteral("paginated"), m_paginated);
    style.insert(QStringLiteral("justify"), m_justify);

    QJsonArray recents;
    for (const QVariant &item : m_recentBooks) {
        const QVariantMap m = item.toMap();
        QJsonObject obj;
        obj.insert(QStringLiteral("path"), m.value(QStringLiteral("path")).toString());
        obj.insert(QStringLiteral("title"), m.value(QStringLiteral("title")).toString());
        obj.insert(QStringLiteral("author"), m.value(QStringLiteral("author")).toString());
        obj.insert(QStringLiteral("format"), m.value(QStringLiteral("format")).toString());
        obj.insert(QStringLiteral("lastCfi"), m.value(QStringLiteral("lastCfi")).toString());
        obj.insert(QStringLiteral("progress"), m.value(QStringLiteral("progress")).toDouble());
        obj.insert(QStringLiteral("lastOpened"), m.value(QStringLiteral("lastOpened")).toLongLong());
        recents.append(obj);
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

    QJsonObject root;
    root.insert(QStringLiteral("style"), style);
    root.insert(QStringLiteral("recentBooks"), recents);
    root.insert(QStringLiteral("bookmarks"), bookmarksObj);

    QSaveFile file(m_statePath);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly))
        return;
    file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    file.commit();
}
