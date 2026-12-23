#pragma once

#include <QString>
#include <QVariantList>
#include <QVariantMap>

struct sqlite3;

class BookStore {
public:
    BookStore() = default;
    ~BookStore();

    BookStore(const BookStore &) = delete;
    BookStore &operator=(const BookStore &) = delete;

    bool open(const QString &dbPath);
    void close();
    bool isOpen() const { return m_db != nullptr; }

    static QString computeBookId(const QString &filePath);

    QString metaValue(const QString &key) const;
    void setMetaValue(const QString &key, const QString &value);

    QVariantMap loadPosition(const QString &bookId) const;
    void savePosition(const QString &bookId, const QString &lastPath,
                      const QString &cfi, double progress);
    void saveBookMetadata(const QString &bookId, const QString &lastPath,
                          const QString &title, const QString &author);

    QVariantList loadBookmarks(const QString &bookId) const;
    void upsertBookmark(const QString &bookId, const QString &lastPath,
                        const QString &cfi, const QString &label,
                        double progress, qint64 createdAt);
    void deleteBookmark(const QString &bookId, const QString &cfi);

    QVariantList loadHighlights(const QString &bookId) const;
    void upsertHighlight(const QString &bookId, const QString &lastPath,
                         const QString &cfi, const QString &text,
                         const QString &prefix, const QString &suffix,
                         const QString &note, const QString &color,
                         const QString &chapter, double progress, qint64 createdAt);
    void updateHighlight(const QString &bookId, const QString &cfi,
                         const QString &color, const QString &note);
    void deleteHighlight(const QString &bookId, const QString &cfi);

    bool beginTransaction();
    bool commitTransaction();
    void rollbackTransaction();

private:
    bool execSql(const char *sql);
    void ensureBookRow(const QString &bookId, const QString &lastPath);

    sqlite3 *m_db = nullptr;
};
