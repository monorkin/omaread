#include <QBuffer>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QLocalServer>
#include <QLocalSocket>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QToolButton>
#include <QtTest>
#include <zip.h>

#include "backend.h"
#include "book.h"
#include "filepicker.h"
#include "mainwindow.h"
#include "readerview.h"
#include "theme.h"
#include "translator.h"

namespace {

bool write(const QString &path, const QByteArray &contents) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

int lines(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll().count('\n') : 0;
}

QString fakeHyprctl(const QString &directory) {
    const QString command = directory + "/hyprctl";
    write(command, "#!/bin/bash\necho >> '" + directory.toUtf8() + "/calls'\ncat '" + directory.toUtf8()
                       + "/response.json'\n");
    QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return command;
}

QJsonObject readCatalog(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

QStringList placeholders(const QString &text) {
    static const QRegularExpression placeholder("%L?(?:[1-9][0-9]?|n)");
    QStringList found;
    for (auto it = placeholder.globalMatch(text); it.hasNext();)
        found << it.next().captured();
    found.sort();
    return found;
}

QMap<QString, bool> translatables(const QString &folder, QStringList *problems) {
    QMap<QString, bool> found;
    for (const QFileInfo &info : QDir(folder).entryInfoList({"*.qml", "*.js", "*.cpp", "*.h"}, QDir::Files)) {
        QFile file(info.filePath());
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QString code = QString::fromUtf8(file.readAll());
        qsizetype i = 0;
        auto literal = [&](QString *text) {
            const QChar quote = code[i++];
            for (; i < code.size() && code[i] != quote; ++i) {
                if (code[i] == '\\' && i + 1 < code.size()) {
                    const QChar escaped = code[++i];
                    const int digits = escaped == 'u' ? 4 : escaped == 'x' ? 2 : 0;
                    bool hex = false;
                    const ushort unit = code.mid(i + 1, digits).toUShort(&hex, 16);
                    if (digits && hex) {
                        *text += QChar(unit);
                        i += digits;
                    } else {
                        *text += escaped == 'n' ? QChar('\n') : escaped == 't' ? QChar('\t') : escaped;
                    }
                } else {
                    *text += code[i];
                }
            }
            ++i;
        };
        auto skipSpace = [&] {
            while (i < code.size() && code[i].isSpace())
                ++i;
        };
        while (i < code.size()) {
            const QChar c = code[i];
            if (code.mid(i, 2) == "//") {
                i = code.indexOf('\n', i);
                if (i < 0)
                    break;
            } else if (code.mid(i, 2) == "/*") {
                i = code.indexOf("*/", i + 2);
                if (i < 0)
                    break;
                i += 2;
            } else if (c == '"' || c == '\'') {
                QString skipped;
                literal(&skipped);
            } else if (c.isLetter() || c == '_') {
                const qsizetype start = i;
                while (i < code.size() && (code[i].isLetterOrNumber() || code[i] == '_'))
                    ++i;
                const QString word = code.mid(start, i - start);
                skipSpace();
                if ((word != "qsTr" && word != "tr") || i >= code.size() || code[i] != '(')
                    continue;
                ++i;
                skipSpace();
                if (i >= code.size() || (code[i] != '"' && code[i] != '\'')) {
                    *problems << info.fileName() + ": not a literal: " + code.mid(start, 40);
                    continue;
                }
                QString text;
                do {
                    literal(&text);
                    skipSpace();
                } while (i < code.size() && code[i] == '"');
                int depth = 0, commas = 0;
                while (i < code.size()) {
                    const QChar d = code[i];
                    if (d == '"' || d == '\'') {
                        QString skipped;
                        literal(&skipped);
                        continue;
                    }
                    if (d == '(' || d == '[' || d == '{')
                        ++depth;
                    else if ((d == ')' || d == ']' || d == '}') && depth-- == 0)
                        break;
                    else if (d == ',' && depth == 0)
                        ++commas;
                    ++i;
                }
                found[text] = found.value(text) || commas >= 2;
            } else {
                ++i;
            }
        }
    }
    return found;
}

bool writeZip(const QString &path, const QVector<QPair<QString, QByteArray>> &entries) {
    int err = 0;
    zip_t *z = zip_open(path.toUtf8().constData(), ZIP_CREATE | ZIP_TRUNCATE, &err);
    if (!z)
        return false;
    for (const auto &[name, data] : entries) {
        zip_source_t *src = zip_source_buffer(z, data.constData(), static_cast<zip_uint64_t>(data.size()), 0);
        if (!src || zip_file_add(z, name.toUtf8().constData(), src, ZIP_FL_OVERWRITE | ZIP_FL_ENC_UTF_8) < 0) {
            if (src)
                zip_source_free(src);
            zip_discard(z);
            return false;
        }
    }
    return zip_close(z) == 0;
}

bool writeSampleEpub(const QString &epubPath, const QByteArray &coverPng) {
    return writeZip(epubPath, {
        {"mimetype", "application/epub+zip"},
        {"META-INF/container.xml",
         "<?xml version=\"1.0\"?><container version=\"1.0\" xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\">"
         "<rootfiles><rootfile full-path=\"OEBPS/content.opf\" media-type=\"application/oebps-package+xml\"/></rootfiles></container>"},
        {"OEBPS/content.opf",
         "<?xml version=\"1.0\"?><package xmlns=\"http://www.idpf.org/2007/opf\" version=\"3.0\">"
         "<metadata xmlns:dc=\"http://purl.org/dc/elements/1.1/\"><dc:title>Sea Lantern</dc:title>"
         "<dc:creator>Clara Lindholm</dc:creator></metadata>"
         "<manifest><item id=\"nav\" href=\"nav.xhtml\" media-type=\"application/xhtml+xml\" properties=\"nav\"/>"
         "<item id=\"cov\" href=\"cover.png\" media-type=\"image/png\" properties=\"cover-image\"/>"
         "<item id=\"ch1\" href=\"ch1.xhtml\" media-type=\"application/xhtml+xml\"/></manifest>"
         "<spine><itemref idref=\"ch1\"/></spine></package>"},
        {"OEBPS/nav.xhtml",
         "<?xml version=\"1.0\"?><html xmlns=\"http://www.w3.org/1999/xhtml\" xmlns:epub=\"http://www.idpf.org/2007/ops\">"
         "<body><nav epub:type=\"toc\"><ol><li><a href=\"ch1.xhtml\">Chapter One</a></li></ol></nav></body></html>"},
        {"OEBPS/cover.png", coverPng},
        {"OEBPS/ch1.xhtml",
         "<?xml version=\"1.0\"?><html xmlns=\"http://www.w3.org/1999/xhtml\">"
         "<body><h1>Chapter One</h1><p>The barometer dropped before dusk.</p></body></html>"},
    });
}

QByteArray makeSolidPng(int w, int h, const QColor &color) {
    QImage img(w, h, QImage::Format_RGB32);
    img.fill(color);
    QByteArray out;
    QBuffer buf(&out);
    buf.open(QIODevice::WriteOnly);
    img.save(&buf, "PNG");
    return out;
}

void putBE16(QByteArray &b, int off, quint16 v) {
    b[off] = static_cast<char>((v >> 8) & 0xFF);
    b[off + 1] = static_cast<char>(v & 0xFF);
}

void putBE32(QByteArray &b, int off, quint32 v) {
    b[off] = static_cast<char>((v >> 24) & 0xFF);
    b[off + 1] = static_cast<char>((v >> 16) & 0xFF);
    b[off + 2] = static_cast<char>((v >> 8) & 0xFF);
    b[off + 3] = static_cast<char>(v & 0xFF);
}

QByteArray buildPdb(const QByteArray &magic8, const QVector<QByteArray> &records) {
    QByteArray out(78 + records.size() * 8, '\0');
    out.replace(60, 8, magic8.left(8));
    putBE16(out, 76, static_cast<quint16>(records.size()));
    quint32 offset = static_cast<quint32>(out.size());
    for (int i = 0; i < records.size(); ++i) {
        putBE32(out, 78 + i * 8, offset);
        offset += static_cast<quint32>(records[i].size());
    }
    for (const QByteArray &rec : records)
        out.append(rec);
    return out;
}

QByteArray buildExthRecord(quint32 type, const QByteArray &payload) {
    QByteArray r(8, '\0');
    putBE32(r, 0, type);
    putBE32(r, 4, static_cast<quint32>(8 + payload.size()));
    r.append(payload);
    return r;
}

QByteArray buildMobiRec0(quint16 compression, quint16 numTextRecords, quint16 encryption,
                         quint32 version, quint32 resourceStart, const QByteArray &title,
                         const QVector<QPair<quint32, QByteArray>> &exthItems,
                         quint32 fdst = 0xFFFFFFFFu, quint32 frag = 0xFFFFFFFFu,
                         quint32 skel = 0xFFFFFFFFu, quint32 indx = 0xFFFFFFFFu) {
    const quint32 mobiHdrLen = version >= 8 ? 248 : 232;
    QByteArray rec(16 + static_cast<int>(mobiHdrLen), '\0');
    putBE16(rec, 0, compression);
    putBE16(rec, 8, numTextRecords);
    putBE16(rec, 10, 4096);
    putBE16(rec, 12, encryption);
    rec.replace(16, 4, "MOBI");
    putBE32(rec, 20, mobiHdrLen);
    putBE32(rec, 24, 2);
    putBE32(rec, 28, 65001);
    putBE32(rec, 36, version);
    putBE32(rec, 108, resourceStart);
    putBE32(rec, 128, exthItems.isEmpty() ? 0u : 0x40u);
    putBE32(rec, 240, 0);
    putBE32(rec, 244, indx);
    if (version >= 8) {
        putBE32(rec, 192, fdst);
        putBE32(rec, 196, fdst == 0xFFFFFFFFu ? 0u : 2u);
        putBE32(rec, 248, frag);
        putBE32(rec, 252, skel);
    }
    if (!exthItems.isEmpty()) {
        QByteArray exth(12, '\0');
        exth.replace(0, 4, "EXTH");
        putBE32(exth, 8, static_cast<quint32>(exthItems.size()));
        for (const auto &[t, p] : exthItems)
            exth.append(buildExthRecord(t, p));
        while (exth.size() % 4 != 0)
            exth.append('\0');
        putBE32(exth, 4, static_cast<quint32>(exth.size()));
        rec.append(exth);
    }
    const quint32 titleOff = static_cast<quint32>(rec.size());
    rec.append(title);
    putBE32(rec, 84, titleOff);
    putBE32(rec, 88, static_cast<quint32>(title.size()));
    return rec;
}

QByteArray encodeVarLen(quint32 v) {
    QByteArray out;
    if (v >= (1u << 14))
        out.append(static_cast<char>((v >> 14) & 0x7Fu));
    if (v >= (1u << 7))
        out.append(static_cast<char>((v >> 7) & 0x7Fu));
    out.append(static_cast<char>((v & 0x7Fu) | 0x80u));
    return out;
}

QVector<QByteArray> buildSimpleIndx(const QVector<QPair<QByteArray, QVector<QPair<quint8, QVector<quint32>>>>> &entries,
                                    const QVector<QPair<quint8, quint8>> &tagDefs,
                                    const QByteArray &cncxPayload = QByteArray()) {
    QByteArray hdr(192, '\0');
    hdr.replace(0, 4, "INDX");
    putBE32(hdr, 4, 192);
    putBE32(hdr, 24, 1);
    putBE32(hdr, 28, 65001);
    putBE32(hdr, 52, cncxPayload.isEmpty() ? 0u : 1u);

    QByteArray tagx(12 + (tagDefs.size() + 1) * 4, '\0');
    tagx.replace(0, 4, "TAGX");
    putBE32(tagx, 4, static_cast<quint32>(tagx.size()));
    putBE32(tagx, 8, 1);
    for (int i = 0; i < tagDefs.size(); ++i) {
        const int o = 12 + i * 4;
        tagx[o] = static_cast<char>(tagDefs[i].first);
        tagx[o + 1] = static_cast<char>(tagDefs[i].second);
        tagx[o + 2] = static_cast<char>(1u << i);
        tagx[o + 3] = 0;
    }
    const int eofOff = 12 + tagDefs.size() * 4;
    tagx[eofOff + 3] = 1;
    hdr.append(tagx);

    QByteArray dataRec(192, '\0');
    dataRec.replace(0, 4, "INDX");
    putBE32(dataRec, 4, 192);
    putBE32(dataRec, 24, static_cast<quint32>(entries.size()));
    QVector<quint16> offsets;
    for (const auto &[name, tags] : entries) {
        offsets.append(static_cast<quint16>(dataRec.size()));
        dataRec.append(static_cast<char>(name.size()));
        dataRec.append(name);
        quint8 ctrl = 0;
        for (int i = 0; i < tagDefs.size(); ++i) {
            for (const auto &[tid, vals] : tags) {
                if (tid == tagDefs[i].first && !vals.isEmpty())
                    ctrl |= static_cast<quint8>(1u << i);
            }
        }
        dataRec.append(static_cast<char>(ctrl));
        for (int i = 0; i < tagDefs.size(); ++i) {
            for (const auto &[tid, vals] : tags) {
                if (tid == tagDefs[i].first && !vals.isEmpty()) {
                    for (quint32 v : vals)
                        dataRec.append(encodeVarLen(v));
                }
            }
        }
    }
    const quint32 idxtPos = static_cast<quint32>(dataRec.size());
    putBE32(dataRec, 20, idxtPos);
    dataRec.append("IDXT");
    for (quint16 o : offsets) {
        QByteArray ob(2, '\0');
        putBE16(ob, 0, o);
        dataRec.append(ob);
    }

    QVector<QByteArray> recs = {hdr, dataRec};
    if (!cncxPayload.isEmpty())
        recs.append(cncxPayload);
    return recs;
}

bool imageHasMultipleColors(const QImage &img) {
    if (img.isNull() || img.width() < 4 || img.height() < 4)
        return false;
    const QRgb first = img.pixel(img.width() / 2, img.height() / 2);
    for (int y = 0; y < img.height(); y += 4) {
        for (int x = 0; x < img.width(); x += 4) {
            if (img.pixel(x, y) != first)
                return true;
        }
    }
    return false;
}

class FakeFilePicker : public FilePicker {
    Q_OBJECT
public:
    explicit FakeFilePicker(QObject *parent = nullptr) : FilePicker(parent) {}
    QUrl nextUrl;
    int openCalls = 0;

    void openBook() override {
        ++openCalls;
        if (nextUrl.isValid())
            emit openSelected(nextUrl);
    }
};

}

class OmareadTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {}

