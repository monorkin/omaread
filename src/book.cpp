#include "book.h"

#include <QCollator>
#include <QCryptographicHash>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>
#include <QStringConverter>
#include <QUrl>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <pugixml.hpp>
#include <zip.h>

namespace {

QString cleanPath(const QString &raw) {
    QString p = raw;
    p.replace('\\', '/');
    while (p.startsWith('/'))
        p.remove(0, 1);
    QStringList parts = p.split('/', Qt::SkipEmptyParts);
    QStringList out;
    for (const QString &part : parts) {
        if (part == ".")
            continue;
        if (part == "..") {
            if (!out.isEmpty())
                out.removeLast();
        } else {
            out.append(part);
        }
    }
    return out.join('/');
}

QString decodeHrefPath(const QString &raw) {
    QString path = raw.section('#', 0, 0).section('?', 0, 0);
    return QUrl::fromPercentEncoding(path.toUtf8());
}

QString localTagName(const char *raw) {
    if (!raw)
        return {};
    QString s = QString::fromUtf8(raw);
    const qsizetype colon = s.lastIndexOf(':');
    return colon >= 0 ? s.mid(colon + 1).toLower() : s.toLower();
}

QString attrValueByLocalName(const pugi::xml_node &node, const QString &localName) {
    for (const pugi::xml_attribute &attr : node.attributes()) {
        if (localTagName(attr.name()) == localName)
            return QString::fromUtf8(attr.value());
    }
    return {};
}

bool isImageExtension(const QString &name) {
    const QString lower = name.toLower();
    return lower.endsWith(".jpg") || lower.endsWith(".jpeg") || lower.endsWith(".png")
        || lower.endsWith(".webp") || lower.endsWith(".gif") || lower.endsWith(".bmp")
        || lower.endsWith(".svg");
}

QString mimeFromFilename(const QString &name) {
    const QString lower = name.toLower();
    if (lower.endsWith(".jpg") || lower.endsWith(".jpeg"))
        return QStringLiteral("image/jpeg");
    if (lower.endsWith(".png"))
        return QStringLiteral("image/png");
    if (lower.endsWith(".webp"))
        return QStringLiteral("image/webp");
    if (lower.endsWith(".gif"))
        return QStringLiteral("image/gif");
    if (lower.endsWith(".svg"))
        return QStringLiteral("image/svg+xml");
    if (lower.endsWith(".bmp"))
        return QStringLiteral("image/bmp");
    return QStringLiteral("application/octet-stream");
}

QString mimeFromBytes(const QByteArray &data) {
    if (data.size() >= 3 && static_cast<unsigned char>(data[0]) == 0xFF
        && static_cast<unsigned char>(data[1]) == 0xD8 && static_cast<unsigned char>(data[2]) == 0xFF)
        return QStringLiteral("image/jpeg");
    if (data.size() >= 8 && data.startsWith("\x89PNG\r\n\x1a\n"))
        return QStringLiteral("image/png");
    if (data.size() >= 4 && data.startsWith("GIF8"))
        return QStringLiteral("image/gif");
    if (data.size() >= 12 && data.startsWith("RIFF") && data.mid(8, 4) == "WEBP")
        return QStringLiteral("image/webp");
    const QByteArray head = data.left(256).trimmed();
    if (head.contains("<svg"))
        return QStringLiteral("image/svg+xml");
    return QStringLiteral("application/octet-stream");
}

QString htmlEscape(const QString &text) {
    QString out;
    out.reserve(text.size() + 16);
    for (const QChar c : text) {
        if (c == '&') out += QStringLiteral("&amp;");
        else if (c == '<') out += QStringLiteral("&lt;");
        else if (c == '>') out += QStringLiteral("&gt;");
        else if (c == '"') out += QStringLiteral("&quot;");
        else out += c;
    }
    return out;
}

QString decodeHtmlEntities(const QString &text) {
    if (!text.contains('&'))
        return text;
    QString out = text;
    out.replace(QStringLiteral("&nbsp;"), QStringLiteral(" "));
    out.replace(QStringLiteral("&amp;"), QStringLiteral("&"));
    out.replace(QStringLiteral("&lt;"), QStringLiteral("<"));
    out.replace(QStringLiteral("&gt;"), QStringLiteral(">"));
    out.replace(QStringLiteral("&quot;"), QStringLiteral("\""));
    out.replace(QStringLiteral("&apos;"), QStringLiteral("'"));
    out.replace(QStringLiteral("&#39;"), QStringLiteral("'"));
    out.replace(QStringLiteral("&mdash;"), QStringLiteral("—"));
    out.replace(QStringLiteral("&ndash;"), QStringLiteral("–"));
    out.replace(QStringLiteral("&hellip;"), QStringLiteral("…"));
    out.replace(QStringLiteral("&lsquo;"), QStringLiteral("‘"));
    out.replace(QStringLiteral("&rsquo;"), QStringLiteral("’"));
    out.replace(QStringLiteral("&ldquo;"), QStringLiteral("“"));
    out.replace(QStringLiteral("&rdquo;"), QStringLiteral("”"));
    static const QRegularExpression numericEntity(QStringLiteral("&#(x?[0-9a-fA-F]+);"));
    QString resolved;
    qsizetype last = 0;
    for (auto it = numericEntity.globalMatch(out); it.hasNext();) {
        const auto m = it.next();
        resolved += out.mid(last, m.capturedStart() - last);
        const QString code = m.captured(1);
        bool ok = false;
        const uint cp = code.startsWith('x', Qt::CaseInsensitive)
            ? code.mid(1).toUInt(&ok, 16)
            : code.toUInt(&ok, 10);
        if (ok && cp > 0 && cp <= 0x10FFFF)
            resolved += QString::fromUcs4(reinterpret_cast<const char32_t *>(&cp), 1);
        else
            resolved += m.captured(0);
        last = m.capturedEnd();
    }
    if (last > 0) {
        resolved += out.mid(last);
        return resolved;
    }
    return out;
}

QString extractFirstImageFromXhtml(const QByteArray &xhtml, const QString &baseDir) {
    pugi::xml_document doc;
    if (!doc.load_buffer(xhtml.constData(), xhtml.size()))
        return {};
    QVector<pugi::xml_node> stack;
    stack.append(doc.document_element());
    while (!stack.isEmpty()) {
        pugi::xml_node cur = stack.takeLast();
        const QString tag = localTagName(cur.name());
        if (tag == "img") {
            const QString src = attrValueByLocalName(cur, QStringLiteral("src"));
            if (!src.isEmpty())
                return Book::resolveRelativePath(baseDir, src);
        } else if (tag == "image") {
            const QString href = attrValueByLocalName(cur, QStringLiteral("href"));
            if (!href.isEmpty())
                return Book::resolveRelativePath(baseDir, href);
        }
        QVector<pugi::xml_node> children;
        for (pugi::xml_node ch = cur.first_child(); ch; ch = ch.next_sibling())
            children.append(ch);
        for (int i = children.size() - 1; i >= 0; --i)
            stack.append(children[i]);
    }
    return {};
}

QString collectNodeText(const pugi::xml_node &node) {
    QString out;
    for (pugi::xml_node ch = node.first_child(); ch; ch = ch.next_sibling()) {
        if (ch.type() == pugi::node_pcdata || ch.type() == pugi::node_cdata)
            out += QString::fromUtf8(ch.value());
        else if (ch.type() == pugi::node_element)
            out += collectNodeText(ch);
    }
    return out.simplified();
}

void collectNavTocList(const pugi::xml_node &listNode, const QString &navBaseDir, int depth,
                       QVector<TocEntry> &out) {
    for (pugi::xml_node li = listNode.first_child(); li; li = li.next_sibling()) {
        if (localTagName(li.name()) != "li")
            continue;
        QString label;
        QString href;
        for (pugi::xml_node ch = li.first_child(); ch; ch = ch.next_sibling()) {
            const QString tag = localTagName(ch.name());
            if (tag == "a" || tag == "span") {
                if (label.isEmpty())
                    label = collectNodeText(ch);
                if (href.isEmpty() && tag == "a") {
                    const QString rawHref = QString::fromUtf8(ch.attribute("href").value());
                    if (!rawHref.isEmpty()) {
                        const QString frag = rawHref.contains('#') ? rawHref.section('#', 1) : QString();
                        const QString resolved = Book::resolveRelativePath(navBaseDir, rawHref.section('#', 0, 0));
                        href = frag.isEmpty() ? resolved : (resolved + "#" + frag);
                    }
                }
            }
        }
        if (!label.isEmpty())
            out.append({label, href, depth});
        for (pugi::xml_node ch = li.first_child(); ch; ch = ch.next_sibling()) {
            const QString tag = localTagName(ch.name());
            if (tag == "ol" || tag == "ul")
                collectNavTocList(ch, navBaseDir, depth + 1, out);
        }
    }
}

void collectNcxNavPoints(const pugi::xml_node &parent, const QString &ncxBaseDir, int depth,
                         QVector<TocEntry> &out) {
    for (pugi::xml_node np = parent.first_child(); np; np = np.next_sibling()) {
        if (localTagName(np.name()) != "navpoint")
            continue;
        QString label;
        QString href;
        for (pugi::xml_node ch = np.first_child(); ch; ch = ch.next_sibling()) {
            const QString tag = localTagName(ch.name());
            if (tag == "navlabel") {
                for (pugi::xml_node t = ch.first_child(); t; t = t.next_sibling()) {
                    if (localTagName(t.name()) == "text") {
                        label = collectNodeText(t);
                        break;
                    }
                }
            } else if (tag == "content") {
                const QString rawSrc = QString::fromUtf8(ch.attribute("src").value());
                if (!rawSrc.isEmpty()) {
                    const QString frag = rawSrc.contains('#') ? rawSrc.section('#', 1) : QString();
                    const QString resolved = Book::resolveRelativePath(ncxBaseDir, rawSrc.section('#', 0, 0));
                    href = frag.isEmpty() ? resolved : (resolved + "#" + frag);
                }
            }
        }
        if (!label.isEmpty())
            out.append({label, href, depth});
        collectNcxNavPoints(np, ncxBaseDir, depth + 1, out);
    }
}

void convertFb2NodeToHtml(const pugi::xml_node &node, QString &out, bool inTitle = false) {
    if (node.type() == pugi::node_pcdata || node.type() == pugi::node_cdata) {
        out += htmlEscape(QString::fromUtf8(node.value()));
        return;
    }
    if (node.type() != pugi::node_element)
        return;

    const QString tag = localTagName(node.name());
    const QString id = QString::fromUtf8(node.attribute("id").value());
    const QString idAttr = id.isEmpty() ? QString() : QStringLiteral(" id=\"%1\"").arg(htmlEscape(id));

    if (tag == "title") {
        out += QStringLiteral("<div class=\"fb2-title\"%1>").arg(idAttr);
        for (pugi::xml_node ch = node.first_child(); ch; ch = ch.next_sibling())
            convertFb2NodeToHtml(ch, out, true);
        out += QStringLiteral("</div>");
    } else if (tag == "p") {
        const QString htag = inTitle ? QStringLiteral("h2") : QStringLiteral("p");
        out += QStringLiteral("<%1%2>").arg(htag, idAttr);
        for (pugi::xml_node ch = node.first_child(); ch; ch = ch.next_sibling())
            convertFb2NodeToHtml(ch, out, inTitle);
        out += QStringLiteral("</%1>").arg(htag);
    } else if (tag == "subtitle") {
        out += QStringLiteral("<h3%1>").arg(idAttr);
        for (pugi::xml_node ch = node.first_child(); ch; ch = ch.next_sibling())
            convertFb2NodeToHtml(ch, out, false);
        out += QStringLiteral("</h3>");
    } else if (tag == "empty-line") {
        out += QStringLiteral("<div style=\"height: 1em;\"></div>");
    } else if (tag == "emphasis") {
        out += QStringLiteral("<em>");
        for (pugi::xml_node ch = node.first_child(); ch; ch = ch.next_sibling())
            convertFb2NodeToHtml(ch, out, inTitle);
        out += QStringLiteral("</em>");
    } else if (tag == "strong") {
        out += QStringLiteral("<strong>");
        for (pugi::xml_node ch = node.first_child(); ch; ch = ch.next_sibling())
            convertFb2NodeToHtml(ch, out, inTitle);
        out += QStringLiteral("</strong>");
    } else if (tag == "strikethrough") {
        out += QStringLiteral("<s>");
        for (pugi::xml_node ch = node.first_child(); ch; ch = ch.next_sibling())
            convertFb2NodeToHtml(ch, out, inTitle);
        out += QStringLiteral("</s>");
    } else if (tag == "sup" || tag == "sub" || tag == "code") {
        out += QStringLiteral("<%1>").arg(tag);
        for (pugi::xml_node ch = node.first_child(); ch; ch = ch.next_sibling())
            convertFb2NodeToHtml(ch, out, inTitle);
        out += QStringLiteral("</%1>").arg(tag);
    } else if (tag == "epigraph" || tag == "cite" || tag == "poem") {
        out += QStringLiteral("<blockquote%1>").arg(idAttr);
        for (pugi::xml_node ch = node.first_child(); ch; ch = ch.next_sibling())
            convertFb2NodeToHtml(ch, out, false);
        out += QStringLiteral("</blockquote>");
    } else if (tag == "stanza") {
        out += QStringLiteral("<div style=\"margin: 0.7em 0;\">");
        for (pugi::xml_node ch = node.first_child(); ch; ch = ch.next_sibling())
            convertFb2NodeToHtml(ch, out, false);
        out += QStringLiteral("</div>");
    } else if (tag == "v") {
        out += QStringLiteral("<div>");
        for (pugi::xml_node ch = node.first_child(); ch; ch = ch.next_sibling())
            convertFb2NodeToHtml(ch, out, false);
        out += QStringLiteral("</div>");
    } else if (tag == "text-author") {
        out += QStringLiteral("<p style=\"text-align: right; font-style: italic;\">");
        for (pugi::xml_node ch = node.first_child(); ch; ch = ch.next_sibling())
            convertFb2NodeToHtml(ch, out, false);
        out += QStringLiteral("</p>");
    } else if (tag == "image") {
        QString href = attrValueByLocalName(node, QStringLiteral("href"));
        if (href.startsWith('#'))
            href.remove(0, 1);
        if (!href.isEmpty())
            out += QStringLiteral("<div style=\"text-align: center; margin: 0.8em 0;\"><img src=\"fb2-bin:%1\"/></div>")
                       .arg(htmlEscape(href));
    } else if (tag == "a") {
        const QString href = attrValueByLocalName(node, QStringLiteral("href"));
        const QString type = QString::fromUtf8(node.attribute("type").value());
        const QString roleAttr = type == "note" ? QStringLiteral(" epub:type=\"noteref\"") : QString();
        out += QStringLiteral("<a href=\"%1\"%2>").arg(htmlEscape(href), roleAttr);
        for (pugi::xml_node ch = node.first_child(); ch; ch = ch.next_sibling())
            convertFb2NodeToHtml(ch, out, inTitle);
        out += QStringLiteral("</a>");
    } else if (tag == "table" || tag == "tr" || tag == "td" || tag == "th") {
        QString extra;
        if (tag == "td" || tag == "th") {
            const QString cs = QString::fromUtf8(node.attribute("colspan").value()).trimmed();
            const QString rs = QString::fromUtf8(node.attribute("rowspan").value()).trimmed();
            const QString al = QString::fromUtf8(node.attribute("align").value()).trimmed();
            if (!cs.isEmpty())
                extra += QStringLiteral(" colspan=\"%1\"").arg(htmlEscape(cs));
            if (!rs.isEmpty())
                extra += QStringLiteral(" rowspan=\"%1\"").arg(htmlEscape(rs));
            if (!al.isEmpty())
                extra += QStringLiteral(" style=\"text-align:%1;\"").arg(htmlEscape(al));
        }
        out += QStringLiteral("<%1%2>").arg(tag, extra);
        for (pugi::xml_node ch = node.first_child(); ch; ch = ch.next_sibling())
            convertFb2NodeToHtml(ch, out, false);
        out += QStringLiteral("</%1>").arg(tag);
    } else {
        if (!idAttr.isEmpty())
            out += QStringLiteral("<div%1>").arg(idAttr);
        for (pugi::xml_node ch = node.first_child(); ch; ch = ch.next_sibling())
            convertFb2NodeToHtml(ch, out, inTitle);
        if (!idAttr.isEmpty())
            out += QStringLiteral("</div>");
    }
}

quint16 readBE16(const QByteArray &b, int off) {
    if (off < 0 || off + 2 > b.size())
        return 0;
    const auto *p = reinterpret_cast<const unsigned char *>(b.constData() + off);
    return static_cast<quint16>((p[0] << 8) | p[1]);
}

quint32 readBE32(const QByteArray &b, int off) {
    if (off < 0 || off + 4 > b.size())
        return 0;
    const auto *p = reinterpret_cast<const unsigned char *>(b.constData() + off);
    return (static_cast<quint32>(p[0]) << 24) | (static_cast<quint32>(p[1]) << 16)
         | (static_cast<quint32>(p[2]) << 8) | static_cast<quint32>(p[3]);
}

quint32 readVarLen(const QByteArray &b, int pos, int *consumed) {
    quint32 value = 0;
    int len = 0;
    for (int i = 0; i < 4 && pos + i < b.size(); ++i) {
        const unsigned char byte = static_cast<unsigned char>(b[pos + i]);
        value = (value << 7) | (byte & 0x7Fu);
        ++len;
        if (byte & 0x80u)
            break;
    }
    if (consumed)
        *consumed = len;
    return value;
}

int readVarLenFromEnd(const QByteArray &b) {
    quint32 value = 0;
    const int start = std::max(0, static_cast<int>(b.size()) - 4);
    for (int i = start; i < b.size(); ++i) {
        const unsigned char byte = static_cast<unsigned char>(b[i]);
        if (byte & 0x80u)
            value = 0;
        value = (value << 7) | (byte & 0x7Fu);
    }
    return static_cast<int>(value);
}

int popcount32(quint32 x) {
    int count = 0;
    while (x) {
        count += static_cast<int>(x & 1u);
        x >>= 1;
    }
    return count;
}

QByteArray decompressPalmDoc(const QByteArray &in) {
    QByteArray out;
    out.reserve(in.size() * 2);
    const auto *data = reinterpret_cast<const unsigned char *>(in.constData());
    const int n = in.size();
    for (int i = 0; i < n; ++i) {
        const unsigned char byte = data[i];
        if (byte == 0) {
            out.append('\0');
        } else if (byte <= 8) {
            for (int k = 0; k < byte && i + 1 < n; ++k)
                out.append(static_cast<char>(data[++i]));
        } else if (byte <= 0x7F) {
            out.append(static_cast<char>(byte));
        } else if (byte <= 0xBF) {
            if (i + 1 >= n)
                break;
            const quint16 pair = static_cast<quint16>((byte << 8) | data[++i]);
            const int distance = (pair & 0x3FFFu) >> 3;
            const int length = (pair & 0x7u) + 3;
            if (distance > 0 && distance <= out.size()) {
                for (int j = 0; j < length; ++j)
                    out.append(out[out.size() - distance]);
            }
        } else {
            out.append(' ');
            out.append(static_cast<char>(byte ^ 0x80u));
        }
    }
    return out;
}

struct HuffDict {
    struct T1 {
        bool found = false;
        int codeLen = 0;
        quint32 value = 0;
    };
    struct T2 {
        quint32 minCode = 0;
        quint32 maxCode = 0;
    };
    struct Entry {
        QByteArray data;
        bool decompressed = false;
    };

