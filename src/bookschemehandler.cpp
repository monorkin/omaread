#include "bookschemehandler.h"

#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMutexLocker>
#include <QUrl>
#include <QWebEngineUrlRequestJob>
#include <QWebEngineUrlScheme>

BookSchemeHandler::BookSchemeHandler(QObject *parent) : QWebEngineUrlSchemeHandler(parent) {}

void BookSchemeHandler::registerScheme() {
    QWebEngineUrlScheme scheme("omaread");
    scheme.setSyntax(QWebEngineUrlScheme::Syntax::Host);
    // Deliberately omit LocalScheme: Chromium treats LocalScheme origins as
    // opaque for blob: iframes, which breaks foliate-js's same-origin section
    // documents. Keeping everything under omaread://app gives one secure origin.
    scheme.setFlags(QWebEngineUrlScheme::SecureScheme
                    | QWebEngineUrlScheme::CorsEnabled
                    | QWebEngineUrlScheme::FetchApiAllowed);
    QWebEngineUrlScheme::registerScheme(scheme);
}

QString BookSchemeHandler::registerBook(const QString &filePath) {
    QMutexLocker locker(&m_mutex);
    const QString token = QString::number(m_nextToken++);
    m_books.insert(token, filePath);
    const QString fileName = QFileInfo(filePath).fileName();
    return QStringLiteral("omaread://app/book/%1/%2")
        .arg(token, QString::fromUtf8(QUrl::toPercentEncoding(fileName)));
}

QString BookSchemeHandler::resolveBookPath(const QString &token) const {
    QMutexLocker locker(&m_mutex);
    return m_books.value(token);
}

void BookSchemeHandler::unregisterBook(const QString &token) {
    QMutexLocker locker(&m_mutex);
    m_books.remove(token);
}

QByteArray BookSchemeHandler::mimeTypeForPath(const QString &path) {
    if (path.endsWith(QStringLiteral(".html"), Qt::CaseInsensitive))
        return QByteArrayLiteral("text/html; charset=utf-8");
    if (path.endsWith(QStringLiteral(".js"), Qt::CaseInsensitive)
        || path.endsWith(QStringLiteral(".mjs"), Qt::CaseInsensitive))
        return QByteArrayLiteral("application/javascript; charset=utf-8");
    if (path.endsWith(QStringLiteral(".css"), Qt::CaseInsensitive))
        return QByteArrayLiteral("text/css; charset=utf-8");
    if (path.endsWith(QStringLiteral(".svg"), Qt::CaseInsensitive))
        return QByteArrayLiteral("image/svg+xml");
    if (path.endsWith(QStringLiteral(".json"), Qt::CaseInsensitive))
        return QByteArrayLiteral("application/json; charset=utf-8");
    if (path.endsWith(QStringLiteral(".woff2"), Qt::CaseInsensitive))
        return QByteArrayLiteral("font/woff2");
    if (path.endsWith(QStringLiteral(".woff"), Qt::CaseInsensitive))
        return QByteArrayLiteral("font/woff");
    if (path.endsWith(QStringLiteral(".ttf"), Qt::CaseInsensitive))
        return QByteArrayLiteral("font/ttf");
    if (path.endsWith(QStringLiteral(".otf"), Qt::CaseInsensitive))
        return QByteArrayLiteral("font/otf");
    if (path.endsWith(QStringLiteral(".epub"), Qt::CaseInsensitive))
        return QByteArrayLiteral("application/epub+zip");
    if (path.endsWith(QStringLiteral(".cbz"), Qt::CaseInsensitive))
        return QByteArrayLiteral("application/vnd.comicbook+zip");
    if (path.endsWith(QStringLiteral(".fb2"), Qt::CaseInsensitive))
        return QByteArrayLiteral("application/x-fictionbook+xml");
    return QByteArrayLiteral("application/octet-stream");
}

void BookSchemeHandler::requestStarted(QWebEngineUrlRequestJob *job) {
    const QUrl url = job->requestUrl();
    const QString host = url.host();
    const QString path = url.path();

    if (host == QStringLiteral("app")) {
        if (path.startsWith(QStringLiteral("/book/"))) {
            const QStringList parts = path.mid(6).split('/', Qt::SkipEmptyParts);
            if (parts.isEmpty()) {
                job->fail(QWebEngineUrlRequestJob::UrlNotFound);
                return;
            }
            const QString filePath = resolveBookPath(parts.first());
            if (filePath.isEmpty()) {
                job->fail(QWebEngineUrlRequestJob::RequestDenied);
                return;
            }
            auto *file = new QFile(filePath, job);
            if (!file->open(QIODevice::ReadOnly)) {
                delete file;
                job->fail(QWebEngineUrlRequestJob::UrlNotFound);
                return;
            }
            job->reply(mimeTypeForPath(filePath), file);
            return;
        }

        QString resourcePath;
        if (path == QStringLiteral("/qwebchannel.js")) {
            resourcePath = QStringLiteral(":/qtwebchannel/qwebchannel.js");
        } else {
            const QString clean = QDir::cleanPath(path);
            if (clean.contains(QStringLiteral(".."))) {
                job->fail(QWebEngineUrlRequestJob::RequestDenied);
                return;
            }
            resourcePath = QStringLiteral(":/web") + (clean.startsWith('/') ? clean : '/' + clean);
        }

        auto *file = new QFile(resourcePath, job);
        if (!file->open(QIODevice::ReadOnly)) {
            delete file;
            job->fail(QWebEngineUrlRequestJob::UrlNotFound);
            return;
        }
        job->reply(mimeTypeForPath(resourcePath), file);
        return;
    }

    job->fail(QWebEngineUrlRequestJob::UrlInvalid);
}