    void nativeBookLoadsEpubCbzAndFb2() {
        QTemporaryDir dir;

        QImage coverImg(80, 120, QImage::Format_RGB32);
        coverImg.fill(Qt::darkBlue);
        QByteArray coverPng;
        QBuffer pngBuf(&coverPng);
        pngBuf.open(QIODevice::WriteOnly);
        QVERIFY(coverImg.save(&pngBuf, "PNG"));

        const QString epubPath = dir.filePath("novel.epub");
        QVERIFY(writeSampleEpub(epubPath, coverPng));

        Book epub;
        QString err;
        QVERIFY2(epub.load(epubPath, &err), qPrintable(err));
        QCOMPARE(epub.title(), QString("Sea Lantern"));
        QCOMPARE(epub.author(), QString("Clara Lindholm"));
        QVERIFY(!epub.coverData().isEmpty());
        QCOMPARE(epub.toc().size(), 1);
        QCOMPARE(epub.toc()[0].label, QString("Chapter One"));
        QVERIFY(epub.sectionPlainText(0).contains("barometer dropped"));

        const QString cbzPath = dir.filePath("comic.cbz");
        QVERIFY(writeZip(cbzPath, {
            {"01.png", coverPng},
            {"02.png", coverPng},
        }));
        Book cbz;
        QVERIFY2(cbz.load(cbzPath, &err), qPrintable(err));
        QVERIFY(!cbz.coverData().isEmpty());
        QCOMPARE(cbz.sections().size(), 1);
        QVERIFY(cbz.sections()[0].isImagePage);

        const QString fb2Path = dir.filePath("story.fb2");
        const QByteArray fb2Xml =
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
            "<FictionBook xmlns=\"http://www.gribuser.ru/xml/fictionbook/2.0\" xmlns:l=\"http://www.w3.org/1999/xlink\">"
            "<description><title-info><author><first-name>Jane</first-name><last-name>Doe</last-name></author>"
            "<book-title>Northern Wind</book-title><coverpage><image l:href=\"#cov\"/></coverpage></title-info></description>"
            "<body><section><title><p>Part I</p></title><p>Salt and cedar<a l:href=\"#n1\" type=\"note\">[1]</a>.</p></section></body>"
            "<body name=\"notes\"><section id=\"n1\"><p>A coastal footnote.</p></section></body>"
            "<binary id=\"cov\" content-type=\"image/png\">" + coverPng.toBase64() + "</binary>"
            "</FictionBook>";
        QVERIFY(write(fb2Path, fb2Xml));
        Book fb2;
        QVERIFY2(fb2.load(fb2Path, &err), qPrintable(err));
        QCOMPARE(fb2.title(), QString("Northern Wind"));
        QCOMPARE(fb2.author(), QString("Jane Doe"));
        QVERIFY(!fb2.coverData().isEmpty());
        QCOMPARE(fb2.toc().size(), 1);
        QVERIFY(fb2.footnoteHtml("n1").contains("coastal footnote"));
    }

    void epubEdgeCases() {
        QTemporaryDir dir;
        const QByteArray coverPng = makeSolidPng(64, 96, Qt::darkCyan);
        const QString epub2Path = dir.filePath("epub2.epub");
        QVERIFY(writeZip(epub2Path, {
            {"mimetype", "application/epub+zip"},
            {"META-INF/container.xml",
             "<?xml version=\"1.0\"?><container version=\"1.0\" xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\">"
             "<rootfiles><rootfile full-path=\"OPS/pkg.opf\" media-type=\"application/oebps-package+xml\"/></rootfiles></container>"},
            {"OPS/pkg.opf",
             "<?xml version=\"1.0\"?><package xmlns=\"http://www.idpf.org/2007/opf\" version=\"2.0\">"
             "<metadata xmlns:dc=\"http://purl.org/dc/elements/1.1/\">"
             "<dc:title>Old Harbor</dc:title><dc:creator>Author One</dc:creator><dc:creator>Author Two</dc:creator>"
             "</metadata>"
             "<manifest>"
             "<item id=\"ncx\" href=\"toc.ncx\" media-type=\"application/x-dtbncx+xml\"/>"
             "<item id=\"covimg\" href=\"images/cover.png\" media-type=\"image/png\"/>"
             "<item id=\"covdoc\" href=\"text/cover.xhtml\" media-type=\"application/xhtml+xml\"/>"
             "<item id=\"ch1\" href=\"text/My%20Chapter%201.xhtml\" media-type=\"application/xhtml+xml\"/>"
             "<item id=\"css\" href=\"styles/book.css\" media-type=\"text/css\"/>"
             "</manifest>"
             "<spine toc=\"ncx\" page-progression-direction=\"rtl\">"
             "<itemref idref=\"covdoc\"/><itemref idref=\"ch1\"/>"
             "</spine>"
             "<guide><reference type=\"cover\" title=\"Cover\" href=\"text/cover.xhtml\"/></guide>"
             "</package>"},
            {"OPS/toc.ncx",
             "<?xml version=\"1.0\"?><ncx xmlns=\"http://www.daisy.org/z3986/2005/ncx/\" version=\"2005-1\">"
             "<navMap><navPoint id=\"n1\"><navLabel><text>Part One</text></navLabel><content src=\"text/My%20Chapter%201.xhtml\"/>"
             "<navPoint id=\"n2\"><navLabel><text>Section 1.1</text></navLabel><content src=\"text/My%20Chapter%201.xhtml#s1\"/></navPoint>"
             "</navPoint></navMap></ncx>"},
            {"OPS/images/cover.png", coverPng},
            {"OPS/styles/book.css", "p { text-indent: 1.2em; }"},
            {"OPS/text/cover.xhtml",
             "<?xml version=\"1.0\"?><html xmlns=\"http://www.w3.org/1999/xhtml\" xmlns:xlink=\"http://www.w3.org/1999/xlink\">"
             "<body><svg viewBox=\"0 0 64 96\"><image xlink:href=\"../images/cover.png\" width=\"64\" height=\"96\"/></svg></body></html>"},
            {"OPS/text/My Chapter 1.xhtml",
             "<?xml version=\"1.0\"?><html xmlns=\"http://www.w3.org/1999/xhtml\">"
             "<head><title/><link rel=\"stylesheet\" href=\"../styles/book.css\"/></head>"
             "<body><a id=\"p1\"/><h1 id=\"s1\">Part One</h1><p>Percent encoded paths work.</p></body></html>"},
        }));

        Book book;
        QString err;
        QVERIFY2(book.load(epub2Path, &err), qPrintable(err));
        QCOMPARE(book.title(), QString("Old Harbor"));
        QCOMPARE(book.author(), QString("Author One, Author Two"));
        QVERIFY(book.isRtl());
        QCOMPARE(book.coverData(), coverPng);
        QCOMPARE(book.sections().size(), 2);
        QVERIFY(!book.sections()[0].linear);
        QCOMPARE(book.firstLinearSection(), 1);
        QCOMPARE(book.toc().size(), 2);
        QCOMPARE(book.toc()[0].depth, 0);
        QCOMPARE(book.toc()[1].depth, 1);
        QCOMPARE(book.toc()[1].label, QString("Section 1.1"));
        QVERIFY(book.sectionPlainText(1).contains("Percent encoded paths work"));
        QVERIFY(book.readResource("OPS/styles/book.css").contains("text-indent"));

        QString frag;
        QCOMPARE(book.resolveHrefToSection(book.toc()[1].href, &frag), 1);
        QCOMPARE(frag, QString("s1"));

        const QString badEpub = dir.filePath("corrupt.epub");
        QVERIFY(write(badEpub, "not a zip archive"));
        Book bad;
        QVERIFY(!bad.load(badEpub, &err));
        QVERIFY(!err.isEmpty());

        const QString noOpfEpub = dir.filePath("noopf.epub");
        QVERIFY(writeZip(noOpfEpub, {{"hello.txt", "world"}}));
        QVERIFY(!bad.load(noOpfEpub, &err));
        QVERIFY(!err.isEmpty());

        const QString drmEpub = dir.filePath("drm.epub");
        QVERIFY(writeZip(drmEpub, {
            {"mimetype", "application/epub+zip"},
            {"META-INF/container.xml",
             "<?xml version=\"1.0\"?><container version=\"1.0\" xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\">"
             "<rootfiles><rootfile full-path=\"content.opf\" media-type=\"application/oebps-package+xml\"/></rootfiles></container>"},
            {"META-INF/encryption.xml",
             "<?xml version=\"1.0\"?><encryption xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\" "
             "xmlns:enc=\"http://www.w3.org/2001/04/xmlenc#\">"
             "<enc:EncryptedData><enc:EncryptionMethod Algorithm=\"http://www.w3.org/2001/04/xmlenc#aes128-cbc\"/>"
             "<enc:CipherData><enc:CipherReference URI=\"ch1.xhtml\"/></enc:CipherData></enc:EncryptedData></encryption>"},
            {"content.opf",
             "<?xml version=\"1.0\"?><package xmlns=\"http://www.idpf.org/2007/opf\" version=\"3.0\">"
             "<metadata xmlns:dc=\"http://purl.org/dc/elements/1.1/\"><dc:title>Locked</dc:title></metadata>"
             "<manifest><item id=\"c1\" href=\"ch1.xhtml\" media-type=\"application/xhtml+xml\"/></manifest>"
             "<spine><itemref idref=\"c1\"/></spine></package>"},
            {"ch1.xhtml", "<html><body><p>locked</p></body></html>"},
        }));
        QVERIFY(!bad.load(drmEpub, &err));
        QVERIFY(err.contains("DRM"));

        const QByteArray rawFont = QByteArray(1200, 'F');
        QByteArray obfFont = rawFont;
        const QByteArray idpfKey = QCryptographicHash::hash("urn:uuid:12345678-1234-1234-1234-123456789abc",
                                                            QCryptographicHash::Sha1);
        for (int i = 0; i < 1040; ++i)
            obfFont[i] = static_cast<char>(static_cast<unsigned char>(obfFont[i])
                                           ^ static_cast<unsigned char>(idpfKey[i % idpfKey.size()]));
        const QString fxlEpub = dir.filePath("fxl-idpf.epub");
        QVERIFY(writeZip(fxlEpub, {
            {"mimetype", "application/epub+zip"},
            {"META-INF/container.xml",
             "<?xml version=\"1.0\"?><container version=\"1.0\" xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\">"
             "<rootfiles><rootfile full-path=\"OEBPS/content.opf\" media-type=\"application/oebps-package+xml\"/></rootfiles></container>"},
            {"META-INF/encryption.xml",
             "<?xml version=\"1.0\"?><encryption xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\" "
             "xmlns:enc=\"http://www.w3.org/2001/04/xmlenc#\">"
             "<enc:EncryptedData><enc:EncryptionMethod Algorithm=\"http://www.idpf.org/2008/embedding\"/>"
             "<enc:CipherData><enc:CipherReference URI=\"OEBPS/fonts/custom.ttf\"/></enc:CipherData></enc:EncryptedData></encryption>"},
            {"OEBPS/content.opf",
             "<?xml version=\"1.0\"?><package xmlns=\"http://www.idpf.org/2007/opf\" version=\"3.0\" unique-identifier=\"uid\">"
             "<metadata xmlns:dc=\"http://purl.org/dc/elements/1.1/\">"
             "<dc:identifier id=\"uid\">urn:uuid:12345678-1234-1234-1234-123456789abc</dc:identifier>"
             "<dc:title>Fixed Layout Book</dc:title><dc:language>ja-JP</dc:language>"
             "<meta property=\"rendition:layout\">pre-paginated</meta>"
             "</metadata>"
             "<manifest>"
             "<item id=\"f1\" href=\"fonts/custom.ttf\" media-type=\"font/ttf\"/>"
             "<item id=\"p1\" href=\"p1.xhtml\" media-type=\"application/xhtml+xml\"/>"
             "</manifest><spine><itemref idref=\"p1\"/></spine></package>"},
            {"OEBPS/fonts/custom.ttf", obfFont},
            {"OEBPS/p1.xhtml",
             "<html><head><meta name=\"viewport\" content=\"width=400, height=600\"/></head>"
             "<body><h1>Fixed Page</h1></body></html>"},
        }));
        Book fxl;
        QVERIFY2(fxl.load(fxlEpub, &err), qPrintable(err));
        QCOMPARE(fxl.language(), QString("ja-JP"));
        QVERIFY(fxl.isFixedLayout());
        QVERIFY(fxl.sections()[0].fixedLayout);
        QCOMPARE(fxl.readResource("OEBPS/fonts/custom.ttf"), rawFont);
    }