    T1 table1[256];
    T2 table2[33];
    QVector<Entry> dict;
    bool valid = false;

    static quint32 read32Bits(const unsigned char *data, int byteLen, int bitPos) {
        const int startByte = bitPos >> 3;
        const int endBit = bitPos + 32;
        const int endByte = endBit >> 3;
        quint64 bits = 0;
        for (int i = startByte; i <= endByte; ++i) {
            const unsigned char v = (i >= 0 && i < byteLen) ? data[i] : 0;
            bits = (bits << 8) | v;
        }
        return static_cast<quint32>((bits >> (8 - (endBit & 7))) & 0xFFFFFFFFULL);
    }

    QByteArray decompress(const QByteArray &in, int depth = 0) {
        if (!valid || depth > 32)
            return {};
        QByteArray out;
        out.reserve(in.size() * 2);
        const auto *data = reinterpret_cast<const unsigned char *>(in.constData());
        const int byteLen = in.size();
        const int bitLen = byteLen * 8;
        for (int i = 0; i < bitLen;) {
            const quint32 bits = read32Bits(data, byteLen, i);
            const T1 &t1 = table1[bits >> 24];
            int codeLen = t1.codeLen;
            quint32 value = t1.value;
            if (!t1.found) {
                while (codeLen > 0 && codeLen < 32 && (bits >> (32 - codeLen)) < table2[codeLen].minCode)
                    ++codeLen;
                if (codeLen <= 0 || codeLen > 32)
                    break;
                value = table2[codeLen].maxCode;
            }
            if (codeLen <= 0)
                break;
            i += codeLen;
            if (i > bitLen)
                break;
            const quint32 shifted = (codeLen == 32) ? bits : (bits >> (32 - codeLen));
            const quint32 code = value - shifted;
            if (code >= static_cast<quint32>(dict.size()))
                break;
            Entry &entry = dict[static_cast<int>(code)];
            if (!entry.decompressed) {
                entry.data = decompress(entry.data, depth + 1);
                entry.decompressed = true;
            }
            out.append(entry.data);
        }
        return out;
    }
};

struct IndxEntry {
    QString name;
    QHash<int, QVector<quint32>> tags;
};

struct IndxTable {
    QVector<IndxEntry> entries;
    QHash<quint32, QString> cncx;
};

QString decodeMobiBytes(const QByteArray &bytes, quint32 encoding) {
    if (encoding == 65001)
        return QString::fromUtf8(bytes);
    auto toUtf16 = QStringDecoder(QStringConverter::Latin1);
    return toUtf16.decode(bytes);
}

int countUnsetEnd(quint8 mask) {
    int c = 0;
    while (mask && (mask & 1u) == 0) {
        mask >>= 1;
        ++c;
    }
    return c;
}

template <typename Loader>
IndxTable parseIndx(quint32 indxIndex, Loader &&loadRecord) {
    IndxTable result;
    const QByteArray headerRec = loadRecord(indxIndex);
    if (headerRec.size() < 56 || headerRec.left(4) != "INDX")
        return result;
    const quint32 hdrLen = readBE32(headerRec, 4);
    const quint32 numRecords = readBE32(headerRec, 24);
    const quint32 encoding = readBE32(headerRec, 28);
    const quint32 numCncx = readBE32(headerRec, 52);

    if (static_cast<int>(hdrLen) + 12 > headerRec.size())
        return result;
    const QByteArray tagxBuf = headerRec.mid(static_cast<int>(hdrLen));
    if (tagxBuf.left(4) != "TAGX")
        return result;
    const quint32 tagxLen = readBE32(tagxBuf, 4);
    const quint32 numControlBytes = readBE32(tagxBuf, 8);
    const int numTags = static_cast<int>(tagxLen > 12 ? (tagxLen - 12) / 4 : 0);

    struct TagSpec {
        quint8 id;
        quint8 numValues;
        quint8 bitmask;
        quint8 eof;
    };
    QVector<TagSpec> tagSpecs;
    for (int i = 0; i < numTags; ++i) {
        const int off = 12 + i * 4;
        if (off + 4 > tagxBuf.size())
            break;
        tagSpecs.append({
            static_cast<quint8>(tagxBuf[off]),
            static_cast<quint8>(tagxBuf[off + 1]),
            static_cast<quint8>(tagxBuf[off + 2]),
            static_cast<quint8>(tagxBuf[off + 3]),
        });
    }

    quint32 cncxOffset = 0;
    for (quint32 i = 0; i < numCncx; ++i) {
        const QByteArray rec = loadRecord(indxIndex + numRecords + i + 1);
        int pos = 0;
        while (pos < rec.size()) {
            const quint32 key = cncxOffset + static_cast<quint32>(pos);
            int consumed = 0;
            const quint32 len = readVarLen(rec, pos, &consumed);
            pos += consumed;
            if (pos + static_cast<int>(len) > rec.size())
                break;
            result.cncx.insert(key, decodeMobiBytes(rec.mid(pos, static_cast<int>(len)), encoding));
            pos += static_cast<int>(len);
        }
        cncxOffset += 0x10000u;
    }

    for (quint32 r = 0; r < numRecords; ++r) {
        const QByteArray rec = loadRecord(indxIndex + r + 1);
        if (rec.size() < 28 || rec.left(4) != "INDX")
            continue;
        const quint32 idxtPos = readBE32(rec, 20);
        const quint32 count = readBE32(rec, 24);
        if (static_cast<int>(idxtPos) + 4 + static_cast<int>(count) * 2 > rec.size())
            continue;

        for (quint32 e = 0; e < count; ++e) {
            const int entryStart = readBE16(rec, static_cast<int>(idxtPos) + 4 + static_cast<int>(e) * 2);
            if (entryStart >= rec.size())
                continue;
            const int nameLen = static_cast<unsigned char>(rec[entryStart]);
            const int nameStart = entryStart + 1;
            if (nameStart + nameLen > rec.size())
                continue;
            IndxEntry entry;
            entry.name = QString::fromLatin1(rec.mid(nameStart, nameLen));

            int pos = nameStart + nameLen;
            if (pos + static_cast<int>(numControlBytes) > rec.size())
                continue;
            QVector<quint8> controlBytes;
            for (quint32 c = 0; c < numControlBytes; ++c)
                controlBytes.append(static_cast<quint8>(rec[pos++]));

            int ctrlIdx = 0;
            struct PendingTag {
                quint8 id;
                quint8 numValues;
                quint32 valueCount;
                quint32 valueBytes;
            };
            QVector<PendingTag> pending;
            for (const TagSpec &spec : tagSpecs) {
                if (spec.eof == 1) {
                    ++ctrlIdx;
                    continue;
                }
                if (ctrlIdx >= controlBytes.size())
                    break;
                const quint8 raw = controlBytes[ctrlIdx] & spec.bitmask;
                if (raw == 0)
                    continue;
                quint32 valueCount = 0;
                quint32 valueBytes = 0;
                if (raw == spec.bitmask) {
                    if (popcount32(spec.bitmask) > 1) {
                        int consumed = 0;
                        valueBytes = readVarLen(rec, pos, &consumed);
                        pos += consumed;
                    } else {
                        valueCount = 1;
                    }
                } else {
                    valueCount = raw >> countUnsetEnd(spec.bitmask);
                }
                pending.append({spec.id, spec.numValues, valueCount, valueBytes});
            }

            for (const PendingTag &pt : pending) {
                QVector<quint32> vals;
                if (pt.valueCount > 0) {
                    const quint32 total = pt.valueCount * pt.numValues;
                    for (quint32 k = 0; k < total && pos < rec.size(); ++k) {
                        int consumed = 0;
                        vals.append(readVarLen(rec, pos, &consumed));
                        pos += consumed;
                    }
                } else if (pt.valueBytes > 0) {
                    const int endPos = std::min(static_cast<int>(rec.size()), pos + static_cast<int>(pt.valueBytes));
                    while (pos < endPos) {
                        int consumed = 0;
                        vals.append(readVarLen(rec, pos, &consumed));
                        if (consumed == 0)
                            break;
                        pos += consumed;
                    }
                }
                entry.tags.insert(pt.id, vals);
            }
            result.entries.append(entry);
        }
    }
    return result;
}

}

