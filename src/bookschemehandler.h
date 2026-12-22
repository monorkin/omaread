#pragma once

#include <QHash>
#include <QMutex>
#include <QString>
#include <QWebEngineUrlSchemeHandler>

// Serves bundled reader web assets (omaread://app/...) and explicitly
// registered local book files (omaread://book/<token>/<filename>) straight to
// Chromium without unpacking to disk or running a local HTTP server.
class BookSchemeHandler : public QWebEngineUrlSchemeHandler {
    Q_OBJECT

public:
    explicit BookSchemeHandler(QObject *parent = nullptr);

    static void registerScheme();

    // Registers a local file path and returns its omaread://book/... URL.
    // Only registered paths can be fetched through the scheme handler.
    QString registerBook(const QString &filePath);
    QString resolveBookPath(const QString &token) const;
    void unregisterBook(const QString &token);

    void requestStarted(QWebEngineUrlRequestJob *job) override;

private:
    static QByteArray mimeTypeForPath(const QString &path);

    mutable QMutex m_mutex;
    QHash<QString, QString> m_books;
    quint64 m_nextToken = 1;
};
