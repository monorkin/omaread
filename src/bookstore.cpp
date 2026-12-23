#include "bookstore.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QtEndian>
#include <algorithm>
#include <sqlite3.h>

namespace {

void bindText(sqlite3_stmt *stmt, int col, const QString &val) {
    const QByteArray utf8 = val.toUtf8();
    sqlite3_bind_text(stmt, col, utf8.constData(), static_cast<int>(utf8.size()), SQLITE_TRANSIENT);
}

QString columnText(sqlite3_stmt *stmt, int col) {
    const unsigned char *raw = sqlite3_column_text(stmt, col);
    if (!raw)
        return {};
    return QString::fromUtf8(reinterpret_cast<const char *>(raw), sqlite3_column_bytes(stmt, col));
}

}

BookStore::~BookStore() {
    close();
}

bool BookStore::open(const QString &dbPath) {
    close();
    if (dbPath.isEmpty())
        return false;
    const QFileInfo info(dbPath);
    QDir().mkpath(info.absolutePath());
    const QByteArray pathUtf8 = dbPath.toUtf8();
    if (sqlite3_open_v2(pathUtf8.constData(), &m_db,
                        SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX,
                        nullptr) != SQLITE_OK) {
        close();
        return false;
    }

    sqlite3_busy_timeout(m_db, 3000);
    execSql("PRAGMA journal_mode=WAL;");
    execSql("PRAGMA synchronous=NORMAL;");
    execSql("PRAGMA foreign_keys=ON;");

    const bool ok = execSql(
        "CREATE TABLE IF NOT EXISTS meta ("
        "  key TEXT PRIMARY KEY,"
        "  value TEXT NOT NULL DEFAULT ''"
        ");"
        "CREATE TABLE IF NOT EXISTS books ("
        "  book_id TEXT PRIMARY KEY,"
        "  last_path TEXT NOT NULL DEFAULT '',"
        "  title TEXT NOT NULL DEFAULT '',"
        "  author TEXT NOT NULL DEFAULT '',"
        "  cfi TEXT NOT NULL DEFAULT '',"
        "  progress REAL NOT NULL DEFAULT 0.0,"
        "  updated_at INTEGER NOT NULL DEFAULT 0"
        ");"
        "CREATE TABLE IF NOT EXISTS bookmarks ("
        "  book_id TEXT NOT NULL,"
        "  cfi TEXT NOT NULL,"
        "  label TEXT NOT NULL DEFAULT '',"
        "  progress REAL NOT NULL DEFAULT 0.0,"
        "  created_at INTEGER NOT NULL DEFAULT 0,"
        "  PRIMARY KEY (book_id, cfi),"
        "  FOREIGN KEY (book_id) REFERENCES books(book_id) ON DELETE CASCADE"
        ");"
        "CREATE TABLE IF NOT EXISTS highlights ("
        "  book_id TEXT NOT NULL,"
        "  cfi TEXT NOT NULL,"
        "  text TEXT NOT NULL DEFAULT '',"
        "  prefix TEXT NOT NULL DEFAULT '',"
        "  suffix TEXT NOT NULL DEFAULT '',"
        "  note TEXT NOT NULL DEFAULT '',"
        "  color TEXT NOT NULL DEFAULT 'yellow',"
        "  chapter TEXT NOT NULL DEFAULT '',"
        "  progress REAL NOT NULL DEFAULT 0.0,"
        "  created_at INTEGER NOT NULL DEFAULT 0,"
        "  PRIMARY KEY (book_id, cfi),"
        "  FOREIGN KEY (book_id) REFERENCES books(book_id) ON DELETE CASCADE"
        ");"
        "CREATE INDEX IF NOT EXISTS idx_books_last_path ON books(last_path);"
        "CREATE INDEX IF NOT EXISTS idx_bookmarks_book ON bookmarks(book_id, created_at DESC);"
        "CREATE INDEX IF NOT EXISTS idx_highlights_book ON highlights(book_id, progress, created_at);");
    if (!ok) {
        close();
        return false;
    }
    return true;
}

void BookStore::close() {
    if (m_db) {
        sqlite3_close(m_db);
        m_db = nullptr;
    }
}