struct Book::MobiStore {
    QFile file;
    QVector<QPair<qint64, qint64>> recordRanges;
    quint32 resourceStart = 0;
    QHash<int, QByteArray> flows;

    QByteArray readRawRecord(quint32 index) {
        if (index >= static_cast<quint32>(recordRanges.size()))
            return {};
        const auto [start, end] = recordRanges[static_cast<int>(index)];
        if (start < 0 || end <= start)
            return {};
        if (!file.seek(start))
            return {};
        return file.read(end - start);
    }

    QByteArray readResourceRecord(quint32 offset) {
        const QByteArray buf = readRawRecord(resourceStart + offset);
        if (buf.size() >= 12 && (buf.left(4) == "VIDE" || buf.left(4) == "AUDI"))
            return buf.mid(12);
        return buf;
    }
};

Book::Book() = default;

Book::~Book() {
    if (m_zip) {
        zip_close(m_zip);
        m_zip = nullptr;
    }
}

QString Book::dirOfPath(const QString &path) {
    const qsizetype slash = path.lastIndexOf('/');
    return slash >= 0 ? path.left(slash) : QString();
}

QString Book::resolveRelativePath(const QString &baseDir, const QString &href) {
    const QString decoded = decodeHrefPath(href);
    if (decoded.isEmpty())
        return {};
    if (decoded.startsWith("fb2-bin:") || decoded.startsWith("mobi-res:")
        || decoded.startsWith("mobi-flow:") || decoded.startsWith("data:"))
        return decoded;
    if (baseDir.isEmpty())
        return cleanPath(decoded);
    return cleanPath(baseDir + "/" + decoded);
}

QString Book::stripHtmlToPlainText(const QString &html) {
    QString text;
    text.reserve(html.size() / 2);
    bool inTag = false;
    bool inSkip = false;
    QString tagBuf;
    for (qsizetype i = 0; i < html.size(); ++i) {
        const QChar c = html[i];
        if (!inTag) {
            if (c == '<') {
                if (i + 3 < html.size() && html[i + 1] == '!' && html[i + 2] == '-' && html[i + 3] == '-') {
                    const qsizetype endComment = html.indexOf(QStringLiteral("-->"), i + 4);
                    if (endComment >= 0) {
                        i = endComment + 2;
                        continue;
                    }
                    break;
                }
                inTag = true;
                tagBuf.clear();
            } else if (!inSkip) {
                text.append(c);
            }
        } else {
            if (c == '>') {
                inTag = false;
                const QString lower = tagBuf.trimmed().toLower();
                if (lower.startsWith("style") || lower.startsWith("script") || lower.startsWith("title")) {
                    if (!lower.endsWith('/'))
                        inSkip = true;
                } else if (lower.startsWith("/style") || lower.startsWith("/script") || lower.startsWith("/title")) {
                    inSkip = false;
                } else if (lower.startsWith("p") || lower.startsWith("/p")
                           || lower.startsWith("div") || lower.startsWith("/div")
                           || lower.startsWith("br") || lower.startsWith("h1")
                           || lower.startsWith("h2") || lower.startsWith("h3")
                           || lower.startsWith("li") || lower.startsWith("tr")) {
                    text.append(' ');
                }
            } else if (tagBuf.size() < 24) {
                tagBuf.append(c);
            }
        }
    }
    return decodeHtmlEntities(text).simplified();
}

bool Book::load(const QString &path, QString *errorOut) {
    m_path = path;
    m_title = QFileInfo(path).completeBaseName();
    m_author.clear();
    m_language.clear();
    m_uniqueIdentifier.clear();
    m_rtl = false;
    m_fixedLayout = false;
    m_coverData.clear();
    m_coverMime.clear();
    m_toc.clear();
    m_sections.clear();
    m_sectionStarts.clear();
    m_sectionWeights.clear();
    m_memoryResources.clear();
    m_footnotes.clear();
    m_hrefToSection.clear();
    m_zipIndexByName.clear();
    m_zipIndexByLower.clear();
    m_obfuscatedFonts.clear();
    m_mobi.reset();
    if (m_zip) {
        zip_close(m_zip);
        m_zip = nullptr;
    }

    const QString lower = path.toLower();
    bool ok = false;
    if (lower.endsWith(".epub"))
        ok = loadEpub(path, errorOut);
    else if (lower.endsWith(".cbz"))
        ok = loadCbz(path, errorOut);
    else if (lower.endsWith(".fb2") || lower.endsWith(".fb2.zip") || lower.endsWith(".fbz"))
        ok = loadFb2(path, errorOut);
    else if (lower.endsWith(".mobi") || lower.endsWith(".azw") || lower.endsWith(".azw3") || lower.endsWith(".kf8"))
        ok = loadMobi(path, errorOut);
    else if (errorOut)
        *errorOut = QStringLiteral("Unsupported book format.");

    if (ok)
        finalizeWeights();
    return ok;
}

QByteArray Book::readZipEntry(const QString &entryName) const {
    if (!m_zip || entryName.isEmpty())
        return {};
    const QString cleaned = cleanPath(entryName);
    qint64 idx = m_zipIndexByName.value(cleaned, -1);
    if (idx < 0)
        idx = m_zipIndexByLower.value(cleaned.toLower(), -1);
    if (idx < 0) {
        const QString decoded = cleanPath(QUrl::fromPercentEncoding(cleaned.toUtf8()));
        idx = m_zipIndexByName.value(decoded, -1);
        if (idx < 0)
            idx = m_zipIndexByLower.value(decoded.toLower(), -1);
    }
    if (idx < 0)
        return {};
    zip_stat_t st;
    zip_stat_init(&st);
    if (zip_stat_index(m_zip, static_cast<zip_uint64_t>(idx), 0, &st) != 0)
        return {};
    zip_file_t *zf = zip_fopen_index(m_zip, static_cast<zip_uint64_t>(idx), 0);
    if (!zf)
        return {};
    QByteArray out;
    if (st.valid & ZIP_STAT_SIZE)
        out.reserve(static_cast<int>(st.size));
    char buf[16384];
    for (;;) {
        const zip_int64_t n = zip_fread(zf, buf, sizeof(buf));
        if (n <= 0)
            break;
        out.append(buf, static_cast<int>(n));
    }
    zip_fclose(zf);
    return out;
}

