#pragma once

#include <QHash>
#include <QMutex>
#include <QString>
#include <QWebEngineUrlSchemeHandler>

class BookSchemeHandler : public QWebEngineUrlSchemeHandler {
    Q_OBJECT

public:
    explicit BookSchemeHandler(QObject *parent = nullptr);

    static void registerScheme();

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