QString BookStore::computeBookId(const QString &filePath) {
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    const qint64 fileSize = file.size();
    QCryptographicHash hash(QCryptographicHash::Sha256);
    quint64 sizeLe = qToLittleEndian(static_cast<quint64>(std::max<qint64>(0, fileSize)));
    hash.addData(QByteArrayView(reinterpret_cast<const char *>(&sizeLe), sizeof(sizeLe)));

    constexpr qint64 kFullLimit = 2 * 1024 * 1024;
    constexpr qint64 kChunk = 512 * 1024;
    if (fileSize <= kFullLimit) {
        char buf[65536];
        for (;;) {
            const qint64 n = file.read(buf, sizeof(buf));
            if (n <= 0)
                break;
            hash.addData(QByteArrayView(buf, n));
        }
    } else {
        auto hashSlice = [&](qint64 offset, qint64 len) {
            if (!file.seek(offset))
                return;
            qint64 rem = len;
            char buf[65536];
            while (rem > 0) {
                const qint64 n = file.read(buf, std::min<qint64>(sizeof(buf), rem));
                if (n <= 0)
                    break;
                hash.addData(QByteArrayView(buf, n));
                rem -= n;
            }
        };
        hashSlice(0, kChunk);
        hashSlice(std::max<qint64>(0, (fileSize - kChunk) / 2), kChunk);
        hashSlice(std::max<qint64>(0, fileSize - kChunk), kChunk);
    }
    return QStringLiteral("sha256:") + QString::fromLatin1(hash.result().toHex());
}

bool BookStore::execSql(const char *sql) {
    if (!m_db)
        return false;
    char *err = nullptr;
    const int rc = sqlite3_exec(m_db, sql, nullptr, nullptr, &err);
    if (err)
        sqlite3_free(err);
    return rc == SQLITE_OK;
}

bool BookStore::beginTransaction() {
    return execSql("BEGIN IMMEDIATE;");
}

bool BookStore::commitTransaction() {
    return execSql("COMMIT;");
}

void BookStore::rollbackTransaction() {
    execSql("ROLLBACK;");
}

QString BookStore::metaValue(const QString &key) const {
    if (!m_db || key.isEmpty())
        return {};
    sqlite3_stmt *stmt = nullptr;
    if (sqlite3_prepare_v2(m_db, "SELECT value FROM meta WHERE key = ?1;", -1, &stmt, nullptr) != SQLITE_OK)
        return {};
    bindText(stmt, 1, key);
    QString val;
    if (sqlite3_step(stmt) == SQLITE_ROW)
        val = columnText(stmt, 0);
    sqlite3_finalize(stmt);
    return val;
}

void BookStore::setMetaValue(const QString &key, const QString &value) {
    if (!m_db || key.isEmpty())
        return;
    sqlite3_stmt *stmt = nullptr;
    if (sqlite3_prepare_v2(m_db,
                           "INSERT INTO meta (key, value) VALUES (?1, ?2) "
                           "ON CONFLICT(key) DO UPDATE SET value = excluded.value;",
                           -1, &stmt, nullptr) != SQLITE_OK)
        return;
    bindText(stmt, 1, key);
    bindText(stmt, 2, value);
    sqlite3_step(stmt);
    sqlite3_finalize(stmt);
}

void BookStore::ensureBookRow(const QString &bookId, const QString &lastPath) {
    if (!m_db || bookId.isEmpty())
        return;
    sqlite3_stmt *stmt = nullptr;
    if (sqlite3_prepare_v2(m_db,
                           "INSERT INTO books (book_id, last_path, updated_at) VALUES (?1, ?2, ?3) "
                           "ON CONFLICT(book_id) DO UPDATE SET "
                           "last_path = CASE WHEN excluded.last_path <> '' THEN excluded.last_path ELSE books.last_path END;",
                           -1, &stmt, nullptr) != SQLITE_OK)
        return;
    bindText(stmt, 1, bookId);
    bindText(stmt, 2, lastPath);
    sqlite3_bind_int64(stmt, 3, QDateTime::currentSecsSinceEpoch());
    sqlite3_step(stmt);
    sqlite3_finalize(stmt);
}

QVariantMap BookStore::loadPosition(const QString &bookId) const {
    if (!m_db || bookId.isEmpty())
        return {};
    sqlite3_stmt *stmt = nullptr;
    if (sqlite3_prepare_v2(m_db, "SELECT cfi, progress FROM books WHERE book_id = ?1;", -1, &stmt, nullptr) != SQLITE_OK)
        return {};
    bindText(stmt, 1, bookId);
    QVariantMap out;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        out.insert(QStringLiteral("cfi"), columnText(stmt, 0));
        out.insert(QStringLiteral("progress"), sqlite3_column_double(stmt, 1));
    }
    sqlite3_finalize(stmt);
    return out;
}