bool Book::loadEpub(const QString &path, QString *errorOut) {
    int err = 0;
    m_zip = zip_open(path.toUtf8().constData(), ZIP_RDONLY, &err);
    if (!m_zip) {
        if (errorOut)
            *errorOut = QStringLiteral("Could not open EPUB archive.");
        return false;
    }
    m_format = Format::Epub;

    const zip_int64_t numEntries = zip_get_num_entries(m_zip, 0);
    for (zip_int64_t i = 0; i < numEntries; ++i) {
        const char *rawName = zip_get_name(m_zip, static_cast<zip_uint64_t>(i), 0);
        if (!rawName)
            continue;
        const QString name = cleanPath(QString::fromUtf8(rawName));
        m_zipIndexByName.insert(name, i);
        m_zipIndexByLower.insert(name.toLower(), i);
    }

    QString opfPath;
    const QByteArray containerData = readZipEntry(QStringLiteral("META-INF/container.xml"));
    if (!containerData.isEmpty()) {
        pugi::xml_document cdoc;
        if (cdoc.load_buffer(containerData.constData(), containerData.size())) {
            for (const pugi::xpath_node &xn : cdoc.select_nodes("//*[local-name()='rootfile']")) {
                const pugi::xml_node n = xn.node();
                const QString fp = QString::fromUtf8(n.attribute("full-path").value());
                if (!fp.isEmpty()) {
                    opfPath = cleanPath(fp);
                    break;
                }
            }
        }
    }
    if (opfPath.isEmpty()) {
        for (auto it = m_zipIndexByName.begin(); it != m_zipIndexByName.end(); ++it) {
            if (it.key().endsWith(".opf", Qt::CaseInsensitive)) {
                opfPath = it.key();
                break;
            }
        }
    }
    if (opfPath.isEmpty()) {
        if (errorOut)
            *errorOut = QStringLiteral("EPUB package file not found.");
        return false;
    }

    const QByteArray opfData = readZipEntry(opfPath);
    pugi::xml_document opfDoc;
    if (!opfDoc.load_buffer(opfData.constData(), opfData.size())) {
        if (errorOut)
            *errorOut = QStringLiteral("Could not parse EPUB OPF metadata.");
        return false;
    }

    const QByteArray encData = readZipEntry(QStringLiteral("META-INF/encryption.xml"));
    if (!encData.isEmpty()) {
        pugi::xml_document edoc;
        if (edoc.load_buffer(encData.constData(), encData.size())) {
            for (const pugi::xpath_node &xn : edoc.select_nodes("//*[local-name()='EncryptedData']")) {
                const pugi::xml_node ed = xn.node();
                QString alg;
                QString uri;
                for (const pugi::xpath_node &mn : ed.select_nodes(".//*[local-name()='EncryptionMethod']")) {
                    alg = QString::fromUtf8(mn.node().attribute("Algorithm").value()).trimmed();
                    break;
                }
                for (const pugi::xpath_node &rn : ed.select_nodes(".//*[local-name()='CipherReference']")) {
                    uri = cleanPath(decodeHrefPath(QString::fromUtf8(rn.node().attribute("URI").value())));
                    break;
                }
                if (alg == QLatin1String("http://www.idpf.org/2008/embedding")) {
                    if (!uri.isEmpty())
                        m_obfuscatedFonts.insert(uri, QStringLiteral("idpf"));
                } else if (alg == QLatin1String("http://ns.adobe.com/pdf/enc#RC")) {
                    if (!uri.isEmpty())
                        m_obfuscatedFonts.insert(uri, QStringLiteral("adobe"));
                } else if (!alg.isEmpty()) {
                    if (errorOut)
                        *errorOut = QStringLiteral("DRM-encrypted EPUB books are not supported.");
                    return false;
                }
            }
        }
    }

    const QString opfDir = dirOfPath(opfPath);
    pugi::xml_node pkg = opfDoc.document_element();
    const QString uniqueIdAttr = QString::fromUtf8(pkg.attribute("unique-identifier").value()).trimmed();

    struct ManifestItem {
        QString id;
        QString href;
        QString mediaType;
        QStringList properties;
    };
    QHash<QString, ManifestItem> manifestById;
    QHash<QString, ManifestItem> manifestByHref;
    QString navHref;
    QString ncxHref;
    QString coverMetaValue;
    QString coverPropertyHref;
    QString guideCoverHref;

    for (pugi::xml_node ch = pkg.first_child(); ch; ch = ch.next_sibling()) {
        const QString sectionTag = localTagName(ch.name());
        if (sectionTag == "metadata") {
            QStringList authors;
            QString firstIdentifier;
            for (pugi::xml_node m = ch.first_child(); m; m = m.next_sibling()) {
                const QString tag = localTagName(m.name());
                if (tag == "title" && m_title == QFileInfo(path).completeBaseName()) {
                    const QString t = collectNodeText(m);
                    if (!t.isEmpty())
                        m_title = t;
                } else if (tag == "creator") {
                    const QString a = collectNodeText(m);
                    if (!a.isEmpty())
                        authors.append(a);
                } else if (tag == "language" && m_language.isEmpty()) {
                    const QString lang = collectNodeText(m);
                    if (!lang.isEmpty())
                        m_language = lang;
                } else if (tag == "identifier") {
                    const QString idVal = collectNodeText(m);
                    const QString idAttr = QString::fromUtf8(m.attribute("id").value()).trimmed();
                    if (firstIdentifier.isEmpty() && !idVal.isEmpty())
                        firstIdentifier = idVal;
                    if (!uniqueIdAttr.isEmpty() && idAttr == uniqueIdAttr && !idVal.isEmpty())
                        m_uniqueIdentifier = idVal;
                } else if (tag == "meta") {
                    const QString name = QString::fromUtf8(m.attribute("name").value()).toLower();
                    const QString prop = QString::fromUtf8(m.attribute("property").value()).toLower();
                    if (name == "cover")
                        coverMetaValue = QString::fromUtf8(m.attribute("content").value()).trimmed();
                    else if (name == "fixed-layout"
                             && QString::fromUtf8(m.attribute("content").value()).trimmed().toLower() == "true")
                        m_fixedLayout = true;
                    else if (prop == "rendition:layout"
                             && collectNodeText(m).toLower() == "pre-paginated")
                        m_fixedLayout = true;
                }
            }
            if (m_uniqueIdentifier.isEmpty())
                m_uniqueIdentifier = firstIdentifier;
            if (!authors.isEmpty())
                m_author = authors.join(QStringLiteral(", "));
        } else if (sectionTag == "manifest") {
            for (pugi::xml_node item = ch.first_child(); item; item = item.next_sibling()) {
                if (localTagName(item.name()) != "item")
                    continue;
                ManifestItem mi;
                mi.id = QString::fromUtf8(item.attribute("id").value());
                mi.href = resolveRelativePath(opfDir, QString::fromUtf8(item.attribute("href").value()));
                mi.mediaType = QString::fromUtf8(item.attribute("media-type").value()).toLower();
                mi.properties = QString::fromUtf8(item.attribute("properties").value())
                                    .split(' ', Qt::SkipEmptyParts);
                manifestById.insert(mi.id, mi);
                manifestByHref.insert(mi.href, mi);
                if (mi.properties.contains(QStringLiteral("nav")))
                    navHref = mi.href;
                if (mi.mediaType == QStringLiteral("application/x-dtbncx+xml") && ncxHref.isEmpty())
                    ncxHref = mi.href;
                if (mi.properties.contains(QStringLiteral("cover-image")) && mi.mediaType.startsWith("image/"))
                    coverPropertyHref = mi.href;
            }
        } else if (sectionTag == "guide") {
            for (pugi::xml_node ref = ch.first_child(); ref; ref = ref.next_sibling()) {
                if (localTagName(ref.name()) != "reference")
                    continue;
                const QString type = QString::fromUtf8(ref.attribute("type").value()).toLower();
                if (type == "cover" || type.split(' ').contains("cover")) {
                    guideCoverHref = resolveRelativePath(opfDir, QString::fromUtf8(ref.attribute("href").value()));
                    break;
                }
            }
        }
    }

    QString spineNcxId;
    for (pugi::xml_node ch = pkg.first_child(); ch; ch = ch.next_sibling()) {
        if (localTagName(ch.name()) != "spine")
            continue;
        const QString dir = QString::fromUtf8(ch.attribute("page-progression-direction").value()).toLower();
        if (dir == "rtl")
            m_rtl = true;
        spineNcxId = QString::fromUtf8(ch.attribute("toc").value());
        for (pugi::xml_node ref = ch.first_child(); ref; ref = ref.next_sibling()) {
            if (localTagName(ref.name()) != "itemref")
                continue;
            const QString idref = QString::fromUtf8(ref.attribute("idref").value());
            if (!manifestById.contains(idref))
                continue;
            const ManifestItem &mi = manifestById[idref];
            BookSection sec;
            sec.id = mi.href;
            sec.href = mi.href;
            sec.baseDir = dirOfPath(mi.href);
            sec.linear = QString::fromUtf8(ref.attribute("linear").value()).toLower() != "no";
            const QStringList refProps = QString::fromUtf8(ref.attribute("properties").value())
                                             .toLower().split(' ', Qt::SkipEmptyParts);
            if (refProps.contains(QStringLiteral("rendition:layout-pre-paginated")))
                sec.fixedLayout = true;
            else if (refProps.contains(QStringLiteral("rendition:layout-reflowable")))
                sec.fixedLayout = false;
            else
                sec.fixedLayout = m_fixedLayout;
            const qint64 zidx = m_zipIndexByName.value(mi.href, -1);
            if (zidx >= 0) {
                zip_stat_t st;
                zip_stat_init(&st);
                if (zip_stat_index(m_zip, static_cast<zip_uint64_t>(zidx), 0, &st) == 0 && (st.valid & ZIP_STAT_SIZE)) {
                    zip_uint64_t est = st.size;
                    if ((st.valid & ZIP_STAT_COMP_SIZE) && st.comp_size > 0)
                        est = std::min<zip_uint64_t>(st.size, std::max<zip_uint64_t>(st.comp_size * 3, 256));
                    sec.estimatedSize = std::max(1, static_cast<int>(std::min<zip_uint64_t>(est, 50000000)));
                }
            }
            if (sec.estimatedSize <= 0)
                sec.estimatedSize = 1024;
            m_hrefToSection.insert(mi.href, m_sections.size());
            m_hrefToSection.insert(mi.href.toLower(), m_sections.size());
            m_sections.append(sec);
        }
    }

    if (m_sections.isEmpty()) {
        if (errorOut)
            *errorOut = QStringLiteral("EPUB contains no readable sections.");
        return false;
    }

    if (!spineNcxId.isEmpty() && manifestById.contains(spineNcxId))
        ncxHref = manifestById[spineNcxId].href;

    if (!navHref.isEmpty()) {
        const QByteArray navData = readZipEntry(navHref);
        pugi::xml_document navDoc;
        if (navDoc.load_buffer(navData.constData(), navData.size())) {
            const QString navDir = dirOfPath(navHref);
            for (const pugi::xpath_node &xn : navDoc.select_nodes("//*[local-name()='nav']")) {
                const pugi::xml_node n = xn.node();
                const QString epubType = attrValueByLocalName(n, QStringLiteral("type")).toLower();
                if (epubType.split(' ').contains("toc")) {
                    for (pugi::xml_node ch = n.first_child(); ch; ch = ch.next_sibling()) {
                        const QString t = localTagName(ch.name());
                        if (t == "ol" || t == "ul") {
                            collectNavTocList(ch, navDir, 0, m_toc);
                            break;
                        }
                    }
                    break;
                }
            }
        }
    }

    if (m_toc.isEmpty() && !ncxHref.isEmpty()) {
        const QByteArray ncxData = readZipEntry(ncxHref);
        pugi::xml_document ncxDoc;
        if (ncxDoc.load_buffer(ncxData.constData(), ncxData.size())) {
            const QString ncxDir = dirOfPath(ncxHref);
            for (const pugi::xpath_node &xn : ncxDoc.select_nodes("//*[local-name()='navMap']")) {
                const pugi::xml_node n = xn.node();
                collectNcxNavPoints(n, ncxDir, 0, m_toc);
                break;
            }
        }
    }

    QString resolvedCoverHref = coverPropertyHref;
    if (resolvedCoverHref.isEmpty() && !coverMetaValue.isEmpty()) {
        if (manifestById.contains(coverMetaValue)) {
            const ManifestItem &mi = manifestById[coverMetaValue];
            if (mi.mediaType.startsWith("image/"))
                resolvedCoverHref = mi.href;
        }
        if (resolvedCoverHref.isEmpty()) {
            const QString asPath = resolveRelativePath(opfDir, coverMetaValue);
            if (manifestByHref.contains(asPath) && manifestByHref[asPath].mediaType.startsWith("image/"))
                resolvedCoverHref = asPath;
        }
    }
    if (resolvedCoverHref.isEmpty() && !guideCoverHref.isEmpty()) {
        const ManifestItem mi = manifestByHref.value(guideCoverHref);
        if (mi.mediaType.startsWith("image/") || isImageExtension(guideCoverHref)) {
            resolvedCoverHref = guideCoverHref;
        } else {
            const QByteArray xhtml = readZipEntry(guideCoverHref);
            if (!xhtml.isEmpty())
                resolvedCoverHref = extractFirstImageFromXhtml(xhtml, dirOfPath(guideCoverHref));
        }
    }

    if (!resolvedCoverHref.isEmpty()) {
        const QByteArray data = readZipEntry(resolvedCoverHref);
        if (!data.isEmpty()) {
            m_coverData = data;
            m_coverMime = manifestByHref.contains(resolvedCoverHref)
                ? manifestByHref[resolvedCoverHref].mediaType
                : mimeFromBytes(data);
        }
    }

    for (const TocEntry &entry : m_toc) {
        const int secIdx = resolveHrefToSection(entry.href);
        if (secIdx >= 0 && secIdx < m_sections.size() && m_sections[secIdx].title.isEmpty())
            m_sections[secIdx].title = entry.label;
    }

    if (!m_coverData.isEmpty() && m_sections.size() > 1) {
        const QString firstHref = m_sections[0].href;
        const QString fileName = QFileInfo(firstHref).fileName().toLower();
        static const QRegularExpression coverNameRe(QStringLiteral("(^|[-_])(cover|cvi)([-_.]|$)"));
        bool isCoverSection = (!guideCoverHref.isEmpty() && firstHref == guideCoverHref)
            || coverNameRe.match(fileName).hasMatch()
            || m_sections[0].title.compare(QStringLiteral("cover"), Qt::CaseInsensitive) == 0;
        if (!isCoverSection && !resolvedCoverHref.isEmpty()) {
            const QByteArray firstRaw = readZipEntry(firstHref);
            if (!firstRaw.isEmpty()
                && stripHtmlToPlainText(QString::fromUtf8(firstRaw)).isEmpty()
                && extractFirstImageFromXhtml(firstRaw, dirOfPath(firstHref)) == resolvedCoverHref) {
                isCoverSection = true;
            }
        }
        if (isCoverSection)
            m_sections[0].linear = false;
    }

    return true;
}

