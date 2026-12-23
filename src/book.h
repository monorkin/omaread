#pragma once

#include <QByteArray>
#include <QFile>
#include <QHash>
#include <QString>
#include <QVector>
#include <memory>

struct zip;

struct TocEntry {
    QString label;
    QString href;
    int depth = 0;
};

struct BookSection {
    QString id;
    QString href;
    QString title;
    QString baseDir;
    QString inlineHtml;
    bool linear = true;
    bool isImagePage = false;
    bool fixedLayout = false;
    int estimatedSize = 0;
};

class Book {
public:
    Book();
    ~Book();

    Book(const Book &) = delete;
    Book &operator=(const Book &) = delete;

    bool load(const QString &path, QString *errorOut = nullptr);

    QString path() const { return m_path; }
    QString title() const { return m_title; }
    QString author() const { return m_author; }
    QString language() const { return m_language; }
    bool isRtl() const { return m_rtl; }
    bool isFixedLayout() const { return m_fixedLayout; }
    QByteArray coverData() const { return m_coverData; }
    QString coverMime() const { return m_coverMime; }

    const QVector<TocEntry> &toc() const { return m_toc; }
    const QVector<BookSection> &sections() const { return m_sections; }
    int firstLinearSection() const;
    int nextLinearSection(int from) const;
    int prevLinearSection(int from) const;

    QString sectionHtml(int index) const;
    QString sectionPlainText(int index) const;
    QString sectionTitleFor(int index) const;
    QByteArray readResource(const QString &resolvedHref) const;
    QString footnoteHtml(const QString &id) const;
    QString extractFootnoteFromSection(int sectionIndex, const QString &elementId) const;
    int resolveHrefToSection(const QString &href, QString *fragmentOut = nullptr) const;
    double sectionStartFraction(int index) const;
    double sectionWeight(int index) const;
    int sectionForFraction(double fraction, double *localFractionOut = nullptr) const;

    static QString resolveRelativePath(const QString &baseDir, const QString &href);
    static QString dirOfPath(const QString &path);
    static QString stripHtmlToPlainText(const QString &html);

private:
    enum class Format { None, Epub, Cbz, Fb2, Mobi };

    bool loadEpub(const QString &path, QString *errorOut);
    bool loadCbz(const QString &path, QString *errorOut);
    bool loadFb2(const QString &path, QString *errorOut);
    bool loadMobi(const QString &path, QString *errorOut);

    QByteArray readZipEntry(const QString &entryName) const;
    void finalizeWeights();

    Format m_format = Format::None;
    QString m_path;
    QString m_title;
    QString m_author;
    QString m_language;
    QString m_uniqueIdentifier;
    bool m_rtl = false;
    bool m_fixedLayout = false;
    QByteArray m_coverData;
    QString m_coverMime;
    QVector<TocEntry> m_toc;
    QVector<BookSection> m_sections;
    QVector<double> m_sectionStarts;
    QVector<double> m_sectionWeights;

    struct zip *m_zip = nullptr;
    QHash<QString, qint64> m_zipIndexByName;
    QHash<QString, qint64> m_zipIndexByLower;
    QHash<QString, QString> m_obfuscatedFonts;

    QHash<QString, QByteArray> m_memoryResources;
    QHash<QString, QString> m_footnotes;
    QHash<QString, int> m_hrefToSection;

    struct MobiStore;
    std::unique_ptr<MobiStore> m_mobi;
};