void BookStore::savePosition(const QString &bookId, const QString &lastPath,
                             const QString &cfi, double progress) {
    if (!m_db || bookId.isEmpty())
        return;
    sqlite3_stmt *stmt = nullptr;
    if (sqlite3_prepare_v2(m_db,
                           "INSERT INTO books (book_id, last_path, cfi, progress, updated_at) "
                           "VALUES (?1, ?2, ?3, ?4, ?5) "
                           "ON CONFLICT(book_id) DO UPDATE SET "
                           "last_path = CASE WHEN excluded.last_path <> '' THEN excluded.last_path ELSE books.last_path END, "
                           "cfi = excluded.cfi, progress = excluded.progress, updated_at = excluded.updated_at;",
                           -1, &stmt, nullptr) != SQLITE_OK)
        return;
    bindText(stmt, 1, bookId);
    bindText(stmt, 2, lastPath);
    bindText(stmt, 3, cfi);
    sqlite3_bind_double(stmt, 4, progress);
    sqlite3_bind_int64(stmt, 5, QDateTime::currentSecsSinceEpoch());
    sqlite3_step(stmt);
    sqlite3_finalize(stmt);
}

void BookStore::saveBookMetadata(const QString &bookId, const QString &lastPath,
                                 const QString &title, const QString &author) {
    if (!m_db || bookId.isEmpty())
        return;
    sqlite3_stmt *stmt = nullptr;
    if (sqlite3_prepare_v2(m_db,
                           "INSERT INTO books (book_id, last_path, title, author, updated_at) "
                           "VALUES (?1, ?2, ?3, ?4, ?5) "
                           "ON CONFLICT(book_id) DO UPDATE SET "
                           "last_path = CASE WHEN excluded.last_path <> '' THEN excluded.last_path ELSE books.last_path END, "
                           "title = CASE WHEN excluded.title <> '' THEN excluded.title ELSE books.title END, "
                           "author = CASE WHEN excluded.author <> '' THEN excluded.author ELSE books.author END;",
                           -1, &stmt, nullptr) != SQLITE_OK)
        return;
    bindText(stmt, 1, bookId);
    bindText(stmt, 2, lastPath);
    bindText(stmt, 3, title);
    bindText(stmt, 4, author);
    sqlite3_bind_int64(stmt, 5, QDateTime::currentSecsSinceEpoch());
    sqlite3_step(stmt);
    sqlite3_finalize(stmt);
}

QVariantList BookStore::loadBookmarks(const QString &bookId) const {
    QVariantList out;
    if (!m_db || bookId.isEmpty())
        return out;
    sqlite3_stmt *stmt = nullptr;
    if (sqlite3_prepare_v2(m_db,
                           "SELECT cfi, label, progress, created_at FROM bookmarks "
                           "WHERE book_id = ?1 ORDER BY created_at DESC, rowid DESC;",
                           -1, &stmt, nullptr) != SQLITE_OK)
        return out;
    bindText(stmt, 1, bookId);
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        QVariantMap bm;
        bm.insert(QStringLiteral("cfi"), columnText(stmt, 0));
        bm.insert(QStringLiteral("label"), columnText(stmt, 1));
        bm.insert(QStringLiteral("progress"), sqlite3_column_double(stmt, 2));
        bm.insert(QStringLiteral("createdAt"), static_cast<qint64>(sqlite3_column_int64(stmt, 3)));
        out.append(bm);
    }
    sqlite3_finalize(stmt);
    return out;
}

void BookStore::upsertBookmark(const QString &bookId, const QString &lastPath,
                               const QString &cfi, const QString &label,
                               double progress, qint64 createdAt) {
    if (!m_db || bookId.isEmpty() || cfi.isEmpty())
        return;
    ensureBookRow(bookId, lastPath);
    sqlite3_stmt *stmt = nullptr;
    if (sqlite3_prepare_v2(m_db,
                           "INSERT INTO bookmarks (book_id, cfi, label, progress, created_at) "
                           "VALUES (?1, ?2, ?3, ?4, ?5) "
                           "ON CONFLICT(book_id, cfi) DO UPDATE SET "
                           "label = excluded.label, progress = excluded.progress, created_at = excluded.created_at;",
                           -1, &stmt, nullptr) != SQLITE_OK)
        return;
    bindText(stmt, 1, bookId);
    bindText(stmt, 2, cfi);
    bindText(stmt, 3, label);
    sqlite3_bind_double(stmt, 4, progress);
    sqlite3_bind_int64(stmt, 5, createdAt);
    sqlite3_step(stmt);
    sqlite3_finalize(stmt);
}

void BookStore::deleteBookmark(const QString &bookId, const QString &cfi) {
    if (!m_db || bookId.isEmpty() || cfi.isEmpty())
        return;
    sqlite3_stmt *stmt = nullptr;
    if (sqlite3_prepare_v2(m_db, "DELETE FROM bookmarks WHERE book_id = ?1 AND cfi = ?2;", -1, &stmt, nullptr) != SQLITE_OK)
        return;
    bindText(stmt, 1, bookId);
    bindText(stmt, 2, cfi);
    sqlite3_step(stmt);
    sqlite3_finalize(stmt);
}