bool Book::loadCbz(const QString &path, QString *errorOut) {
    int err = 0;
    m_zip = zip_open(path.toUtf8().constData(), ZIP_RDONLY, &err);
    if (!m_zip) {
        if (errorOut)
            *errorOut = QStringLiteral("Could not open CBZ archive.");
        return false;
    }
    m_format = Format::Cbz;

    QStringList images;
    const zip_int64_t numEntries = zip_get_num_entries(m_zip, 0);
    for (zip_int64_t i = 0; i < numEntries; ++i) {
        const char *rawName = zip_get_name(m_zip, static_cast<zip_uint64_t>(i), 0);
        if (!rawName)
            continue;
        const QString name = cleanPath(QString::fromUtf8(rawName));
        m_zipIndexByName.insert(name, i);
        m_zipIndexByLower.insert(name.toLower(), i);
        if (name.startsWith("__MACOSX/") || QFileInfo(name).fileName().startsWith('.'))
            continue;
        if (isImageExtension(name))
            images.append(name);
    }

    if (images.isEmpty()) {
        if (errorOut)
            *errorOut = QStringLiteral("CBZ archive contains no images.");
        return false;
    }

    QCollator collator;
    collator.setNumericMode(true);
    std::sort(images.begin(), images.end(), [&](const QString &a, const QString &b) {
        return collator.compare(a, b) < 0;
    });

    m_coverData = readZipEntry(images[0]);
    m_coverMime = mimeFromFilename(images[0]);

    const int startIdx = images.size() > 1 ? 1 : 0;
    for (int i = startIdx; i < images.size(); ++i) {
        BookSection sec;
        sec.id = images[i];
        sec.href = images[i];
        sec.title = QStringLiteral("Page %1").arg(i + 1);
        sec.isImagePage = true;
        sec.estimatedSize = 1000;
        m_hrefToSection.insert(sec.href, m_sections.size());
        m_sections.append(sec);
    }

    return true;
}

bool Book::loadFb2(const QString &path, QString *errorOut) {
    m_format = Format::Fb2;
    QByteArray xmlData;
    const QString lower = path.toLower();
    if (lower.endsWith(".zip") || lower.endsWith(".fbz")) {
        int err = 0;
        zip_t *z = zip_open(path.toUtf8().constData(), ZIP_RDONLY, &err);
        if (!z) {
            if (errorOut)
                *errorOut = QStringLiteral("Could not open compressed FB2 archive.");
            return false;
        }
        const zip_int64_t n = zip_get_num_entries(z, 0);
        for (zip_int64_t i = 0; i < n; ++i) {
            const char *nm = zip_get_name(z, static_cast<zip_uint64_t>(i), 0);
            if (!nm)
                continue;
            if (QString::fromUtf8(nm).endsWith(".fb2", Qt::CaseInsensitive)) {
                zip_file_t *zf = zip_fopen_index(z, static_cast<zip_uint64_t>(i), 0);
                if (zf) {
                    char buf[16384];
                    for (;;) {
                        const zip_int64_t r = zip_fread(zf, buf, sizeof(buf));
                        if (r <= 0)
                            break;
                        xmlData.append(buf, static_cast<int>(r));
                    }
                    zip_fclose(zf);
                }
                break;
            }
        }
        zip_close(z);
    } else {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            if (errorOut)
                *errorOut = QStringLiteral("Could not read FB2 file.");
            return false;
        }
        xmlData = file.readAll();
    }

    pugi::xml_document doc;
    if (!doc.load_buffer(xmlData.constData(), xmlData.size())) {
        if (errorOut)
            *errorOut = QStringLiteral("Could not parse FB2 XML.");
        return false;
    }

    pugi::xml_node root = doc.document_element();
    QString coverBinId;

    for (pugi::xml_node ch = root.first_child(); ch; ch = ch.next_sibling()) {
        const QString tag = localTagName(ch.name());
        if (tag == "description") {
            for (pugi::xml_node d = ch.first_child(); d; d = d.next_sibling()) {
                if (localTagName(d.name()) != "title-info")
                    continue;
                QStringList authors;
                for (pugi::xml_node ti = d.first_child(); ti; ti = ti.next_sibling()) {
                    const QString t = localTagName(ti.name());
                    if (t == "book-title") {
                        const QString title = collectNodeText(ti);
                        if (!title.isEmpty())
                            m_title = title;
                    } else if (t == "author") {
                        QStringList parts;
                        for (pugi::xml_node ap = ti.first_child(); ap; ap = ap.next_sibling()) {
                            const QString at = localTagName(ap.name());
                            if (at == "first-name" || at == "middle-name" || at == "last-name") {
                                const QString v = collectNodeText(ap);
                                if (!v.isEmpty())
                                    parts.append(v);
                            }
                        }
                        if (!parts.isEmpty())
                            authors.append(parts.join(' '));
                    } else if (t == "coverpage") {
                        for (pugi::xml_node img = ti.first_child(); img; img = img.next_sibling()) {
                            if (localTagName(img.name()) == "image") {
                                QString href = attrValueByLocalName(img, QStringLiteral("href"));
                                if (href.startsWith('#'))
                                    href.remove(0, 1);
                                if (!href.isEmpty()) {
                                    coverBinId = href;
                                    break;
                                }
                            }
                        }
                    }
                }
                if (!authors.isEmpty())
                    m_author = authors.join(QStringLiteral(", "));
            }
        } else if (tag == "binary") {
            const QString id = QString::fromUtf8(ch.attribute("id").value());
            if (!id.isEmpty()) {
                const QByteArray decoded = QByteArray::fromBase64(QByteArray(ch.child_value()));
                m_memoryResources.insert(QStringLiteral("fb2-bin:") + id, decoded);
                if (id == coverBinId && !decoded.isEmpty()) {
                    m_coverData = decoded;
                    const QString ct = QString::fromUtf8(ch.attribute("content-type").value());
                    m_coverMime = ct.isEmpty() ? mimeFromBytes(decoded) : ct;
                }
            }
        }
    }

    int secCounter = 0;
    for (pugi::xml_node body = root.first_child(); body; body = body.next_sibling()) {
        if (localTagName(body.name()) != "body")
            continue;
        const QString bodyName = QString::fromUtf8(body.attribute("name").value()).toLower();
        if (bodyName == "notes") {
            for (pugi::xml_node sec = body.first_child(); sec; sec = sec.next_sibling()) {
                if (localTagName(sec.name()) != "section")
                    continue;
                const QString id = QString::fromUtf8(sec.attribute("id").value());
                if (id.isEmpty())
                    continue;
                QString noteHtml;
                convertFb2NodeToHtml(sec, noteHtml);
                m_footnotes.insert(id, noteHtml);
            }
            continue;
        }

        bool hasSections = false;
        for (pugi::xml_node ch = body.first_child(); ch; ch = ch.next_sibling()) {
            if (localTagName(ch.name()) == "section") {
                hasSections = true;
                QString secTitle;
                for (pugi::xml_node sc = ch.first_child(); sc; sc = sc.next_sibling()) {
                    if (localTagName(sc.name()) == "title") {
                        secTitle = collectNodeText(sc);
                        break;
                    }
                }
                QString html = QStringLiteral("<html><body>");
                convertFb2NodeToHtml(ch, html);
                html += QStringLiteral("</body></html>");

                BookSection bs;
                bs.id = QStringLiteral("fb2-sec-%1").arg(secCounter++);
                bs.href = bs.id;
                bs.title = secTitle;
                bs.inlineHtml = html;
                bs.estimatedSize = std::max(1, static_cast<int>(html.size()));
                m_hrefToSection.insert(bs.href, m_sections.size());
                m_sections.append(bs);
                if (!secTitle.isEmpty())
                    m_toc.append({secTitle, bs.href, 0});
            }
        }
        if (!hasSections) {
            QString html = QStringLiteral("<html><body>");
            convertFb2NodeToHtml(body, html);
            html += QStringLiteral("</body></html>");
            BookSection bs;
            bs.id = QStringLiteral("fb2-sec-%1").arg(secCounter++);
            bs.href = bs.id;
            bs.title = m_title;
            bs.inlineHtml = html;
            bs.estimatedSize = std::max(1, static_cast<int>(html.size()));
            m_hrefToSection.insert(bs.href, m_sections.size());
            m_sections.append(bs);
        }
    }

    if (m_sections.isEmpty()) {
        if (errorOut)
            *errorOut = QStringLiteral("FB2 document contains no readable sections.");
        return false;
    }

    return true;
}