    void cbzAndFb2ZipEdgeCases() {
        QTemporaryDir dir;
        const QByteArray p1 = makeSolidPng(40, 40, Qt::red);
        const QByteArray p2 = makeSolidPng(40, 40, Qt::green);
        const QByteArray p10 = makeSolidPng(40, 40, Qt::blue);

        const QString cbzPath = dir.filePath("natural.cbz");
        QVERIFY(writeZip(cbzPath, {
            {"__MACOSX/page0.png", p1},
            {".hidden.png", p1},
            {"page10.png", p10},
            {"page2.png", p2},
            {"page1.png", p1},
        }));
        Book cbz;
        QString err;
        QVERIFY2(cbz.load(cbzPath, &err), qPrintable(err));
        QCOMPARE(cbz.coverData(), p1);
        QCOMPARE(cbz.sections().size(), 2);
        QCOMPARE(cbz.sections()[0].href, QString("page2.png"));
        QCOMPARE(cbz.sections()[1].href, QString("page10.png"));

        const QString singleCbz = dir.filePath("single.cbz");
        QVERIFY(writeZip(singleCbz, {{"only.png", p1}}));
        QVERIFY2(cbz.load(singleCbz, &err), qPrintable(err));
        QCOMPARE(cbz.sections().size(), 1);

        const QString emptyCbz = dir.filePath("empty.cbz");
        QVERIFY(writeZip(emptyCbz, {{"notes.txt", "no images"}}));
        QVERIFY(!cbz.load(emptyCbz, &err));

        const QByteArray fb2Xml =
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
            "<FictionBook xmlns=\"http://www.gribuser.ru/xml/fictionbook/2.0\" xmlns:l=\"http://www.w3.org/1999/xlink\">"
            "<description><title-info><book-title>Zipped Tale</book-title></title-info></description>"
            "<body><section><title><p>Ch 1</p></title><epigraph><p>A motto</p></epigraph>"
            "<poem><stanza><v>Line one</v></stanza></poem></section></body></FictionBook>";
        const QString fb2Zip = dir.filePath("tale.fb2.zip");
        QVERIFY(writeZip(fb2Zip, {{"tale.fb2", fb2Xml}}));
        Book fb2;
        QVERIFY2(fb2.load(fb2Zip, &err), qPrintable(err));
        QCOMPARE(fb2.title(), QString("Zipped Tale"));
        QVERIFY(fb2.sectionPlainText(0).contains("Line one"));

        const QString badFb2 = dir.filePath("broken.fb2");
        QVERIFY(write(badFb2, "<FictionBook><unclosed>"));
        QVERIFY(!fb2.load(badFb2, &err));
    }

    void mobiAndKf8Formats() {
        QTemporaryDir dir;
        const QByteArray coverPng = makeSolidPng(48, 64, Qt::darkMagenta);

        QByteArray mobiHtml =
            "<html><body><h1>First</h1><p>Hello world <a filepos=\"0000000105\">Jump</a> <img recindex=\"00001\"/></p>"
            "<mbp:pagebreak/><h1>Second</h1><p>After the break.</p></body></html>";
        const int targetPos = mobiHtml.indexOf("<h1>Second</h1>");
        mobiHtml.replace("0000000105", QByteArray::number(targetPos).rightJustified(10, '0'));
        QByteArray coverOff(4, '\0');
        putBE32(coverOff, 0, 0);
        const QByteArray rec0 = buildMobiRec0(1, 1, 0, 6, 2, "Fallback Title", {
            {100, "Mobi Author"},
            {503, "Mobi Novel"},
            {201, coverOff},
        });
        const QString mobiPath = dir.filePath("classic.mobi");
        QVERIFY(write(mobiPath, buildPdb("BOOKMOBI", {rec0, mobiHtml, coverPng})));

        Book mobi;
        QString err;
        QVERIFY2(mobi.load(mobiPath, &err), qPrintable(err));
        QCOMPARE(mobi.title(), QString("Mobi Novel"));
        QCOMPARE(mobi.author(), QString("Mobi Author"));
        QCOMPARE(mobi.coverData(), coverPng);
        QCOMPARE(mobi.sections().size(), 2);
        QCOMPARE(mobi.toc().size(), 2);
        QCOMPARE(mobi.toc()[1].label, QString("Second"));
        QVERIFY(mobi.sectionHtml(0).contains("mobi-res:0"));
        QVERIFY(mobi.sectionHtml(0).contains(QStringLiteral("href=\"mobi-1#fp-%1\"").arg(targetPos)));
        QVERIFY(mobi.sectionHtml(1).contains(QStringLiteral("id=\"fp-%1\"").arg(targetPos)));
        QCOMPARE(mobi.readResource("mobi-res:0"), coverPng);
        QVERIFY(mobi.sectionPlainText(1).contains("After the break"));

        QByteArray lz77;
        lz77.append("<p>abc");
        const quint16 backref = static_cast<quint16>(0x8000u | (3u << 3) | 0u);
        lz77.append(static_cast<char>((backref >> 8) & 0xFF));
        lz77.append(static_cast<char>(backref & 0xFF));
        lz77.append(static_cast<char>('z' | 0x80));
        lz77.append("</p>");
        const QByteArray lzRec0 = buildMobiRec0(2, 1, 0, 6, 2, "LZ77 Book", {});
        const QString lzPath = dir.filePath("palmdoc.mobi");
        QVERIFY(write(lzPath, buildPdb("BOOKMOBI", {lzRec0, lz77})));
        Book lzBook;
        QVERIFY2(lzBook.load(lzPath, &err), qPrintable(err));
        QCOMPARE(lzBook.title(), QString("LZ77 Book"));
        QVERIFY(lzBook.sectionPlainText(0).contains("abcabc z"));

        const QByteArray drmRec0 = buildMobiRec0(1, 1, 2, 6, 2, "Locked", {});
        const QString drmPath = dir.filePath("drm.azw");
        QVERIFY(write(drmPath, buildPdb("BOOKMOBI", {drmRec0, "<p>secret</p>"})));
        Book drmBook;
        QVERIFY(!drmBook.load(drmPath, &err));
        QVERIFY(err.contains("DRM"));

        const QByteArray skelHtml = "<html><head><link rel=\"stylesheet\" href=\"kindle:flow:0001\"/></head><body></body></html>";
        const QByteArray fragHtml = "<h1>KF8 Chapter</h1><p>Rich <img src=\"kindle:embed:0001\"/> text.</p>";
        const QByteArray cssFlow = "p { margin: 0.5em 0; }";
        const int insertPos = skelHtml.indexOf("</body>");
        QByteArray fullKf8 = skelHtml + fragHtml + cssFlow;

        QByteArray fdst(12 + 2 * 8, '\0');
        fdst.replace(0, 4, "FDST");
        putBE32(fdst, 4, 12);
        putBE32(fdst, 8, 2);
        putBE32(fdst, 12, 0);
        putBE32(fdst, 16, static_cast<quint32>(skelHtml.size() + fragHtml.size()));
        putBE32(fdst, 20, static_cast<quint32>(skelHtml.size() + fragHtml.size()));
        putBE32(fdst, 24, static_cast<quint32>(fullKf8.size()));

        const QVector<QByteArray> skelRecs = buildSimpleIndx(
            {{"SKEL000000", {{1, {1}}, {6, {0, static_cast<quint32>(skelHtml.size())}}}}},
            {{1, 1}, {6, 2}});
        const QVector<QByteArray> fragRecs = buildSimpleIndx(
            {{QByteArray::number(insertPos), {{6, {0, static_cast<quint32>(fragHtml.size())}}}}},
            {{6, 2}});
        QByteArray cncx;
        const QByteArray tocTitle = "KF8 Intro";
        cncx.append(encodeVarLen(static_cast<quint32>(tocTitle.size())));
        cncx.append(tocTitle);
        const QVector<QByteArray> ncxRecs = buildSimpleIndx(
            {{"00000000", {{3, {0}}, {4, {0}}, {6, {0}}}}},
            {{3, 1}, {4, 1}, {6, 1}}, cncx);

        const quint32 fdstIdx = 2;
        const quint32 skelIdx = 3;
        const quint32 fragIdx = skelIdx + static_cast<quint32>(skelRecs.size());
        const quint32 ncxIdx = fragIdx + static_cast<quint32>(fragRecs.size());
        const quint32 resIdx = ncxIdx + static_cast<quint32>(ncxRecs.size());

        const QByteArray kf8Rec0 = buildMobiRec0(1, 1, 0, 8, resIdx, "AZW3 Book", {
            {503, "AZW3 Book"},
            {100, "Kindle Author"},
            {201, coverOff},
        }, fdstIdx, fragIdx, skelIdx, ncxIdx);

        QVector<QByteArray> kf8Recs = {kf8Rec0, fullKf8, fdst};
        kf8Recs.append(skelRecs);
        kf8Recs.append(fragRecs);
        kf8Recs.append(ncxRecs);
        kf8Recs.append(coverPng);

        const QString azw3Path = dir.filePath("modern.azw3");
        QVERIFY(write(azw3Path, buildPdb("BOOKMOBI", kf8Recs)));

        Book kf8;
        QVERIFY2(kf8.load(azw3Path, &err), qPrintable(err));
        QCOMPARE(kf8.title(), QString("AZW3 Book"));
        QCOMPARE(kf8.author(), QString("Kindle Author"));
        QCOMPARE(kf8.coverData(), coverPng);
        QCOMPARE(kf8.sections().size(), 1);
        QVERIFY(kf8.sectionHtml(0).contains("mobi-res:0"));
        QVERIFY(kf8.sectionHtml(0).contains("mobi-flow:1"));
        QVERIFY(kf8.readResource("mobi-flow:1").contains("margin: 0.5em"));
        QVERIFY(kf8.sectionPlainText(0).contains("KF8 Chapter"));
        QCOMPARE(kf8.toc().size(), 1);
        QCOMPARE(kf8.toc()[0].label, QString("KF8 Intro"));

        QByteArray boundaryVal(4, '\0');
        putBE32(boundaryVal, 0, 2);
        const QByteArray comboMobi6Rec0 = buildMobiRec0(1, 1, 0, 6, 2 + resIdx, "Combo MOBI6", {
            {100, "Combo Author"},
            {503, "Combo Title"},
            {121, boundaryVal},
        });
        const QByteArray comboKf8Rec0 = buildMobiRec0(1, 1, 0, 8, resIdx, "", {
            {201, coverOff},
        }, fdstIdx, fragIdx, skelIdx, ncxIdx);
        QVector<QByteArray> comboRecs = {comboMobi6Rec0, "<p>Legacy MOBI6 text</p>", comboKf8Rec0, fullKf8, fdst};
        comboRecs.append(skelRecs);
        comboRecs.append(fragRecs);
        comboRecs.append(ncxRecs);
        comboRecs.append(coverPng);

        const QString comboPath = dir.filePath("combo.mobi");
        QVERIFY(write(comboPath, buildPdb("BOOKMOBI", comboRecs)));
        Book combo;
        QVERIFY2(combo.load(comboPath, &err), qPrintable(err));
        QCOMPARE(combo.title(), QString("Combo Title"));
        QCOMPARE(combo.author(), QString("Combo Author"));
        QCOMPARE(combo.coverData(), coverPng);
        QVERIFY(combo.sectionPlainText(0).contains("KF8 Chapter"));
        QVERIFY(!combo.sectionPlainText(0).contains("Legacy MOBI6"));

        QByteArray huffRec(24 + 256 * 4 + 64 * 4, '\0');
        huffRec.replace(0, 4, "HUFF");
        putBE32(huffRec, 4, 24);
        putBE32(huffRec, 8, 24);
        putBE32(huffRec, 12, 24 + 256 * 4);
        for (int i = 0; i < 256; ++i)
            putBE32(huffRec, 24 + i * 4, (static_cast<quint32>(2 * i) << 8) | 0x80u | 8u);
        QByteArray cdicRec(16 + 256 * 2, '\0');
        cdicRec.replace(0, 4, "CDIC");
        putBE32(cdicRec, 4, 16);
        putBE32(cdicRec, 8, 256);
        putBE32(cdicRec, 12, 8);
        QByteArray cdicEntries;
        for (int i = 0; i < 256; ++i) {
            const quint16 entryOff = static_cast<quint16>(256 * 2 + cdicEntries.size());
            putBE16(cdicRec, 16 + i * 2, entryOff);
            QByteArray e(3, '\0');
            putBE16(e, 0, 0x8001u);
            e[2] = static_cast<char>(i);
            cdicEntries.append(e);
        }
        cdicRec.append(cdicEntries);

        QByteArray huffRec0 = buildMobiRec0(17480, 1, 0, 6, 4, "HUFF Book", {});
        putBE32(huffRec0, 112, 2);
        putBE32(huffRec0, 116, 2);
        const QByteArray huffText = "<p>HUFF CDIC decoded cleanly!</p>";
        const QString huffPath = dir.filePath("huff.mobi");
        QVERIFY(write(huffPath, buildPdb("BOOKMOBI", {huffRec0, huffText, huffRec, cdicRec})));
        Book huffBook;
        QVERIFY2(huffBook.load(huffPath, &err), qPrintable(err));
        QCOMPARE(huffBook.title(), QString("HUFF Book"));
        QVERIFY(huffBook.sectionPlainText(0).contains("HUFF CDIC decoded cleanly!"));
    }