QVariantList BookStore::loadHighlights(const QString &bookId) const {
    QVariantList out;
    if (!m_db || bookId.isEmpty())
        return out;
    sqlite3_stmt *stmt = nullptr;
    if (sqlite3_prepare_v2(m_db,
                           "SELECT cfi, text, prefix, suffix, note, color, chapter, progress, created_at "
                           "FROM highlights WHERE book_id = ?1 ORDER BY progress ASC, created_at ASC, rowid ASC;",
                           -1, &stmt, nullptr) != SQLITE_OK)
        return out;
    bindText(stmt, 1, bookId);
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        QVariantMap hl;
        hl.insert(QStringLiteral("cfi"), columnText(stmt, 0));
        hl.insert(QStringLiteral("text"), columnText(stmt, 1));
        hl.insert(QStringLiteral("prefix"), columnText(stmt, 2));
        hl.insert(QStringLiteral("suffix"), columnText(stmt, 3));
        hl.insert(QStringLiteral("note"), columnText(stmt, 4));
        hl.insert(QStringLiteral("color"), columnText(stmt, 5));
        hl.insert(QStringLiteral("chapter"), columnText(stmt, 6));
        hl.insert(QStringLiteral("progress"), sqlite3_column_double(stmt, 7));
        hl.insert(QStringLiteral("createdAt"), static_cast<qint64>(sqlite3_column_int64(stmt, 8)));
        out.append(hl);
    }
    sqlite3_finalize(stmt);
    return out;
}

void BookStore::upsertHighlight(const QString &bookId, const QString &lastPath,
                                const QString &cfi, const QString &text,
                                const QString &prefix, const QString &suffix,
                                const QString &note, const QString &color,
                                const QString &chapter, double progress, qint64 createdAt) {
    if (!m_db || bookId.isEmpty() || cfi.isEmpty())
        return;
    ensureBookRow(bookId, lastPath);
    sqlite3_stmt *stmt = nullptr;
    if (sqlite3_prepare_v2(m_db,
                           "INSERT INTO highlights "
                           "(book_id, cfi, text, prefix, suffix, note, color, chapter, progress, created_at) "
                           "VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, ?10) "
                           "ON CONFLICT(book_id, cfi) DO UPDATE SET "
                           "text = CASE WHEN excluded.text <> '' THEN excluded.text ELSE highlights.text END, "
                           "prefix = CASE WHEN excluded.prefix <> '' THEN excluded.prefix ELSE highlights.prefix END, "
                           "suffix = CASE WHEN excluded.suffix <> '' THEN excluded.suffix ELSE highlights.suffix END, "
                           "note = excluded.note, color = excluded.color;",
                           -1, &stmt, nullptr) != SQLITE_OK)
        return;
    bindText(stmt, 1, bookId);
    bindText(stmt, 2, cfi);
    bindText(stmt, 3, text);
    bindText(stmt, 4, prefix);
    bindText(stmt, 5, suffix);
    bindText(stmt, 6, note);
    bindText(stmt, 7, color);
    bindText(stmt, 8, chapter);
    sqlite3_bind_double(stmt, 9, progress);
    sqlite3_bind_int64(stmt, 10, createdAt);
    sqlite3_step(stmt);
    sqlite3_finalize(stmt);
}

void BookStore::updateHighlight(const QString &bookId, const QString &cfi,
                                const QString &color, const QString &note) {
    if (!m_db || bookId.isEmpty() || cfi.isEmpty())
        return;
    sqlite3_stmt *stmt = nullptr;
    if (sqlite3_prepare_v2(m_db,
                           "UPDATE highlights SET color = ?1, note = ?2 WHERE book_id = ?3 AND cfi = ?4;",
                           -1, &stmt, nullptr) != SQLITE_OK)
        return;
    bindText(stmt, 1, color);
    bindText(stmt, 2, note);
    bindText(stmt, 3, bookId);
    bindText(stmt, 4, cfi);
    sqlite3_step(stmt);
    sqlite3_finalize(stmt);
}

void BookStore::deleteHighlight(const QString &bookId, const QString &cfi) {
    if (!m_db || bookId.isEmpty() || cfi.isEmpty())
        return;
    sqlite3_stmt *stmt = nullptr;
    if (sqlite3_prepare_v2(m_db, "DELETE FROM highlights WHERE book_id = ?1 AND cfi = ?2;", -1, &stmt, nullptr) != SQLITE_OK)
        return;
    bindText(stmt, 1, bookId);
    bindText(stmt, 2, cfi);
    sqlite3_step(stmt);
    sqlite3_finalize(stmt);
}