bool Book::loadMobi(const QString &path, QString *errorOut) {
    m_format = Format::Mobi;
    m_mobi = std::make_unique<MobiStore>();
    m_mobi->file.setFileName(path);
    if (!m_mobi->file.open(QIODevice::ReadOnly)) {
        if (errorOut)
            *errorOut = QStringLiteral("Could not open MOBI file.");
        return false;
    }

    const qint64 fileSize = m_mobi->file.size();
    const QByteArray pdbHeader = m_mobi->file.read(78);
    if (pdbHeader.size() < 78) {
        if (errorOut)
            *errorOut = QStringLiteral("Invalid MOBI header.");
        return false;
    }
    const QByteArray magic = pdbHeader.mid(60, 8);
    if (magic != "BOOKMOBI" && magic != "TEXtREAd") {
        if (errorOut)
            *errorOut = QStringLiteral("File is not a valid MOBI/AZW3 book.");
        return false;
    }
    const quint16 numRecords = readBE16(pdbHeader, 76);
    const QByteArray recTable = m_mobi->file.read(numRecords * 8);
    if (recTable.size() < numRecords * 8 || numRecords == 0) {
        if (errorOut)
            *errorOut = QStringLiteral("Invalid MOBI record table.");
        return false;
    }

    QVector<qint64> starts;
    starts.reserve(numRecords);
    for (int i = 0; i < numRecords; ++i)
        starts.append(readBE32(recTable, i * 8));
    for (int i = 0; i < numRecords; ++i) {
        const qint64 end = (i + 1 < numRecords) ? starts[i + 1] : fileSize;
        m_mobi->recordRanges.append({starts[i], end});
    }

    struct ParsedHeaders {
        quint16 compression = 0;
        quint16 numTextRecords = 0;
        quint16 encryption = 0;
        quint32 mobiLength = 0;
        quint32 encoding = 65001;
        quint32 version = 0;
        quint32 titleOffset = 0;
        quint32 titleLength = 0;
        quint32 resourceStart = 0;
        quint32 huffcdic = 0;
        quint32 numHuffcdic = 0;
        quint32 exthFlag = 0;
        quint32 trailingFlags = 0;
        quint32 indx = 0xFFFFFFFFu;
        quint32 fdst = 0xFFFFFFFFu;
        quint32 frag = 0xFFFFFFFFu;
        quint32 skel = 0xFFFFFFFFu;
        QString title;
        QStringList creators;
        quint32 boundary = 0xFFFFFFFFu;
        quint32 coverOffset = 0xFFFFFFFFu;
        quint32 thumbOffset = 0xFFFFFFFFu;
        QString progressionDir;
    };

    auto parseHeaders = [](const QByteArray &rec0) -> ParsedHeaders {
        ParsedHeaders h;
        if (rec0.size() < 16)
            return h;
        h.compression = readBE16(rec0, 0);
        h.numTextRecords = readBE16(rec0, 8);
        h.encryption = readBE16(rec0, 12);
        if (rec0.size() < 132 || rec0.mid(16, 4) != "MOBI")
            return h;
        h.mobiLength = readBE32(rec0, 20);
        h.encoding = readBE32(rec0, 28);
        h.version = readBE32(rec0, 36);
        h.titleOffset = readBE32(rec0, 84);
        h.titleLength = readBE32(rec0, 88);
        h.resourceStart = readBE32(rec0, 108);
        h.huffcdic = readBE32(rec0, 112);
        h.numHuffcdic = readBE32(rec0, 116);
        h.exthFlag = readBE32(rec0, 128);
        if (rec0.size() >= 248) {
            h.trailingFlags = readBE32(rec0, 240);
            h.indx = readBE32(rec0, 244);
        }
        if (h.version >= 8 && rec0.size() >= 260) {
            h.fdst = readBE32(rec0, 192);
            h.frag = readBE32(rec0, 248);
            h.skel = readBE32(rec0, 252);
        }
        if (h.titleOffset + h.titleLength <= static_cast<quint32>(rec0.size()))
            h.title = decodeMobiBytes(rec0.mid(static_cast<int>(h.titleOffset), static_cast<int>(h.titleLength)), h.encoding);

        if (h.exthFlag & 0x40u) {
            const int exthStart = static_cast<int>(h.mobiLength) + 16;
            if (exthStart + 12 <= rec0.size() && rec0.mid(exthStart, 4) == "EXTH") {
                const quint32 count = readBE32(rec0, exthStart + 8);
                int pos = exthStart + 12;
                for (quint32 i = 0; i < count && pos + 8 <= rec0.size(); ++i) {
                    const quint32 type = readBE32(rec0, pos);
                    const quint32 len = readBE32(rec0, pos + 4);
                    if (len < 8 || pos + static_cast<int>(len) > rec0.size())
                        break;
                    const QByteArray payload = rec0.mid(pos + 8, static_cast<int>(len) - 8);
                    pos += static_cast<int>(len);
                    if (type == 100)
                        h.creators.append(decodeHtmlEntities(decodeMobiBytes(payload, h.encoding)));
                    else if (type == 121 && payload.size() >= 4)
                        h.boundary = readBE32(payload, 0);
                    else if (type == 201 && payload.size() >= 4)
                        h.coverOffset = readBE32(payload, 0);
                    else if (type == 202 && payload.size() >= 4)
                        h.thumbOffset = readBE32(payload, 0);
                    else if (type == 503)
                        h.title = decodeHtmlEntities(decodeMobiBytes(payload, h.encoding));
                    else if (type == 527)
                        h.progressionDir = QString::fromLatin1(payload).trimmed().toLower();
                }
            }
        }
        return h;
    };

    const QByteArray rec0 = m_mobi->readRawRecord(0);
    ParsedHeaders headers = parseHeaders(rec0);
    if (headers.encryption != 0) {
        if (errorOut)
            *errorOut = QStringLiteral("DRM-encrypted MOBI/AZW books are not supported.");
        return false;
    }

    m_mobi->resourceStart = headers.resourceStart;
    quint32 startRecord = 0;
    bool isKf8 = headers.version >= 8;
    if (!isKf8 && headers.boundary < static_cast<quint32>(m_mobi->recordRanges.size())) {
        const quint32 kf8Boundary = headers.boundary;
        const ParsedHeaders kf8Headers = parseHeaders(m_mobi->readRawRecord(kf8Boundary));
        if (kf8Headers.version >= 8 && kf8Headers.encryption == 0) {
            const quint32 origCover = headers.coverOffset;
            const quint32 origThumb = headers.thumbOffset;
            const QString origTitle = headers.title;
            const QStringList origCreators = headers.creators;
            headers = kf8Headers;
            if (headers.coverOffset == 0xFFFFFFFFu) {
                headers.coverOffset = origCover;
                headers.thumbOffset = origThumb;
            }
            if (headers.title.trimmed().isEmpty())
                headers.title = origTitle;
            if (headers.creators.isEmpty())
                headers.creators = origCreators;
            startRecord = kf8Boundary;
            isKf8 = true;
        }
    }

    if (!headers.title.trimmed().isEmpty())
        m_title = headers.title.trimmed();
    if (!headers.creators.isEmpty())
        m_author = headers.creators.join(QStringLiteral(", "));
    if (headers.progressionDir == "rtl")
        m_rtl = true;

    const quint32 coverOff = headers.coverOffset < 0xFFFFFFFFu ? headers.coverOffset
                           : headers.thumbOffset < 0xFFFFFFFFu ? headers.thumbOffset
                                                               : 0xFFFFFFFFu;
    if (coverOff < 0xFFFFFFFFu) {
        const QByteArray cdata = m_mobi->readResourceRecord(coverOff);
        if (!cdata.isEmpty()) {
            m_coverData = cdata;
            m_coverMime = mimeFromBytes(cdata);
        }
    }

    auto loadRelRecord = [&](quint32 idx) -> QByteArray {
        return m_mobi->readRawRecord(startRecord + idx);
    };

    HuffDict huff;
    if (headers.compression == 17480) {
        const QByteArray huffRec = loadRelRecord(headers.huffcdic);
        if (huffRec.size() < 16 || huffRec.left(4) != "HUFF") {
            if (errorOut)
                *errorOut = QStringLiteral("Invalid HUFF compression record.");
            return false;
        }
        const quint32 off1 = readBE32(huffRec, 8);
        const quint32 off2 = readBE32(huffRec, 12);
        for (int i = 0; i < 256; ++i) {
            const quint32 x = readBE32(huffRec, static_cast<int>(off1) + i * 4);
            huff.table1[i] = {(x & 0x80u) != 0, static_cast<int>(x & 0x1Fu), x >> 8};
        }
        for (int i = 1; i <= 32; ++i) {
            const int o = static_cast<int>(off2) + (i - 1) * 8;
            huff.table2[i] = {readBE32(huffRec, o), readBE32(huffRec, o + 4)};
        }
        for (quint32 i = 1; i < headers.numHuffcdic; ++i) {
            const QByteArray cdicRec = loadRelRecord(headers.huffcdic + i);
            if (cdicRec.size() < 16 || cdicRec.left(4) != "CDIC")
                break;
            const quint32 cdicLen = readBE32(cdicRec, 4);
            const quint32 totalEntries = readBE32(cdicRec, 8);
            const quint32 codeLen = readBE32(cdicRec, 12);
            const quint32 count = std::min(1u << codeLen, totalEntries - static_cast<quint32>(huff.dict.size()));
            const QByteArray buf = cdicRec.mid(static_cast<int>(cdicLen));
            for (quint32 j = 0; j < count; ++j) {
                const quint16 entryOff = readBE16(buf, static_cast<int>(j) * 2);
                const quint16 x = readBE16(buf, entryOff);
                const int len = x & 0x7FFFu;
                const bool dec = (x & 0x8000u) != 0;
                huff.dict.append({buf.mid(entryOff + 2, len), dec});
            }
        }
        huff.valid = true;
    }

    const bool multibyte = (headers.trailingFlags & 1u) != 0;
    const int numTrailing = popcount32(headers.trailingFlags >> 1);
    auto stripTrailing = [&](QByteArray raw) -> QByteArray {
        for (int t = 0; t < numTrailing && !raw.isEmpty(); ++t) {
            const int len = readVarLenFromEnd(raw);
            if (len <= 0 || len > raw.size())
                break;
            raw.chop(len);
        }
        if (multibyte && !raw.isEmpty()) {
            const int len = (static_cast<unsigned char>(raw[raw.size() - 1]) & 0x3) + 1;
            if (len <= raw.size())
                raw.chop(len);
        }
        return raw;
    };

    QByteArray fullText;
    fullText.reserve(headers.numTextRecords * 4096);
    for (quint16 i = 0; i < headers.numTextRecords; ++i) {
        QByteArray rec = stripTrailing(loadRelRecord(i + 1));
        if (headers.compression == 1)
            fullText.append(rec);
        else if (headers.compression == 2)
            fullText.append(decompressPalmDoc(rec));
        else if (headers.compression == 17480)
            fullText.append(huff.decompress(rec));
    }

    if (fullText.isEmpty()) {
        if (errorOut)
            *errorOut = QStringLiteral("MOBI book contains no readable text.");
        return false;
    }

    auto rewriteKindleUris = [](QString html) -> QString {
        static const QRegularExpression embedRe(
            QStringLiteral("kindle:(embed|flow):([0-9A-Za-z]+)(?:\\?mime=[^\"'\\s)]+)?"));
        QString out;
        qsizetype last = 0;
        for (auto it = embedRe.globalMatch(html); it.hasNext();) {
            const auto m = it.next();
            out += html.mid(last, m.capturedStart() - last);
            bool ok = false;
            const int id = m.captured(2).toInt(&ok, 32);
            if (ok && m.captured(1) == "embed")
                out += QStringLiteral("mobi-res:%1").arg(std::max(0, id - 1));
            else if (ok && m.captured(1) == "flow")
                out += QStringLiteral("mobi-flow:%1").arg(id);
            else
                out += m.captured(0);
            last = m.capturedEnd();
        }
        if (last > 0) {
            out += html.mid(last);
            html = out;
        }
        static const QRegularExpression recIndexRe(
            QStringLiteral("recindex\\s*=\\s*['\"]?(\\d+)['\"]?"),
            QRegularExpression::CaseInsensitiveOption);
        out.clear();
        last = 0;
        for (auto it = recIndexRe.globalMatch(html); it.hasNext();) {
            const auto m = it.next();
            out += html.mid(last, m.capturedStart() - last);
            const int idx = std::max(0, m.captured(1).toInt() - 1);
            out += QStringLiteral("src=\"mobi-res:%1\"").arg(idx);
            last = m.capturedEnd();
        }
        if (last > 0) {
            out += html.mid(last);
            html = out;
        }
        return html;
    };

    if (isKf8 && headers.fdst < 0xFFFFFFFFu && headers.skel < 0xFFFFFFFFu && headers.frag < 0xFFFFFFFFu) {
        const QByteArray fdstRec = loadRelRecord(headers.fdst);
        QVector<QPair<quint32, quint32>> fdstTable;
        if (fdstRec.size() >= 12 && fdstRec.left(4) == "FDST") {
            const quint32 numEntries = readBE32(fdstRec, 8);
            for (quint32 i = 0; i < numEntries && static_cast<int>(12 + i * 8 + 8) <= fdstRec.size(); ++i)
                fdstTable.append({readBE32(fdstRec, 12 + static_cast<int>(i) * 8),
                                  readBE32(fdstRec, 16 + static_cast<int>(i) * 8)});
        }
        for (int i = 1; i < fdstTable.size(); ++i) {
            const auto [s, e] = fdstTable[i];
            if (e > s && static_cast<int>(e) <= fullText.size()) {
                QByteArray flowData = fullText.mid(static_cast<int>(s), static_cast<int>(e - s));
                const QString flowStr = rewriteKindleUris(decodeMobiBytes(flowData, headers.encoding));
                m_mobi->flows.insert(i, flowStr.toUtf8());
            }
        }

        const IndxTable skelData = parseIndx(headers.skel, loadRelRecord);
        const IndxTable fragData = parseIndx(headers.frag, loadRelRecord);

        int fragCursor = 0;
        for (int sIdx = 0; sIdx < skelData.entries.size(); ++sIdx) {
            const IndxEntry &sk = skelData.entries[sIdx];
            const int numFrag = sk.tags.value(1).isEmpty() ? 0 : static_cast<int>(sk.tags.value(1)[0]);
            const auto posPair = sk.tags.value(6);
            if (posPair.size() < 2)
                continue;
            const int skelOff = static_cast<int>(posPair[0]);
            const int skelLen = static_cast<int>(posPair[1]);
            QByteArray combined = fullText.mid(skelOff, skelLen);

            int baseOffset = skelLen;
            int insertedBytes = 0;
            for (int f = 0; f < numFrag && fragCursor < fragData.entries.size(); ++f, ++fragCursor) {
                const IndxEntry &fr = fragData.entries[fragCursor];
                const auto fp = fr.tags.value(6);
                if (fp.size() < 2)
                    continue;
                const int insertOffset = fr.name.toInt();
                const int fragOff = static_cast<int>(fp[0]);
                const int fragLen = static_cast<int>(fp[1]);
                const QByteArray fragBytes = fullText.mid(skelOff + baseOffset + fragOff, fragLen);
                const int where = std::clamp(insertOffset + insertedBytes, 0, static_cast<int>(combined.size()));
                combined.insert(where, fragBytes);
                insertedBytes += fragBytes.size();
            }

            const QString html = rewriteKindleUris(decodeMobiBytes(combined, headers.encoding));
            BookSection bs;
            bs.id = QStringLiteral("kf8-%1").arg(sIdx);
            bs.href = bs.id;
            bs.inlineHtml = html;
            bs.linear = numFrag > 0;
            bs.estimatedSize = std::max(1, static_cast<int>(html.size()));
            m_hrefToSection.insert(bs.href, m_sections.size());
            m_sections.append(bs);
        }

        if (headers.indx < 0xFFFFFFFFu) {
            const IndxTable ncx = parseIndx(headers.indx, loadRelRecord);
            for (const IndxEntry &e : ncx.entries) {
                const auto labelTag = e.tags.value(3);
                const auto depthTag = e.tags.value(4);
                const auto fidTag = e.tags.value(6);
                if (labelTag.isEmpty())
                    continue;
                const QString label = decodeHtmlEntities(ncx.cncx.value(labelTag[0])).simplified();
                const int depth = depthTag.isEmpty() ? 0 : static_cast<int>(depthTag[0]);
                int secIdx = 0;
                if (!fidTag.isEmpty()) {
                    const int targetFrag = static_cast<int>(fidTag[0]);
                    int acc = 0;
                    for (int i = 0; i < skelData.entries.size(); ++i) {
                        const int nf = skelData.entries[i].tags.value(1).isEmpty()
                            ? 0 : static_cast<int>(skelData.entries[i].tags.value(1)[0]);
                        if (targetFrag < acc + nf) {
                            secIdx = i;
                            break;
                        }
                        acc += nf;
                    }
                }
                if (!label.isEmpty() && secIdx >= 0 && secIdx < m_sections.size()) {
                    m_toc.append({label, m_sections[secIdx].href, depth});
                    if (m_sections[secIdx].title.isEmpty())
                        m_sections[secIdx].title = label;
                }
            }
        }
    }

    if (m_sections.isEmpty()) {
        struct MobiChunk {
            int byteStart = 0;
            int byteEnd = 0;
            QByteArray rawBytes;
            int sectionIdx = -1;
        };
        QVector<MobiChunk> chunks;
        static const QRegularExpression pbByteRe(QStringLiteral("<\\s*(?:mbp:)?pagebreak[^>]*>"),
                                                 QRegularExpression::CaseInsensitiveOption);
        const QString fullLatin1 = QString::fromLatin1(fullText);
        int cursor = 0;
        for (auto it = pbByteRe.globalMatch(fullLatin1); it.hasNext();) {
            const auto m = it.next();
            const int s = static_cast<int>(m.capturedStart());
            if (s > cursor)
                chunks.append({cursor, s, fullText.mid(cursor, s - cursor), -1});
            cursor = static_cast<int>(m.capturedEnd());
        }
        if (cursor < fullText.size())
            chunks.append({cursor, static_cast<int>(fullText.size()), fullText.mid(cursor), -1});
        if (chunks.isEmpty())
            chunks.append({0, static_cast<int>(fullText.size()), fullText, -1});

        static const QRegularExpression fileposRe(QStringLiteral("filepos\\s*=\\s*['\"]?0*(\\d+)['\"]?"),
                                                  QRegularExpression::CaseInsensitiveOption);
        QSet<int> referencedOffsets;
        for (auto it = fileposRe.globalMatch(fullLatin1); it.hasNext();) {
            bool ok = false;
            const int off = it.next().captured(1).toInt(&ok);
            if (ok && off >= 0 && off < fullText.size())
                referencedOffsets.insert(off);
        }

        int secCounter = 0;
        for (MobiChunk &ch : chunks) {
            const QString decoded = decodeMobiBytes(ch.rawBytes, headers.encoding);
            if (stripHtmlToPlainText(decoded).isEmpty() && !decoded.contains("<img", Qt::CaseInsensitive))
                continue;
            ch.sectionIdx = secCounter++;
        }

        auto sectionForByteOffset = [&](int off) -> int {
            for (const MobiChunk &ch : chunks) {
                if (ch.sectionIdx < 0)
                    continue;
                if (off >= ch.byteStart && off < ch.byteEnd)
                    return ch.sectionIdx;
            }
            for (const MobiChunk &ch : chunks) {
                if (ch.sectionIdx >= 0 && ch.byteStart >= off)
                    return ch.sectionIdx;
            }
            return -1;
        };

        for (MobiChunk &ch : chunks) {
            if (ch.sectionIdx < 0)
                continue;
            QByteArray bytes = ch.rawBytes;
            QVector<int> localOffsets;
            for (int off : referencedOffsets) {
                if (off >= ch.byteStart && off < ch.byteEnd)
                    localOffsets.append(off - ch.byteStart);
            }
            std::sort(localOffsets.begin(), localOffsets.end(), std::greater<int>());
            for (int loc : localOffsets) {
                int pos = std::clamp(loc, 0, static_cast<int>(bytes.size()));
                const int lastLt = bytes.lastIndexOf('<', pos);
                const int lastGt = bytes.lastIndexOf('>', pos);
                if (lastLt > lastGt)
                    pos = lastLt;
                const QByteArray anchor = QStringLiteral("<a id=\"fp-%1\"></a>").arg(ch.byteStart + loc).toUtf8();
                bytes.insert(pos, anchor);
            }

            QString html = rewriteKindleUris(decodeMobiBytes(bytes, headers.encoding));
            QString rewritten;
            qsizetype last = 0;
            for (auto it = fileposRe.globalMatch(html); it.hasNext();) {
                const auto m = it.next();
                rewritten += html.mid(last, m.capturedStart() - last);
                bool ok = false;
                const int off = m.captured(1).toInt(&ok);
                const int targetSec = ok ? sectionForByteOffset(off) : -1;
                if (targetSec >= 0)
                    rewritten += QStringLiteral("href=\"mobi-%1#fp-%2\"").arg(targetSec).arg(off);
                else
                    rewritten += m.captured(0);
                last = m.capturedEnd();
            }
            if (last > 0) {
                rewritten += html.mid(last);
                html = rewritten;
            }

            BookSection bs;
            bs.id = QStringLiteral("mobi-%1").arg(ch.sectionIdx);
            bs.href = bs.id;
            bs.inlineHtml = html.contains("<body", Qt::CaseInsensitive)
                ? html
                : QStringLiteral("<html><body>%1</body></html>").arg(html);
            bs.estimatedSize = std::max(1, static_cast<int>(bs.inlineHtml.size()));
            static const QRegularExpression headingRe(
                QStringLiteral("<h[1-3]\\b[^>]*>([\\s\\S]*?)</h[1-3]>"),
                QRegularExpression::CaseInsensitiveOption);
            const auto hm = headingRe.match(bs.inlineHtml);
            if (hm.hasMatch())
                bs.title = stripHtmlToPlainText(hm.captured(1)).simplified();
            m_hrefToSection.insert(bs.href, m_sections.size());
            m_sections.append(bs);
        }
        if (m_sections.isEmpty()) {
            const QString allHtml = rewriteKindleUris(decodeMobiBytes(fullText, headers.encoding));
            BookSection bs;
            bs.id = QStringLiteral("mobi-0");
            bs.href = bs.id;
            bs.inlineHtml = allHtml;
            bs.estimatedSize = std::max(1, static_cast<int>(allHtml.size()));
            m_hrefToSection.insert(bs.href, 0);
            m_sections.append(bs);
        }
        if (m_toc.isEmpty() && m_sections.size() > 1) {
            for (const BookSection &bs : m_sections) {
                if (!bs.title.isEmpty())
                    m_toc.append({bs.title, bs.href, 0});
            }
        }
    }

    if (!m_coverData.isEmpty() && m_sections.size() > 1) {
        const QString firstPlain = stripHtmlToPlainText(m_sections[0].inlineHtml);
        if (firstPlain.isEmpty()
            && (m_sections[0].inlineHtml.contains(QStringLiteral("mobi-res:"))
                || m_sections[0].inlineHtml.contains(QStringLiteral("mobi-flow:")))) {
            m_sections[0].linear = false;
        }
    }

    return true;
}