    void readerViewRenderingAndInteractions() {
        QTemporaryDir dir;
        const QByteArray platePng = makeSolidPng(120, 80, Qt::darkGreen);
        const QByteArray coverSvg =
            "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"200\" height=\"300\" viewBox=\"0 0 200 300\">"
            "<rect width=\"200\" height=\"300\" fill=\"#234\"/>"
            "<circle cx=\"100\" cy=\"150\" r=\"50\" fill=\"#f5c542\"/></svg>";

        QByteArray ch1Body;
        ch1Body += "<?xml version=\"1.0\"?><html xmlns=\"http://www.w3.org/1999/xhtml\" "
                   "xmlns:epub=\"http://www.idpf.org/2007/ops\" xmlns:xlink=\"http://www.w3.org/1999/xlink\">"
                   "<head><title/><link rel=\"stylesheet\" href=\"styles.css\"/></head><body>"
                   "<a id=\"top\"/><h1>Chapter One</h1>"
                   "<p>Opening sentence with a <a href=\"#fn1\" epub:type=\"noteref\">[1]</a> footnote.</p>"
                   "<aside id=\"fn1\" epub:type=\"footnote\"><p>Hidden footnote body.</p></aside>"
                   "<aside class=\"callout\"><p>Visible callout sidebar.</p></aside>"
                   "<blockquote><p>Quoted wisdom across lines.</p></blockquote>"
                   "<ul><li>Alpha bullet</li><li>Beta bullet</li></ul>"
                   "<table><tr><th>Key</th><th>Val</th></tr><tr><td>A</td><td>1</td></tr></table>"
                   "<pre><code>const x = 42;</code></pre><hr/>"
                   "<svg viewBox=\"0 0 120 80\"><image xlink:href=\"plate.png\" width=\"120\" height=\"80\"/></svg>"
                   "<svg width=\"80\" height=\"24\" viewBox=\"0 0 80 24\"><rect width=\"80\" height=\"24\" fill=\"#5b9bd5\"/></svg>";
        for (int i = 0; i < 28; ++i) {
            ch1Body += QStringLiteral(
                "<p>Paragraph %1 carries steady prose about coastal lighthouses, granite stairs, "
                "salt wind, brass Fresnel prisms, and long autumn evenings beside the sea.</p>").arg(i).toUtf8();
        }
        ch1Body += "</body></html>";

        const QByteArray ch2Body =
            "<?xml version=\"1.0\"?><html xmlns=\"http://www.w3.org/1999/xhtml\">"
            "<body><h1>Chapter Two</h1><p>Unique lighthouse beacon phrase for search.</p></body></html>";

        const QString epubPath = dir.filePath("torture.epub");
        QVERIFY(writeZip(epubPath, {
            {"mimetype", "application/epub+zip"},
            {"META-INF/container.xml",
             "<?xml version=\"1.0\"?><container version=\"1.0\" xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\">"
             "<rootfiles><rootfile full-path=\"OEBPS/content.opf\" media-type=\"application/oebps-package+xml\"/></rootfiles></container>"},
            {"OEBPS/content.opf",
             "<?xml version=\"1.0\"?><package xmlns=\"http://www.idpf.org/2007/opf\" version=\"3.0\">"
             "<metadata xmlns:dc=\"http://purl.org/dc/elements/1.1/\"><dc:title>Torture Test</dc:title><dc:creator>Tester</dc:creator></metadata>"
             "<manifest>"
             "<item id=\"nav\" href=\"nav.xhtml\" media-type=\"application/xhtml+xml\" properties=\"nav\"/>"
             "<item id=\"cov\" href=\"cover.svg\" media-type=\"image/svg+xml\" properties=\"cover-image\"/>"
             "<item id=\"covdoc\" href=\"cover.xhtml\" media-type=\"application/xhtml+xml\"/>"
             "<item id=\"css\" href=\"styles.css\" media-type=\"text/css\"/>"
             "<item id=\"plate\" href=\"plate.png\" media-type=\"image/png\"/>"
             "<item id=\"ch1\" href=\"ch1.xhtml\" media-type=\"application/xhtml+xml\"/>"
             "<item id=\"ch2\" href=\"ch2.xhtml\" media-type=\"application/xhtml+xml\"/>"
             "</manifest>"
             "<spine><itemref idref=\"covdoc\"/><itemref idref=\"ch1\"/><itemref idref=\"ch2\"/></spine>"
             "</package>"},
            {"OEBPS/nav.xhtml",
             "<?xml version=\"1.0\"?><html xmlns=\"http://www.w3.org/1999/xhtml\" xmlns:epub=\"http://www.idpf.org/2007/ops\">"
             "<body><nav epub:type=\"toc\"><ol><li><a href=\"ch1.xhtml\">Chapter One</a></li>"
             "<li><a href=\"ch2.xhtml\">Chapter Two</a></li></ol></nav></body></html>"},
            {"OEBPS/cover.svg", coverSvg},
            {"OEBPS/cover.xhtml", "<html><body><img src=\"cover.svg\"/></body></html>"},
            {"OEBPS/styles.css", "blockquote { border-left: 2px solid #888; padding-left: 10px; }"},
            {"OEBPS/plate.png", platePng},
            {"OEBPS/ch1.xhtml", ch1Body},
            {"OEBPS/ch2.xhtml", ch2Body},
        }));

        Translator translator(dir.path() + "/language");
        Theme theme(dir.path());
        Backend backend(nullptr, dir.filePath("state.json"));
        MainWindow window(&backend, &theme, &translator);
        window.resize(1120, 760);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));

        QVERIFY(backend.openFile(epubPath));
        QCOMPARE(backend.bookTitle(), QString("Torture Test"));
        QCOMPARE(backend.currentCfi(), QString("omaread:cover"));
        QVERIFY(imageHasMultipleColors(window.grab().toImage()));

        window.triggerKeySequence("Space");
        QVERIFY(backend.currentCfi().startsWith("omaread:loc:1:"));
        QCOMPARE(backend.chapterTitle(), QString("Chapter One"));
        QVERIFY(imageHasMultipleColors(window.grab().toImage()));

        auto *reader = window.findChild<ReaderView *>("readerView");
        QVERIFY(reader);
        QVERIFY(reader->canvasRectForText("Hidden footnote body").isNull());
        QVERIFY(!reader->canvasRectForText("Visible callout sidebar").isNull());
        QVERIFY(!reader->canvasRectForText("Quoted wisdom").isNull());
        QVERIFY(!reader->canvasRectForText("Alpha bullet").isNull());
        QVERIFY(!reader->canvasRectForText("const x = 42;").isNull());

        const QRectF fnRect = reader->canvasRectForText("[1]");
        QVERIFY(!fnRect.isNull());
        QTest::mouseClick(reader, Qt::LeftButton, Qt::NoModifier, fnRect.center().toPoint());
        QVERIFY(reader->footnoteText().contains("Hidden footnote body"));
        auto *fnPopup = window.findChild<QWidget *>("footnotePopup");
        QVERIFY(fnPopup && fnPopup->isVisible());
        window.triggerKeySequence("Escape");
        QVERIFY(!fnPopup->isVisible());

        const QRectF wordRect = reader->canvasRectForText("Opening");
        QVERIFY(!wordRect.isNull());
        QTest::mouseDClick(reader, Qt::LeftButton, Qt::NoModifier, wordRect.center().toPoint());
        auto *selPop = window.findChild<QWidget *>("selectionPopover");
        QVERIFY(selPop && selPop->isVisible());
        auto *greenSwatch = window.findChild<QToolButton *>("highlightSwatch_green");
        QVERIFY(greenSwatch);
        greenSwatch->click();
        QCOMPARE(backend.highlights().size(), 1);
        QVERIFY(!selPop->isVisible());

        QTest::mouseClick(reader, Qt::LeftButton, Qt::NoModifier, wordRect.center().toPoint());
        QVERIFY(window.notePopupOpen());
        window.triggerKeySequence("Escape");
        QVERIFY(!window.notePopupOpen());
        backend.removeHighlight(backend.highlights()[0].toMap().value("cfi").toString());
        QCOMPARE(backend.highlights().size(), 0);

        window.triggerKeySequence("Left");
        QCOMPARE(backend.currentCfi(), QString("omaread:cover"));
        window.triggerKeySequence("Space");
        QVERIFY(backend.currentCfi().startsWith("omaread:loc:1:"));

        const QString firstPageCfi = backend.currentCfi();
        window.triggerKeySequence("Space");
        QVERIFY(backend.currentCfi() != firstPageCfi);

        backend.startSearch("Unique lighthouse beacon");
        QCOMPARE(backend.searchResults().size(), 1);
        const QString matchCfi = backend.searchResults()[0].toMap().value("cfi").toString();
        QVERIFY(matchCfi.startsWith("omaread:hl:2:"));
        backend.goToTarget(matchCfi);
        QCOMPARE(backend.chapterTitle(), QString("Chapter Two"));
        QVERIFY(backend.canGoBack());

        window.triggerKeySequence("[");
        QVERIFY(backend.currentCfi().startsWith("omaread:loc:1:"));
        QVERIFY(backend.canGoForward());
        window.triggerKeySequence("]");
        QCOMPARE(backend.chapterTitle(), QString("Chapter Two"));

        window.triggerKeySequence("Left");
        QVERIFY(backend.currentCfi().startsWith("omaread:loc:1:"));

        backend.setPageColumns(1);
        QVERIFY(imageHasMultipleColors(window.grab().toImage()));
        backend.setPaginated(false);
        QVERIFY(imageHasMultipleColors(window.grab().toImage()));
        backend.setPaginated(true);
        backend.setPageColumns(2);

        backend.addHighlight("omaread:hl:1:0:40", "Chapter One", "blue", "Note on heading", "Chapter One", 0.05);
        backend.goToTarget("omaread:loc:1:0");
        QVERIFY(imageHasMultipleColors(window.grab().toImage()));

        for (const QString &mode : {QStringLiteral("fade"), QStringLiteral("swipe"), QStringLiteral("curl")}) {
            backend.setPageTransition(mode);
            window.triggerKeySequence("Space");
            QVERIFY(imageHasMultipleColors(window.grab().toImage()));
            window.triggerKeySequence("Left");
            QVERIFY(imageHasMultipleColors(window.grab().toImage()));
        }
        backend.setPageTransition("none");

        window.resize(900, 620);
        QTest::qWait(20);
        QVERIFY(imageHasMultipleColors(window.grab().toImage()));

        const QString cbzPath = dir.filePath("render.cbz");
        QVERIFY(writeZip(cbzPath, {
            {"01.png", makeSolidPng(120, 180, Qt::darkCyan)},
            {"02.png", makeSolidPng(120, 180, Qt::darkYellow)},
        }));
        QVERIFY(backend.openFile(cbzPath));
        QCOMPARE(backend.currentCfi(), QString("omaread:cover"));
        QVERIFY(imageHasMultipleColors(window.grab().toImage()));
        window.triggerKeySequence("Space");
        QVERIFY(backend.currentCfi().startsWith("omaread:loc:0:"));
        QVERIFY(imageHasMultipleColors(window.grab().toImage()));

        const QString fb2Path = dir.filePath("render.fb2");
        QVERIFY(write(fb2Path,
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
            "<FictionBook xmlns=\"http://www.gribuser.ru/xml/fictionbook/2.0\">"
            "<description><title-info><book-title>FB2 Render</book-title></title-info></description>"
            "<body><section><title><p>Opening</p></title>"
            "<p>Rendered native FictionBook paragraph.</p></section></body></FictionBook>"));
        QVERIFY(backend.openFile(fb2Path));
        QCOMPARE(backend.bookTitle(), QString("FB2 Render"));
        QVERIFY(!reader->canvasRectForText("Rendered native FictionBook").isNull());
        QVERIFY(imageHasMultipleColors(window.grab().toImage()));

        const QString mobiPath = dir.filePath("render.mobi");
        const QByteArray mobiRec0 = buildMobiRec0(1, 1, 0, 6, 2, "MOBI Render", {});
        QVERIFY(write(mobiPath, buildPdb("BOOKMOBI", {mobiRec0, "<html><body><h1>MOBI Head</h1><p>Rendered native MOBI paragraph.</p></body></html>"})));
        QVERIFY(backend.openFile(mobiPath));
        QCOMPARE(backend.bookTitle(), QString("MOBI Render"));
        QVERIFY(!reader->canvasRectForText("Rendered native MOBI").isNull());
        QVERIFY(imageHasMultipleColors(window.grab().toImage()));
    }

    void fidelityFeaturesRendering() {
        QTemporaryDir dir;
        const QString epubPath = dir.filePath("fidelity.epub");
        QFile fontFile(QStringLiteral(":/fonts/opendyslexic-regular.ttf"));
        QVERIFY(fontFile.open(QIODevice::ReadOnly));
        const QByteArray embeddedFontBytes = fontFile.readAll();

        const QByteArray ch1Html =
            "<?xml version=\"1.0\" encoding=\"utf-8\"?>"
            "<html xmlns=\"http://www.w3.org/1999/xhtml\" xmlns:epub=\"http://www.idpf.org/2007/ops\">"
            "<head><title/><link rel=\"stylesheet\" href=\"styles.css\"/></head><body>"
            "<h1 class=\"display\">Fidelity Showcase</h1>"
            "<p>Cross-file endnote reference <a href=\"endnotes.xhtml#en1\" epub:type=\"noteref\">[2]</a> inline.</p>"
            "<div class=\"tinted\"><p style=\"color:#001144;\">Dark navy text inside a tinted box stays legible.</p></div>"
            "<p>Legacy highlight anchor phrase preserved cleanly.</p>"
            "<p>日本語の長い段落はスペースがなくても右端で自動的に折り返されて複数行に分かれて表示されるべきです。"
            "さらに文章を続けて幅を確実に超えるようにします。灯台の光が秋の海面を静かに照らしていました。</p>"
            "</body></html>";

        const QByteArray endnotesHtml =
            "<?xml version=\"1.0\" encoding=\"utf-8\"?>"
            "<html xmlns=\"http://www.w3.org/1999/xhtml\" xmlns:epub=\"http://www.idpf.org/2007/ops\">"
            "<body><h1>Endnotes</h1>"
            "<aside id=\"en1\" epub:type=\"footnote\"><p>Cross-file endnote body from endnotes.xhtml.</p></aside>"
            "</body></html>";

        QVERIFY(writeZip(epubPath, {
            {"mimetype", "application/epub+zip"},
            {"META-INF/container.xml",
             "<?xml version=\"1.0\"?><container version=\"1.0\" xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\">"
             "<rootfiles><rootfile full-path=\"OEBPS/content.opf\" media-type=\"application/oebps-package+xml\"/></rootfiles></container>"},
            {"OEBPS/content.opf",
             "<?xml version=\"1.0\"?><package xmlns=\"http://www.idpf.org/2007/opf\" version=\"3.0\">"
             "<metadata xmlns:dc=\"http://purl.org/dc/elements/1.1/\">"
             "<dc:title>Fidelity Book</dc:title><dc:language>ja</dc:language></metadata>"
             "<manifest>"
             "<item id=\"css\" href=\"styles.css\" media-type=\"text/css\"/>"
             "<item id=\"fnt\" href=\"display.ttf\" media-type=\"font/ttf\"/>"
             "<item id=\"ch1\" href=\"ch1.xhtml\" media-type=\"application/xhtml+xml\"/>"
             "<item id=\"en\" href=\"endnotes.xhtml\" media-type=\"application/xhtml+xml\"/>"
             "</manifest><spine><itemref idref=\"ch1\"/><itemref idref=\"en\"/></spine></package>"},
            {"OEBPS/styles.css",
             "@font-face { font-family: 'BookDisplay'; src: url('display.ttf'); } "
             "h1.display { font-family: 'BookDisplay', serif; } "
             ".tinted { background-color: #e8f4fd; padding: 8px; border: 1px solid #336699; }"},
            {"OEBPS/display.ttf", embeddedFontBytes},
            {"OEBPS/ch1.xhtml", ch1Html},
            {"OEBPS/endnotes.xhtml", endnotesHtml},
        }));

        Translator translator(dir.path() + "/language");
        Theme theme(dir.path());
        Backend backend(nullptr, dir.filePath("state.json"));
        MainWindow window(&backend, &theme, &translator);
        window.resize(1040, 720);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));

        QVERIFY(backend.openFile(epubPath));
        auto *reader = window.findChild<ReaderView *>("readerView");
        QVERIFY(reader);
        QVERIFY(imageHasMultipleColors(window.grab().toImage()));

        const QRectF cjkStart = reader->canvasRectForText(QString::fromUtf8("日本語"));
        const QRectF cjkEnd = reader->canvasRectForText(QString::fromUtf8("照らしていました"));
        QVERIFY(!cjkStart.isNull());
        QVERIFY(!cjkEnd.isNull());
        QVERIFY(cjkEnd.top() > cjkStart.top() + 8.0);

        const QRectF enRef = reader->canvasRectForText("[2]");
        QVERIFY(!enRef.isNull());
        QTest::mouseClick(reader, Qt::LeftButton, Qt::NoModifier, enRef.center().toPoint());
        QVERIFY(reader->footnoteText().contains("Cross-file endnote body"));
        QVERIFY(backend.currentCfi().startsWith("omaread:loc:0:"));
        window.triggerKeySequence("Escape");
        QVERIFY(reader->footnoteText().isEmpty());

        backend.addHighlight("epubcfi(/6/4!/4/2,/1:0,/1:25)",
                             "Legacy highlight anchor phrase",
                             "pink", "Migrated note", "Fidelity", 0.2);
        const QRectF legacyRect = reader->canvasRectForText("Legacy highlight");
        QVERIFY(!legacyRect.isNull());
        QTest::mouseClick(reader, Qt::LeftButton, Qt::NoModifier, legacyRect.center().toPoint());
        QVERIFY(window.notePopupOpen());
        window.triggerKeySequence("Escape");
        QVERIFY(!window.notePopupOpen());

        QVERIFY(backend.locationLabel().startsWith("1 / "));
        const int totalPages = backend.locationLabel().section('/', 1).trimmed().toInt();
        QVERIFY(totalPages >= 2);
        backend.goToTarget("OEBPS/endnotes.xhtml");
        const int endnotePage = backend.locationLabel().section('/', 0, 0).trimmed().toInt();
        QVERIFY(endnotePage >= 2);

        const QString fxlPath = dir.filePath("fixed.epub");
        QVERIFY(writeZip(fxlPath, {
            {"mimetype", "application/epub+zip"},
            {"META-INF/container.xml",
             "<?xml version=\"1.0\"?><container version=\"1.0\" xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\">"
             "<rootfiles><rootfile full-path=\"content.opf\" media-type=\"application/oebps-package+xml\"/></rootfiles></container>"},
            {"content.opf",
             "<?xml version=\"1.0\"?><package xmlns=\"http://www.idpf.org/2007/opf\" version=\"3.0\">"
             "<metadata xmlns:dc=\"http://purl.org/dc/elements/1.1/\">"
             "<dc:title>Fixed Canvas</dc:title><meta property=\"rendition:layout\">pre-paginated</meta></metadata>"
             "<manifest><item id=\"p1\" href=\"p1.xhtml\" media-type=\"application/xhtml+xml\"/></manifest>"
             "<spine><itemref idref=\"p1\"/></spine></package>"},
            {"p1.xhtml",
             "<html><head><meta name=\"viewport\" content=\"width=400, height=600\"/></head>"
             "<body style=\"background:#223344;\"><h1 style=\"color:#f5c542;\">Fixed Layout Plate</h1></body></html>"},
        }));
        QVERIFY(backend.openFile(fxlPath));
        QVERIFY(!reader->canvasRectForText("Fixed Layout Plate").isNull());
        QVERIFY(imageHasMultipleColors(window.grab().toImage()));

        const QString cbzSpread = dir.filePath("spread.cbz");
        QVERIFY(writeZip(cbzSpread, {
            {"01.png", makeSolidPng(200, 300, Qt::darkBlue)},
            {"02.png", makeSolidPng(200, 300, Qt::darkRed)},
            {"03.png", makeSolidPng(200, 300, Qt::darkGreen)},
            {"04.png", makeSolidPng(200, 300, Qt::darkMagenta)},
        }));
        backend.setPageColumns(2);
        QVERIFY(backend.openFile(cbzSpread));
        QCOMPARE(backend.currentCfi(), QString("omaread:cover"));
        window.triggerKeySequence("Space");
        QCOMPARE(backend.locationLabel(), QString("1–2 / 3"));
        QVERIFY(imageHasMultipleColors(window.grab().toImage()));
        window.triggerKeySequence("Space");
        QCOMPARE(backend.locationLabel(), QString("3 / 3"));
        QCOMPARE(backend.progress(), 1.0);
        QVERIFY(imageHasMultipleColors(window.grab().toImage()));

        const QByteArray starPng = makeSolidPng(44, 44, Qt::white);
        const QByteArray coverPlatePng = makeSolidPng(400, 600, Qt::darkRed);
        const QString layoutEpub = dir.filePath("layout-checks.epub");
        QVERIFY(writeZip(layoutEpub, {
            {"mimetype", "application/epub+zip"},
            {"META-INF/container.xml",
             "<?xml version=\"1.0\"?><container version=\"1.0\" xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\">"
             "<rootfiles><rootfile full-path=\"OEBPS/content.opf\" media-type=\"application/oebps-package+xml\"/></rootfiles></container>"},
            {"OEBPS/content.opf",
             "<?xml version=\"1.0\"?><package xmlns=\"http://www.idpf.org/2007/opf\" version=\"3.0\">"
             "<metadata xmlns:dc=\"http://purl.org/dc/elements/1.1/\"><dc:title>Layout Checks</dc:title></metadata>"
             "<manifest>"
             "<item id=\"nav\" href=\"nav.xhtml\" media-type=\"application/xhtml+xml\" properties=\"nav\"/>"
             "<item id=\"cov\" href=\"cover.png\" media-type=\"image/png\" properties=\"cover-image\"/>"
             "<item id=\"star\" href=\"star.png\" media-type=\"image/png\"/>"
             "<item id=\"cvi\" href=\"book_cvi_r1.xhtml\" media-type=\"application/xhtml+xml\"/>"
             "<item id=\"css\" href=\"book.css\" media-type=\"text/css\"/>"
             "<item id=\"ch1\" href=\"ch1.xhtml\" media-type=\"application/xhtml+xml\"/>"
             "</manifest><spine><itemref idref=\"cvi\"/><itemref idref=\"ch1\"/></spine></package>"},
            {"OEBPS/nav.xhtml",
             "<?xml version=\"1.0\"?><html xmlns=\"http://www.w3.org/1999/xhtml\" xmlns:epub=\"http://www.idpf.org/2007/ops\">"
             "<body><nav epub:type=\"toc\"><ol>"
             "<li><a href=\"book_cvi_r1.xhtml\">Cover</a></li>"
             "<li><a href=\"ch1.xhtml\">Chapter 4</a></li></ol></nav></body></html>"},
            {"OEBPS/cover.png", coverPlatePng},
            {"OEBPS/star.png", starPng},
            {"OEBPS/book.css",
             "p { text-indent: 1.5em; } "
             ".ch-head { text-align: center; } "
             ".ornament { text-align: center; text-indent: 0; } "
             "hr.rule { width: 30%; margin: 0.5em auto; }"},
            {"OEBPS/book_cvi_r1.xhtml", "<html><body><img src=\"cover.png\"/></body></html>"},
            {"OEBPS/ch1.xhtml",
             "<html><head><link rel=\"stylesheet\" href=\"book.css\"/></head><body>"
             "<div class=\"ch-head\"><hr class=\"rule\"/><p class=\"ornament\"><img src=\"star.png\"/></p><h2>Chapter 4</h2></div>"
             "<p>First page before forced break<sup>1</sup>.</p>"
             "<div style=\"page-break-before: always;\"><p>Second page after forced break.</p></div>"
             "</body></html>"},
        }));

        Book layoutBook;
        QString layoutErr;
        QVERIFY2(layoutBook.load(layoutEpub, &layoutErr), qPrintable(layoutErr));
        QVERIFY(!layoutBook.sections()[0].linear);
        QCOMPARE(layoutBook.firstLinearSection(), 1);

        window.resize(720, 1080);
        QTest::qWait(20);
        backend.setPageColumns(1);
        backend.setLineSpacing("tight");
        QVERIFY(backend.openFile(layoutEpub));
        QCOMPARE(backend.currentCfi(), QString("omaread:cover"));
        window.triggerKeySequence("Space");
        QVERIFY(backend.currentCfi().startsWith("omaread:loc:1:"));

        const QRectF starRect = reader->firstImageCanvasRect();
        QVERIFY(!starRect.isNull());
        QVERIFY2(std::abs(starRect.center().x() - reader->width() * 0.5) < 20.0,
                 qPrintable(QStringLiteral("star center=%1 readerMid=%2").arg(starRect.center().x()).arg(reader->width() * 0.5)));

        QVERIFY(!reader->canvasRectForText("First page before forced break").isNull());
        QVERIFY(reader->canvasRectForText("Second page after forced break").isNull());
        window.triggerKeySequence("Space");
        QVERIFY(!reader->canvasRectForText("Second page after forced break").isNull());

        backend.goToTarget("OEBPS/book_cvi_r1.xhtml");
        const QRectF plateRect = reader->firstImageCanvasRect();
        QVERIFY(!plateRect.isNull());
        QVERIFY(std::abs(plateRect.center().x() - reader->width() * 0.5) < 20.0);
        QVERIFY(std::abs(plateRect.center().y() - reader->height() * 0.5) < 20.0);

        const QByteArray svgWrapper =
            "<svg xmlns=\"http://www.w3.org/2000/svg\" xmlns:xlink=\"http://www.w3.org/1999/xlink\" viewBox=\"0 0 120 80\">"
            "<image width=\"120\" height=\"80\" xlink:href=\"real-plate.png\"/></svg>";
        const QByteArray realPlate = makeSolidPng(120, 80, Qt::darkGreen);
        const QString qaEdgeEpub = dir.filePath("qa-real-edges.epub");
        QVERIFY(writeZip(qaEdgeEpub, {
            {"mimetype", "application/epub+zip"},
            {"META-INF/container.xml",
             "<?xml version=\"1.0\"?><container version=\"1.0\" xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\">"
             "<rootfiles><rootfile full-path=\"OEBPS/content.opf\" media-type=\"application/oebps-package+xml\"/></rootfiles></container>"},
            {"OEBPS/content.opf",
             "<?xml version=\"1.0\"?><package xmlns=\"http://www.idpf.org/2007/opf\" version=\"3.0\">"
             "<metadata xmlns:dc=\"http://purl.org/dc/elements/1.1/\"><dc:title>Real QA Edges</dc:title></metadata>"
             "<manifest>"
             "<item id=\"css\" href=\"style.css\" media-type=\"text/css\"/>"
             "<item id=\"svgw\" href=\"wrap.svg\" media-type=\"image/svg+xml\"/>"
             "<item id=\"plt\" href=\"real-plate.png\" media-type=\"image/png\"/>"
             "<item id=\"ch1\" href=\"ch1.xhtml\" media-type=\"application/xhtml+xml\"/>"
             "</manifest><spine><itemref idref=\"ch1\"/></spine></package>"},
            {"OEBPS/style.css",
             "html { max-width: 14em; } "
             "div.chapter { page-break-before: always; } "
             "nav[epub\\:type~='landmarks'] { display: none; }"},
            {"OEBPS/wrap.svg", svgWrapper},
            {"OEBPS/real-plate.png", realPlate},
            {"OEBPS/ch1.xhtml",
             "<?xml version=\"1.0\" encoding=\"utf-8\"?>"
             "<html xmlns=\"http://www.w3.org/1999/xhtml\" xmlns:epub=\"http://www.idpf.org/2007/ops\">"
             "<head><title/><link rel=\"stylesheet\" href=\"style.css\"/></head><body>"
             "<nav epub:type=\"page-list\" hidden=\"\"><ol><li><a href=\"#p1\">Page 999</a></li></ol></nav>"
             "<div hidden=\"hidden\"><p>Secret hidden div</p></div>"
             "<p id=\"p1\">Visible intro paragraph before stylesheet chapter break.</p>"
             "<p><img src=\"wrap.svg\"/></p>"
             "<div class=\"chapter\"><h2>Stylesheet Break Chapter</h2><p>Starts cleanly on page two.</p></div>"
             "</body></html>"},
        }));

        window.resize(1120, 760);
        QTest::qWait(20);
        backend.setPageColumns(1);
        QVERIFY(backend.openFile(qaEdgeEpub));
        QVERIFY(reader->canvasRectForText("Page 999").isNull());
        QVERIFY(reader->canvasRectForText("Secret hidden div").isNull());
        QVERIFY(!reader->canvasRectForText("Visible intro paragraph").isNull());
        QVERIFY(reader->canvasRectForText("Stylesheet Break Chapter").isNull());
        QVERIFY(!reader->firstImageCanvasRect().isNull());
        window.triggerKeySequence("Space");
        QVERIFY(!reader->canvasRectForText("Stylesheet Break Chapter").isNull());

        QByteArray mathBody =
            "<?xml version=\"1.0\" encoding=\"utf-8\"?>"
            "<html xmlns=\"http://www.w3.org/1999/xhtml\"><head><title/></head><body>"
            "<h1>Linear Equations</h1>"
            "<p>Version 2.30<br/>Copyright 2004.<br/><br/>Inline map "
            "<math xmlns=\"http://www.w3.org/1998/Math/MathML\">"
            "<mi>T</mi><mo>:</mo><mi>V</mi><mo>&#x2192;</mo><mi>V</mi></math> and fraction "
            "<math xmlns=\"http://www.w3.org/1998/Math/MathML\">"
            "<mfrac><mrow><mn>3</mn><mn>3</mn><msub><mi>x</mi><mn>1</mn></msub></mrow><msqrt><mi>n</mi></msqrt></mfrac></math>.</p>"
            "<math display=\"block\" xmlns=\"http://www.w3.org/1998/Math/MathML\">"
            "<mfenced open=\"[\" close=\"]\" separators=\"\"><mtable>"
            "<mtr><mtd><mn>1</mn></mtd><mtd><mn>0</mn></mtd></mtr>"
            "<mtr><mtd><mn>0</mn></mtd><mtd><mn>1</mn></mtd></mtr>"
            "</mtable></mfenced></math>";
        for (int i = 0; i < 60; ++i)
            mathBody += "<p><span class=\"a\" data-k=\"v\"/>Repeated prose line for O(N) normalization speed.</p>";
        mathBody += "</body></html>";

        const QString mathEpub = dir.filePath("mathml.epub");
        QVERIFY(writeZip(mathEpub, {
            {"mimetype", "application/epub+zip"},
            {"META-INF/container.xml",
             "<?xml version=\"1.0\"?><container version=\"1.0\" xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\">"
             "<rootfiles><rootfile full-path=\"content.opf\" media-type=\"application/oebps-package+xml\"/></rootfiles></container>"},
            {"content.opf",
             "<?xml version=\"1.0\"?><package xmlns=\"http://www.idpf.org/2007/opf\" version=\"3.0\">"
             "<metadata xmlns:dc=\"http://purl.org/dc/elements/1.1/\"><dc:title>MathML Check</dc:title></metadata>"
             "<manifest><item id=\"c1\" href=\"ch1.xhtml\" media-type=\"application/xhtml+xml\"/></manifest>"
             "<spine><itemref idref=\"c1\"/></spine></package>"},
            {"ch1.xhtml", mathBody},
        }));

        QVERIFY(backend.openFile(mathEpub));
        const QRectF verRect = reader->canvasRectForText("Version");
        const QRectF numRect = reader->canvasRectForText("2.30");
        QVERIFY(!verRect.isNull() && !numRect.isNull());
        QVERIFY2(numRect.left() - verRect.right() < 40.0,
                 qPrintable(QStringLiteral("br line stretched: gap=%1").arg(numRect.left() - verRect.right())));
        QVERIFY(!reader->canvasRectForText("33x1").isNull() || !reader->canvasRectForText("33").isNull());
        const QRectF inlineBefore = reader->canvasRectForText("fraction");
        const QRectF inlineFrac = reader->canvasRectForText("33");
        QVERIFY(!inlineBefore.isNull() && !inlineFrac.isNull());
        QVERIFY2(inlineFrac.left() >= inlineBefore.right() - 4.0 && inlineFrac.width() < 120.0,
                 qPrintable(QStringLiteral("inline frac broke out of line: beforeRight=%1 fracLeft=%2 fracW=%3")
                                .arg(inlineBefore.right()).arg(inlineFrac.left()).arg(inlineFrac.width())));
        QVERIFY(imageHasMultipleColors(window.grab().toImage()));

        QCOMPARE(Book::stripHtmlToPlainText("<html><head><!-- <link href=\"a\"/> hidden --></head><body><p>Clean text</p></body></html>"),
                 QString("Clean text"));

        const QString qaPass2Epub = dir.filePath("qa-pass2.epub");
        QByteArray ch2Long = "<?xml version=\"1.0\" encoding=\"utf-8\"?><html xmlns=\"http://www.w3.org/1999/xhtml\">"
                             "<head><title>Hidden Title</title><!-- <meta a=\"b\"/> comment --></head><body>";
        for (int i = 0; i < 45; ++i)
            ch2Long += QStringLiteral("<p>Chapter two filler paragraph %1 with ordinary sentences across lines.</p>").arg(i).toUtf8();
        ch2Long += "<p>Target needle quantum harmonic oscillator deep inside chapter two.</p></body></html>";
        QVERIFY(writeZip(qaPass2Epub, {
            {"mimetype", "application/epub+zip"},
            {"META-INF/container.xml",
             "<?xml version=\"1.0\"?><container version=\"1.0\" xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\">"
             "<rootfiles><rootfile full-path=\"OEBPS/content.opf\" media-type=\"application/oebps-package+xml\"/></rootfiles></container>"},
            {"OEBPS/content.opf",
             "<?xml version=\"1.0\"?><package xmlns=\"http://www.idpf.org/2007/opf\" version=\"3.0\">"
             "<metadata xmlns:dc=\"http://purl.org/dc/elements/1.1/\"><dc:title>QA Pass 2</dc:title></metadata>"
             "<manifest>"
             "<item id=\"hcss\" href=\"horizontal.css\" media-type=\"text/css\"/>"
             "<item id=\"vcss\" href=\"vertical.css\" media-type=\"text/css\"/>"
             "<item id=\"c1\" href=\"ch1.xhtml\" media-type=\"application/xhtml+xml\"/>"
             "<item id=\"c2\" href=\"ch2.xhtml\" media-type=\"application/xhtml+xml\"/>"
             "</manifest><spine><itemref idref=\"c1\"/><itemref idref=\"c2\"/></spine></package>"},
            {"OEBPS/horizontal.css", ".main_text { margin-bottom: 4em; }"},
            {"OEBPS/vertical.css", ".main_text { margin-left: 14em; }"},
            {"OEBPS/ch1.xhtml",
             "<?xml version=\"1.0\" encoding=\"utf-8\"?>"
             "<html xmlns=\"http://www.w3.org/1999/xhtml\"><head>"
             "<link rel=\"alternate stylesheet\" type=\"text/css\" href=\"horizontal.css\" class=\"horizontal\"/>"
             "<link rel=\"stylesheet\" type=\"text/css\" href=\"vertical.css\" class=\"vertical\"/>"
             "</head><body><section class=\"main_text\">"
             "<h2>Canvas Block Heading</h2>"
             "<canvas style=\"width:16em;height:6em;border:1px solid black;\">Canvas fallback box</canvas>"
             "<p>Paragraph strictly below canvas without overlap.</p>"
             "<p style=\"text-indent:1.5em;\">岡の<ruby>城下<rt>じょうか</rt></ruby>へ進む。</p>"
             "</section></body></html>"},
            {"OEBPS/ch2.xhtml", ch2Long},
        }));

        QVERIFY(backend.openFile(qaPass2Epub));
        const QRectF hRect = reader->canvasRectForText("Canvas Block Heading");
        const QRectF cRect = reader->canvasRectForText("Canvas fallback box");
        const QRectF pRect = reader->canvasRectForText("Paragraph strictly below canvas");
        QVERIFY(!hRect.isNull() && !cRect.isNull() && !pRect.isNull());
        QVERIFY2(cRect.top() >= hRect.bottom() - 1.0, "canvas overlapped heading");
        QVERIFY2(pRect.top() >= cRect.bottom() + 40.0, "canvas overlapped following paragraph");
        QVERIFY2(pRect.left() < reader->width() * 0.35, "vertical.css margin-left leaked into horizontal view");
        const QRectF rbRect = reader->canvasRectForText("城下");
        const QRectF rtRect = reader->canvasRectForText("じょうか");
        const QRectF afterRuby = reader->canvasRectForText("へ");
        QVERIFY(!rbRect.isNull() && !rtRect.isNull() && !afterRuby.isNull());
        QVERIFY2(rtRect.center().y() < rbRect.top() + 2.0, "ruby rt should sit above rb");
        QVERIFY2(afterRuby.left() >= rbRect.right() - 2.0, "ruby rb overlapped following text");

        backend.startSearch("quantum harmonic oscillator");
        QCOMPARE(backend.searchResults().size(), 1);
        backend.goToTarget(backend.searchResults()[0].toMap().value("cfi").toString());
        QVERIFY2(!reader->canvasRectForText("quantum harmonic oscillator").isNull(),
                 "cross-section search jump did not land on the matching page");

        backend.setPageColumns(2);
        backend.goToFraction(0.0);
        auto *slider = window.findChild<QWidget *>("progressSlider");
        QVERIFY(slider);
        QTest::qWait(10);
        const QRect sliderStartRect = slider->geometry();
        const QString startTotal = backend.locationLabel().section('/', 1).trimmed();
        backend.goToFraction(1.0);
        QTest::qWait(10);
        QCOMPARE(slider->geometry(), sliderStartRect);
        QCOMPARE(backend.progress(), 1.0);
        const QString endLabel = backend.locationLabel();
        const QString endTotal = endLabel.section('/', 1).trimmed();
        QCOMPARE(endTotal, startTotal);
        const QString endLeft = endLabel.section('/', 0, 0).trimmed();
        QVERIFY2(endLeft == endTotal || endLeft.endsWith(QStringLiteral("–") + endTotal),
                 qPrintable(QStringLiteral("last spread label=%1").arg(endLabel)));
    }

    void backendRejectsMissingAndUnsupportedFiles() {
        QTemporaryDir dir;
        Backend backend(nullptr, dir.filePath("state.json"));

        QVERIFY(!backend.openFile(dir.filePath("missing.epub")));
        QVERIFY(!backend.hasBook());
        QVERIFY(!backend.errorMessage().isEmpty());

        const QString pdf = dir.filePath("notes.pdf");
        QVERIFY(write(pdf, "%PDF-1.7"));
        QVERIFY(!backend.openFile(pdf));
        QVERIFY(!backend.hasBook());
        QVERIFY(backend.errorMessage().contains("notes.pdf"));
    }

    void backendOpensPersistsPositionBookmarksAndStyle() {
        QTemporaryDir dir;
        const QString bookPath = dir.filePath("sample.epub");
        QVERIFY(write(bookPath, "PK\x03\x04dummy"));
        const QString statePath = dir.filePath("state.json");

        FakeFilePicker picker;
        picker.nextUrl = QUrl::fromLocalFile(bookPath);

        {
            Backend backend(&picker, statePath);
            backend.pickBook();
            QCOMPARE(picker.openCalls, 1);
            QVERIFY(backend.hasBook());
            QCOMPARE(backend.bookPath(), bookPath);

            backend.onBookLoaded("The Test Book", "Ada Lovelace",
                                 R"([{"label":"Chapter 1","href":"ch1.xhtml","depth":0}])");
            QCOMPARE(backend.bookTitle(), QString("The Test Book"));
            QCOMPARE(backend.bookAuthor(), QString("Ada Lovelace"));
            QCOMPARE(backend.toc().size(), 1);
            QVERIFY(!backend.loading());

            backend.onRelocate("epubcfi(/6/4!/4/2)", 0.42, "Chapter 1", "12 / 30", true, false);
            QCOMPARE(backend.currentCfi(), QString("epubcfi(/6/4!/4/2)"));
            QCOMPARE(backend.chapterTitle(), QString("Chapter 1"));
            QVERIFY(qFuzzyCompare(backend.progress(), 0.42));
            QVERIFY(backend.canGoBack());
            QVERIFY(!backend.canGoForward());

            backend.toggleBookmark();
            QVERIFY(backend.bookmarked());
            QCOMPARE(backend.bookmarks().size(), 1);

            QCOMPARE(backend.lineSpacing(), QString("normal"));
            QCOMPARE(backend.margins(), QString("normal"));
            QCOMPARE(backend.pageTransition(), QString("none"));

            backend.increaseFontSize();
            backend.setLineSpacing("wide");
            backend.setMargins("narrow");
            backend.setFontFamily("dyslexic");
            backend.setPageTransition("curl");
            backend.togglePageColumns();
            backend.togglePaginated();
            QCOMPARE(backend.fontSize(), 21);
            QCOMPARE(backend.lineSpacing(), QString("wide"));
            QCOMPARE(backend.margins(), QString("narrow"));
            QCOMPARE(backend.fontFamily(), QString("dyslexic"));
            QCOMPARE(backend.pageTransition(), QString("curl"));
            QCOMPARE(backend.pageColumns(), 1);
            QVERIFY(!backend.paginated());
        }

        Backend restored(nullptr, statePath);
        QCOMPARE(restored.fontSize(), 21);
        QCOMPARE(restored.lineSpacing(), QString("wide"));
        QCOMPARE(restored.margins(), QString("narrow"));
        QCOMPARE(restored.fontFamily(), QString("dyslexic"));
        QCOMPARE(restored.pageTransition(), QString("curl"));
        QCOMPARE(restored.pageColumns(), 1);
        QVERIFY(!restored.paginated());

        restored.cycleFontFamily();
        QCOMPARE(restored.fontFamily(), QString("serif"));
        restored.cycleFontFamily();
        QCOMPARE(restored.fontFamily(), QString("sans"));
        restored.cycleFontFamily();
        QCOMPARE(restored.fontFamily(), QString("mono"));
        restored.cycleFontFamily();
        QCOMPARE(restored.fontFamily(), QString("dyslexic"));

        QVERIFY(restored.openFile(bookPath));
        QCOMPARE(restored.currentCfi(), QString("epubcfi(/6/4!/4/2)"));
        QVERIFY(qFuzzyCompare(restored.progress(), 0.42));
        QVERIFY(restored.bookmarked());
        QCOMPARE(restored.bookmarks().size(), 1);

        restored.toggleBookmark();
        QVERIFY(!restored.bookmarked());
        QCOMPARE(restored.bookmarks().size(), 0);
    }

    void backendPersistsHighlightsAndNotes() {
        QTemporaryDir dir;
        const QString bookPath = dir.filePath("highlights.epub");
        QVERIFY(write(bookPath, "PK\x03\x04dummy"));
        const QString statePath = dir.filePath("state.json");

        {
            Backend backend(nullptr, statePath);
            backend.setStubReader(true);
            QVERIFY(backend.openFile(bookPath));
            backend.onBookLoaded("Meditations", "Marcus Aurelius", "[]");

            const QString cfi2 = backend.addHighlight("epubcfi(/6/6!/4/2,/1:0,/1:20)",
                                                      "The obstacle is the way.",
                                                      "blue", "Re-read this.", "Book V", 0.55);
            const QString cfi1 = backend.addHighlight("epubcfi(/6/4!/4/2,/1:0,/1:18)",
                                                      "You have power over your mind.",
                                                      "green", "", "Book IV", 0.20);
            QCOMPARE(cfi1, QString("epubcfi(/6/4!/4/2,/1:0,/1:18)"));
            QCOMPARE(cfi2, QString("epubcfi(/6/6!/4/2,/1:0,/1:20)"));
            QCOMPARE(backend.highlightColor(), QString("green"));
            QCOMPARE(backend.highlights().size(), 2);
            QCOMPARE(backend.highlights()[0].toMap().value("cfi").toString(), cfi1);
            QCOMPARE(backend.highlights()[1].toMap().value("cfi").toString(), cfi2);

            backend.updateHighlight(cfi1, "pink", "  Core stoic principle  ");
            QCOMPARE(backend.highlightColor(), QString("pink"));
            const QVariantMap updated = backend.highlightByCfi(cfi1);
            QCOMPARE(updated.value("color").toString(), QString("pink"));
            QCOMPARE(updated.value("note").toString(), QString("Core stoic principle"));
            QVERIFY(backend.highlightsJson().contains("Core stoic principle"));
        }

        Backend restored(nullptr, statePath);
        restored.setStubReader(true);
        QCOMPARE(restored.highlightColor(), QString("pink"));
        QVERIFY(restored.openFile(bookPath));
        QCOMPARE(restored.highlights().size(), 2);
        QCOMPARE(restored.highlights()[0].toMap().value("note").toString(),
                 QString("Core stoic principle"));
        QCOMPARE(restored.highlights()[1].toMap().value("color").toString(),
                 QString("blue"));

        restored.removeHighlight("epubcfi(/6/4!/4/2,/1:0,/1:18)");
        QCOMPARE(restored.highlights().size(), 1);
        QVERIFY(restored.highlightByCfi("epubcfi(/6/4!/4/2,/1:0,/1:18)").isEmpty());
    }

    void backendSqliteConcurrencyRenameMigrationAndSelfHealing() {
        QTemporaryDir dir;
        const QString bookA = dir.filePath("book-a.epub");
        const QString bookB = dir.filePath("book-b.epub");
        const QString movedA = dir.filePath("renamed-folder/book-a-moved.epub");
        QVERIFY(write(bookA, "PK\x03\x04content-book-alpha-unique-payload"));
        QVERIFY(write(bookB, "PK\x03\x04content-book-beta-different-payload"));

        const QString configPath = dir.filePath("cfg/config.json");
        const QString dbPath = dir.filePath("data/books.db");

        {
            Backend win1(nullptr, configPath, dbPath);
            Backend win2(nullptr, configPath, dbPath);
            win1.setStubReader(true);
            win2.setStubReader(true);

            QVERIFY(win1.openFile(bookA));
            QVERIFY(win2.openFile(bookB));
            QVERIFY(win1.bookId() != win2.bookId());

            win1.onRelocate("omaread:loc:2:120", 0.35, "Ch 2", "10 / 28", false, false);
            win1.toggleBookmark();
            win1.addHighlight("omaread:hl:2:10:25", "Alpha quote", "green", "Alpha note", "Ch 2", 0.35, "before ", " after");

            win2.onRelocate("omaread:loc:4:400", 0.70, "Ch 4", "20 / 28", false, false);
            win2.addHighlight("omaread:hl:4:5:18", "Beta quote", "blue", "Beta note", "Ch 4", 0.70);

            Backend win1Same(nullptr, configPath, dbPath);
            win1Same.setStubReader(true);
            QVERIFY(win1Same.openFile(bookA));
            win1Same.addHighlight("omaread:hl:2:50:70", "Second alpha", "pink", "", "Ch 2", 0.40);
            win1.onRelocate("omaread:loc:2:200", 0.42, "Ch 2", "12 / 28", false, false);
        }

        QVERIFY(QFileInfo::exists(configPath));
        QVERIFY(QFileInfo::exists(dbPath));

        QDir().mkpath(QFileInfo(movedA).absolutePath());
        QVERIFY(QFile::rename(bookA, movedA));

        Backend verify(nullptr, configPath, dbPath);
        verify.setStubReader(true);
        QVERIFY(verify.openFile(movedA));
        QCOMPARE(verify.currentCfi(), QString("omaread:loc:2:200"));
        QVERIFY(qFuzzyCompare(verify.progress(), 0.42));
        QCOMPARE(verify.bookmarks().size(), 1);
        QCOMPARE(verify.highlights().size(), 2);
        QCOMPARE(verify.highlights()[0].toMap().value("prefix").toString(), QString("before"));
        QCOMPARE(verify.highlights()[0].toMap().value("suffix").toString(), QString("after"));

        QVERIFY(verify.openFile(bookB));
        QCOMPARE(verify.currentCfi(), QString("omaread:loc:4:400"));
        QCOMPARE(verify.highlights().size(), 1);
        QCOMPARE(verify.highlights()[0].toMap().value("note").toString(), QString("Beta note"));

        const QString legacyBook = dir.filePath("legacy-book.epub");
        QVERIFY(write(legacyBook, "PK\x03\x04legacy-book-bytes"));
        const QString migDir = dir.filePath("migrate");
        QDir().mkpath(migDir);
        const QString legacyJson = migDir + "/state.json";
        const QString legacyPayload = QStringLiteral(
            "{\"style\":{\"fontSize\":23,\"fontFamily\":\"mono\",\"margins\":\"wide\"},"
            "\"positions\":{\"%1\":{\"cfi\":\"omaread:loc:1:88\",\"progress\":0.61}},"
            "\"bookmarks\":{\"%1\":[{\"cfi\":\"omaread:loc:1:88\",\"label\":\"Legacy Ch\",\"progress\":0.61,\"createdAt\":100}]},"
            "\"highlights\":{\"%1\":[{\"cfi\":\"omaread:hl:1:10:20\",\"text\":\"Migrated quote\",\"note\":\"Kept\",\"color\":\"blue\",\"chapter\":\"Legacy Ch\",\"progress\":0.61,\"createdAt\":101}]}}")
            .arg(legacyBook);
        QVERIFY(write(legacyJson, legacyPayload.toUtf8()));

        Backend migrated(nullptr, migDir + "/config.json", migDir + "/books.db");
        migrated.setStubReader(true);
        QCOMPARE(migrated.fontSize(), 23);
        QCOMPARE(migrated.fontFamily(), QString("mono"));
        QCOMPARE(migrated.margins(), QString("wide"));
        QVERIFY(migrated.openFile(legacyBook));
        QCOMPARE(migrated.currentCfi(), QString("omaread:loc:1:88"));
        QCOMPARE(migrated.bookmarks().size(), 1);
        QCOMPARE(migrated.highlights().size(), 1);
        QCOMPARE(migrated.highlights()[0].toMap().value("note").toString(), QString("Kept"));

        const QString healEpub = dir.filePath("self-heal.epub");
        QVERIFY(writeZip(healEpub, {
            {"mimetype", "application/epub+zip"},
            {"META-INF/container.xml",
             "<?xml version=\"1.0\"?><container version=\"1.0\" xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\">"
             "<rootfiles><rootfile full-path=\"content.opf\" media-type=\"application/oebps-package+xml\"/></rootfiles></container>"},
            {"content.opf",
             "<?xml version=\"1.0\"?><package xmlns=\"http://www.idpf.org/2007/opf\" version=\"3.0\">"
             "<metadata xmlns:dc=\"http://purl.org/dc/elements/1.1/\"><dc:title>Heal</dc:title></metadata>"
             "<manifest><item id=\"c1\" href=\"ch1.xhtml\" media-type=\"application/xhtml+xml\"/></manifest>"
             "<spine><itemref idref=\"c1\"/></spine></package>"},
            {"ch1.xhtml",
             "<html><body><p>First target word appears here in context alpha. "
             "Second target word appears here in context beta.</p></body></html>"},
        }));
        Translator tr(dir.path() + "/lang");
        Theme th(dir.path());
        Backend healBackend(nullptr, dir.filePath("heal-cfg.json"), dir.filePath("heal.db"));
        MainWindow healWin(&healBackend, &th, &tr);
        healWin.resize(900, 640);
        healWin.show();
        QVERIFY(QTest::qWaitForWindowExposed(&healWin));
        QVERIFY(healBackend.openFile(healEpub));
        healBackend.addHighlight("omaread:hl:0:0:5", "target word", "yellow", "beta one",
                                 "Heal", 0.5, "Second", "appears here in context beta");
        auto *healReader = healWin.findChild<ReaderView *>("readerView");
        QVERIFY(healReader);
        const QRectF secondWordRect = healReader->canvasRectForText("Second target word");
        QVERIFY(!secondWordRect.isNull());
        QTest::mouseClick(healReader, Qt::LeftButton, Qt::NoModifier,
                          QPoint(static_cast<int>(secondWordRect.center().x()),
                                 static_cast<int>(secondWordRect.center().y())));
        QVERIFY(healWin.notePopupOpen());
    }

    void backendOpensDroppedUrlsAndUriLists() {
        QTemporaryDir dir;
        const QString bookPath = dir.filePath("My Novel.epub");
        const QString notePath = dir.filePath("readme.txt");
        QVERIFY(write(bookPath, "PK\x03\x04dummy"));
        QVERIFY(write(notePath, "hello"));

        Backend backend(nullptr, dir.filePath("state.json"));
        backend.setStubReader(true);

        QVERIFY(backend.openDroppedData({QUrl::fromLocalFile(notePath), QUrl::fromLocalFile(bookPath)}, {}, {}));
        QCOMPARE(backend.bookPath(), bookPath);

        Backend fromUriList(nullptr, dir.filePath("state2.json"));
        fromUriList.setStubReader(true);
        const QString uriList = QStringLiteral("# comment\r\n") + QUrl::fromLocalFile(bookPath).toString() + "\r\n";
        QVERIFY(fromUriList.openDroppedData({}, uriList, {}));
        QCOMPARE(fromUriList.bookPath(), bookPath);

        Backend fromPlain(nullptr, dir.filePath("state3.json"));
        fromPlain.setStubReader(true);
        QVERIFY(fromPlain.openDroppedData({}, {}, QUrl::fromLocalFile(bookPath).toString()));
        QCOMPARE(fromPlain.bookPath(), bookPath);
    }

    void themeFallsBack() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QColor("black"));
        QVERIFY(!theme.light());
        QCOMPARE(theme.radius(), 0);
    }

    void themeReadsThePalette() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/colors.toml", "mode = \"light\"\n"
                                                         "theme_type = \"dark\"\n"
                                                         "accent = \"#112233\"\n"
                                                         "bg = #fafafa # paper\n"
                                                         "foreground = '#202020'\n"
                                                         "color1 = \"#aa0000\"\n"));

        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#112233"));
        QCOMPARE(theme.accentForeground(), QColor("white"));
        QCOMPARE(theme.background(), QColor("#fafafa"));
        QCOMPARE(theme.foreground(), QColor("#202020"));
        QCOMPARE(theme.colors().value("red").value<QColor>(), QColor("#aa0000"));
        QVERIFY(theme.light());
    }

    void themeAsksHyprlandAgainOnlyWhenItReloads() {
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));

        Theme theme(dir.path(), nullptr, command, events.fullServerName());
        QTRY_VERIFY(events.hasPendingConnections());
        QLocalSocket *hyprland = events.nextPendingConnection();
        QTRY_COMPARE(lines(hypr.filePath("calls")), 2);
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":10}"));
        QTest::qWait(300);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("activewindow>>kitty,~\nconfigrel");
        hyprland->flush();
        QTest::qWait(100);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("oaded>>\n");
        QTRY_COMPARE(theme.radius(), 10);
        QCOMPARE(lines(hypr.filePath("calls")), 3);
    }

    void themeReachesHyprlandOnceItListens() {
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        Theme theme(dir.path(), nullptr, command, hypr.filePath("events.sock"));
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":8}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));
        QTRY_VERIFY_WITH_TIMEOUT(events.hasPendingConnections(), 5000);
        QTRY_COMPARE(theme.radius(), 8);
    }

    void translatorFallsBackToEnglish() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Save").isNull());
    }

    void translatorFollowsTheLanguageFile() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "pt-BR\n"));
        QVERIFY(write(dir.path() + "/pt.json", R"({"Save": "Guardar", "Open": "Abrir"})"));
        QVERIFY(write(dir.path() + "/pt-BR.json", R"({"Save": "Salvar"})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("pt-BR"));
        QCOMPARE(translator.translate("Main", "Save"), QString("Salvar"));
        QCOMPARE(translator.translate("Main", "Open"), QString("Abrir"));
        QVERIFY(translator.translate("Main", "Quit").isNull());
    }

    void translatorSeesAFirstPick() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/da.json", R"({"Save": "Gem"})"));
        Translator translator(dir.path() + "/omarchy/language", dir.path());
        QVERIFY(QDir(dir.path()).mkpath("omarchy"));
        QVERIFY(write(dir.path() + "/omarchy/language", "da\n"));
        QTRY_COMPARE(translator.translate("Main", "Save"), QString("Gem"));
    }

    void translatorPicksPluralForms() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "ru\n"));
        QVERIFY(write(dir.path() + "/en.json", R"({"%n clips": {"one": "%n clip", "other": "%n clips"},
                                                   "%n files": {"one": "%n file", "other": "%n files"}})"));
        QVERIFY(write(dir.path() + "/ru.json", R"({"%n clips": {"one": "%n клип", "few": "%n клипа", "many": "%n клипов", "other": "%n клипа"}})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 21), QString("%n клип"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 22), QString("%n клипа"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 25), QString("%n клипов"));
        QCOMPARE(translator.translate("Main", "%n files", nullptr, 21), QString("%n files"));
    }

    void englishCatalogListsEveryString() {
        const QString sources = QFileInfo(QFINDTESTDATA("../src/mainwindow.cpp")).absolutePath();
        QStringList problems;
        const QMap<QString, bool> used = translatables(sources, &problems);
        const QJsonObject english = readCatalog(sources + "/i18n/en.json");
        for (auto it = used.begin(); it != used.end(); ++it) {
            const QJsonValue value = english.value(it.key());
            if (value.isUndefined())
                problems << "missing from en.json: " + it.key();
            else if (it.value() && (value.toObject().keys() != QStringList{"one", "other"}
                                    || value.toObject().value("other").toString() != it.key()))
                problems << "counted, so needs its one and other forms: " + it.key();
            else if (!it.value() && value.toString() != it.key())
                problems << "should be itself: " + it.key();
        }
        for (const QString &key : english.keys())
            if (!used.contains(key))
                problems << "in en.json but no source translates it: " + key;
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void catalogsMatchTheEnglishOne() {
        const QString folder = QFileInfo(QFINDTESTDATA("../src/i18n/en.json")).absolutePath();
        const QJsonObject english = readCatalog(folder + "/en.json");
        QStringList problems;
        for (const QFileInfo &file : QDir(folder).entryInfoList({"*.json"}, QDir::Files)) {
            const QString code = file.completeBaseName();
            const QJsonObject catalog = readCatalog(file.filePath());
            if (catalog.isEmpty())
                problems << code + ": not a JSON object, or empty";
            QSet<QString> categories{"other", Translator::pluralCategory(code, 1000000)};
            for (long long n = 0; n <= 1000; ++n)
                categories << Translator::pluralCategory(code, n);
            for (auto it = catalog.begin(); it != catalog.end(); ++it) {
                const QString where = code + ": " + it.key() + ": ";
                const QJsonValue source = english.value(it.key());
                if (source.isUndefined()) {
                    problems << where + "not in en.json";
                } else if (source.isString()) {
                    if (!it.value().isString() || it.value().toString().isEmpty())
                        problems << where + "needs a translation";
                    else if (placeholders(it.value().toString()) != placeholders(it.key()))
                        problems << where + "has other placeholders than the English";
                } else {
                    const QJsonObject forms = it.value().toObject();
                    const QStringList wanted = placeholders(source.toObject().value("other").toString());
                    for (const QString &category : categories)
                        if (forms.value(category).toString().isEmpty())
                            problems << where + "needs its " + category + " form";
                    for (auto form = forms.begin(); form != forms.end(); ++form) {
                        const QStringList has = placeholders(form.value().toString());
                        QStringList needed = wanted;
                        if (form.key() != "other")
                            needed.removeIf([&](const QString &p) { return p.endsWith('n') && !has.contains(p); });
                        if (has != needed)
                            problems << where + form.key() + " has other placeholders than the English";
                    }
                }
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void windowLoadsAndAnswersTheKeyboard() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        const QString bookPath = dir.filePath("moby.epub");
        QVERIFY(write(bookPath, "PK\x03\x04dummy"));

        FakeFilePicker picker;
        picker.nextUrl = QUrl::fromLocalFile(bookPath);
        Backend backend(&picker, dir.filePath("state.json"));
        backend.setStubReader(true);

        MainWindow window(&backend, &theme, &translator);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        window.activateWindow();
        QTest::qWait(20);

        auto *openBtn = window.findChild<QPushButton *>("openButton");
        QVERIFY(openBtn);
        QCOMPARE(openBtn->property("accentFg").value<QColor>(), theme.accentForeground());

        QTest::keyClick(&window, Qt::Key_O);
        QVERIFY(!backend.hasBook());
        window.triggerKeySequence("Ctrl+O");
        QVERIFY(backend.hasBook());
        backend.onBookLoaded("Moby-Dick", "Herman Melville",
                             R"([{"label":"Loomings","href":"ch1.xhtml","depth":0}])");
        backend.onRelocate("omaread:loc:0:12", 0.15, "Loomings", "3 / 20", false, false);

        auto *stubTitle = window.findChild<QLabel *>("stubBookTitle");
        QVERIFY(stubTitle);
        QCOMPARE(stubTitle->text(), QString("Moby-Dick"));

        QSignalSpy navSpy(&backend, &Backend::readerNavigate);
        window.triggerKeySequence("Space");
        QCOMPARE(navSpy.count(), 1);
        QCOMPARE(navSpy.first().first().toString(), QString("next"));

        QVERIFY(!window.sidebarOpen());
        window.triggerKeySequence("T");
        QVERIFY(window.sidebarOpen());
        window.triggerKeySequence("Escape");
        QVERIFY(!window.sidebarOpen());

        window.triggerKeySequence("A");
        QVERIFY(window.appearanceOpen());
        auto *appearancePopup = window.findChild<QWidget *>("typographyPopup");
        QVERIFY(appearancePopup);
        QVERIFY(appearancePopup->x() > window.width() / 2);
        QVERIFY(appearancePopup->y() >= 48);
        auto *dyslexicBtn = window.findChild<QPushButton *>("fontButton_dyslexic");
        QVERIFY(dyslexicBtn);
        dyslexicBtn->click();
        QCOMPARE(backend.fontFamily(), QString("dyslexic"));
        auto *serifBtn = window.findChild<QPushButton *>("fontButton_serif");
        QVERIFY(serifBtn);
        serifBtn->click();
        QCOMPARE(backend.fontFamily(), QString("serif"));
        window.triggerKeySequence("Escape");
        QVERIFY(!window.appearanceOpen());

        const int beforeSize = backend.fontSize();
        window.triggerKeySequence("=");
        QCOMPARE(backend.fontSize(), beforeSize + 2);
        window.triggerKeySequence("-");
        QCOMPARE(backend.fontSize(), beforeSize);

        auto *ribbon = window.findChild<QWidget *>("pageBookmarkRibbon");
        QVERIFY(ribbon);
        QVERIFY(!ribbon->isVisible());
        window.triggerKeySequence("B");
        QVERIFY(backend.bookmarked());
        QVERIFY(ribbon->isVisible());
        const int twoPageX = ribbon->x();
        QCOMPARE(backend.pageColumns(), 2);
        window.triggerKeySequence("C");
        QCOMPARE(backend.pageColumns(), 1);
        QVERIFY(ribbon->x() > twoPageX + 100);
        window.triggerKeySequence("A");
        QVERIFY(window.appearanceOpen());
        QVERIFY(appearancePopup->x() > window.width() / 2);
        QVERIFY(appearancePopup->y() >= 48);
        window.triggerKeySequence("Escape");
        QVERIFY(!window.appearanceOpen());
        window.triggerKeySequence("C");
        QCOMPARE(backend.pageColumns(), 2);
        window.triggerKeySequence("B");
        QVERIFY(!ribbon->isVisible());

        window.triggerKeySequence("N");
        QVERIFY(window.sidebarOpen());
        QCOMPARE(window.sidebarTab(), 2);
        window.triggerKeySequence("Escape");
        QVERIFY(!window.sidebarOpen());

        auto *selectionPopover = window.findChild<QWidget *>("selectionPopover");
        QVERIFY(selectionPopover);
        QVERIFY(!selectionPopover->isVisible());
        backend.onTextSelected("omaread:hl:0:0:15", "Call me Ishmael.",
                               "Loomings", 0.15, 220, 260, 140, 22);
        QVERIFY(selectionPopover->isVisible());

        auto *noteBtn = window.findChild<QToolButton *>("selectionNoteButton");
        QVERIFY(noteBtn);
        noteBtn->click();
        QCOMPARE(backend.highlights().size(), 1);
        QVERIFY(window.notePopupOpen());

        auto *noteField = window.findChild<QPlainTextEdit *>("noteField");
        QVERIFY(noteField);
        noteField->setPlainText("Iconic opening line");
        auto *blueSwatch = window.findChild<QToolButton *>("editSwatch_blue");
        QVERIFY(blueSwatch);
        blueSwatch->click();
        auto *saveBtn = window.findChild<QPushButton *>("saveNoteButton");
        QVERIFY(saveBtn);
        saveBtn->click();
        QVERIFY(!window.notePopupOpen());

        const QVariantMap savedHl = backend.highlightByCfi("omaread:hl:0:0:15");
        QCOMPARE(savedHl.value("color").toString(), QString("blue"));
        QCOMPARE(savedHl.value("note").toString(), QString("Iconic opening line"));

        backend.addHighlight("omaread:hl:0:20:38", "The sea was calm.",
                             "green", "Weather motif", "The Carpet-Bag", 0.30);
        auto *hlSearch = window.findChild<QLineEdit *>("highlightSearchField");
        auto *hlList = window.findChild<QWidget *>("highlightList");
        QVERIFY(hlSearch);
        QVERIFY(hlList);
        QCOMPARE(hlList->property("count").toInt(), 2);
        hlSearch->setText("iconic opening");
        QCOMPARE(hlList->property("count").toInt(), 1);
        hlSearch->setText("carpet-bag");
        QCOMPARE(hlList->property("count").toInt(), 1);
        hlSearch->setText("nonexistent");
        QCOMPARE(hlList->property("count").toInt(), 0);
        hlSearch->setText("");
        QCOMPARE(hlList->property("count").toInt(), 2);
        backend.removeHighlight("omaread:hl:0:20:38");

        backend.onHighlightActivated("omaread:hl:0:0:15", 220, 260, 140, 22);
        QVERIFY(window.notePopupOpen());
        auto *deleteBtn = window.findChild<QToolButton *>("deleteHighlightButton");
        QVERIFY(deleteBtn);
        deleteBtn->click();
        QVERIFY(!window.notePopupOpen());
        QCOMPARE(backend.highlights().size(), 0);

        window.triggerKeySequence("?");
        QVERIFY(window.helpOpen());
        auto *helpOverlay = window.findChild<QWidget *>("help");
        QVERIFY(helpOverlay);
        QCOMPARE(helpOverlay->size(), window.centralWidget()->size());
        window.triggerKeySequence("Escape");
        QVERIFY(!window.helpOpen());
        QVERIFY(backend.hasBook());

        QCoreApplication::removeTranslator(&translator);
    }
};

QTEST_MAIN(OmareadTests)
#include "omaread_tests.moc"