void Book::finalizeWeights() {
    m_sectionStarts.resize(m_sections.size());
    m_sectionWeights.resize(m_sections.size());
    double total = 0.0;
    for (const BookSection &sec : m_sections) {
        if (sec.linear)
            total += std::max(1, sec.estimatedSize);
    }
    if (total <= 0.0)
        total = 1.0;
    double acc = 0.0;
    for (int i = 0; i < m_sections.size(); ++i) {
        m_sectionStarts[i] = acc / total;
        const double w = m_sections[i].linear ? (std::max(1, m_sections[i].estimatedSize) / total) : 0.0;
        m_sectionWeights[i] = w;
        acc += m_sections[i].linear ? std::max(1, m_sections[i].estimatedSize) : 0.0;
    }
}

int Book::firstLinearSection() const {
    for (int i = 0; i < m_sections.size(); ++i) {
        if (m_sections[i].linear)
            return i;
    }
    return m_sections.isEmpty() ? -1 : 0;
}

int Book::nextLinearSection(int from) const {
    for (int i = from + 1; i < m_sections.size(); ++i) {
        if (m_sections[i].linear)
            return i;
    }
    return -1;
}

int Book::prevLinearSection(int from) const {
    for (int i = from - 1; i >= 0; --i) {
        if (m_sections[i].linear)
            return i;
    }
    return -1;
}

QString Book::sectionHtml(int index) const {
    if (index < 0 || index >= m_sections.size())
        return {};
    const BookSection &sec = m_sections[index];
    if (sec.isImagePage)
        return {};
    if (!sec.inlineHtml.isEmpty())
        return sec.inlineHtml;
    if (m_format == Format::Epub) {
        const QByteArray raw = readZipEntry(sec.href);
        return QString::fromUtf8(raw);
    }
    return {};
}

QString Book::sectionPlainText(int index) const {
    return stripHtmlToPlainText(sectionHtml(index));
}

QString Book::sectionTitleFor(int index) const {
    if (index < 0 || index >= m_sections.size())
        return {};
    if (!m_sections[index].title.isEmpty())
        return m_sections[index].title;
    for (int i = index - 1; i >= 0; --i) {
        if (!m_sections[i].title.isEmpty())
            return m_sections[i].title;
    }
    return {};
}

QByteArray Book::readResource(const QString &resolvedHref) const {
    if (resolvedHref.isEmpty())
        return {};
    if (m_memoryResources.contains(resolvedHref))
        return m_memoryResources.value(resolvedHref);
    if (resolvedHref.startsWith("mobi-res:") && m_mobi) {
        bool ok = false;
        const quint32 idx = resolvedHref.mid(9).toUInt(&ok);
        if (ok)
            return m_mobi->readResourceRecord(idx);
    }
    if (resolvedHref.startsWith("mobi-flow:") && m_mobi) {
        bool ok = false;
        const int idx = resolvedHref.mid(10).toInt(&ok);
        if (ok)
            return m_mobi->flows.value(idx);
    }
    if (m_zip) {
        QByteArray data = readZipEntry(resolvedHref);
        const QString cleaned = cleanPath(resolvedHref);
        const QString alg = m_obfuscatedFonts.value(cleaned);
        if (!alg.isEmpty() && !data.isEmpty() && !m_uniqueIdentifier.isEmpty()) {
            if (alg == QLatin1String("idpf")) {
                QString compactId;
                for (QChar ch : m_uniqueIdentifier) {
                    if (!ch.isSpace())
                        compactId.append(ch);
                }
                const QByteArray key = QCryptographicHash::hash(compactId.toUtf8(), QCryptographicHash::Sha1);
                if (!key.isEmpty()) {
                    const int limit = std::min<int>(1040, data.size());
                    for (int i = 0; i < limit; ++i)
                        data[i] = static_cast<char>(static_cast<unsigned char>(data[i])
                                                    ^ static_cast<unsigned char>(key[i % key.size()]));
                }
            } else if (alg == QLatin1String("adobe")) {
                QString hex = m_uniqueIdentifier;
                hex.remove(QStringLiteral("urn:uuid:"), Qt::CaseInsensitive);
                QString cleanHex;
                for (QChar ch : hex) {
                    if (ch.isDigit() || (ch.toLower() >= 'a' && ch.toLower() <= 'f'))
                        cleanHex.append(ch);
                }
                const QByteArray key = QByteArray::fromHex(cleanHex.toLatin1());
                if (!key.isEmpty()) {
                    const int limit = std::min<int>(1024, data.size());
                    for (int i = 0; i < limit; ++i)
                        data[i] = static_cast<char>(static_cast<unsigned char>(data[i])
                                                    ^ static_cast<unsigned char>(key[i % key.size()]));
                }
            }
        }
        return data;
    }
    return {};
}

QString Book::footnoteHtml(const QString &id) const {
    return m_footnotes.value(id);
}

QString Book::extractFootnoteFromSection(int sectionIndex, const QString &elementId) const {
    if (elementId.isEmpty() || sectionIndex < 0 || sectionIndex >= m_sections.size())
        return {};
    const QString html = sectionHtml(sectionIndex);
    if (html.isEmpty())
        return {};

    const QByteArray utf8 = html.toUtf8();
    pugi::xml_document doc;
    if (doc.load_buffer(utf8.constData(), utf8.size())) {
        const std::string target = elementId.toStdString();
        for (const pugi::xpath_node &xn : doc.select_nodes("//*[@id]")) {
            const pugi::xml_node n = xn.node();
            if (target == n.attribute("id").value()) {
                const QString txt = collectNodeText(n);
                if (!txt.isEmpty())
                    return txt;
            }
        }
    }

    const QRegularExpression openRe(
        QStringLiteral("<([A-Za-z][A-Za-z0-9]*)\\b[^>]*\\bid\\s*=\\s*['\"]%1['\"][^>]*>")
            .arg(QRegularExpression::escape(elementId)),
        QRegularExpression::CaseInsensitiveOption);
    const auto m = openRe.match(html);
    if (!m.hasMatch())
        return {};
    const QString tag = m.captured(1);
    const QRegularExpression closeRe(QStringLiteral("</%1\\s*>").arg(QRegularExpression::escape(tag)),
                                     QRegularExpression::CaseInsensitiveOption);
    const auto cm = closeRe.match(html, m.capturedEnd());
    if (!cm.hasMatch())
        return {};
    return stripHtmlToPlainText(html.mid(m.capturedEnd(), cm.capturedStart() - m.capturedEnd())).simplified();
}

int Book::resolveHrefToSection(const QString &href, QString *fragmentOut) const {
    if (href.isEmpty())
        return -1;
    const QString frag = href.contains('#') ? href.section('#', 1) : QString();
    if (fragmentOut)
        *fragmentOut = frag;
    const QString path = cleanPath(decodeHrefPath(href));
    if (m_hrefToSection.contains(path))
        return m_hrefToSection.value(path);
    if (m_hrefToSection.contains(path.toLower()))
        return m_hrefToSection.value(path.toLower());
    return -1;
}

double Book::sectionStartFraction(int index) const {
    if (index < 0 || index >= m_sectionStarts.size())
        return 0.0;
    return m_sectionStarts[index];
}

double Book::sectionWeight(int index) const {
    if (index < 0 || index >= m_sectionWeights.size())
        return 0.0;
    return m_sectionWeights[index];
}

int Book::sectionForFraction(double fraction, double *localFractionOut) const {
    const double clamped = std::clamp(fraction, 0.0, 1.0);
    int best = firstLinearSection();
    if (best < 0)
        return -1;
    for (int i = 0; i < m_sections.size(); ++i) {
        if (!m_sections[i].linear)
            continue;
        if (m_sectionStarts[i] <= clamped)
            best = i;
        else
            break;
    }
    if (localFractionOut) {
        const double w = m_sectionWeights[best];
        *localFractionOut = w > 1e-9 ? std::clamp((clamped - m_sectionStarts[best]) / w, 0.0, 1.0) : 0.0;
    }
    return best;
}
