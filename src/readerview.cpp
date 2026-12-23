#include "readerview.h"

#include <QColor>
#include <QCursor>
#include <QDateTime>
#include <QDesktopServices>
#include <QEasingCurve>
#include <QFontDatabase>
#include <QFontInfo>
#include <QFontMetricsF>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPolygonF>
#include <QRadialGradient>
#include <QRegularExpression>
#include <QResizeEvent>
#include <QSvgRenderer>
#include <QUrl>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
#include <litehtml.h>
#include <pugixml.hpp>
#ifdef __GLIBC__
#include <malloc.h>
#endif
#ifdef OMAREAD_HAS_WOFF2
#include <woff2/decode.h>
#endif

#include "backend.h"
#include "book.h"
#include "theme.h"

namespace {

constexpr const char *COVER_TOKEN = "omaread:cover";

QColor highlightQColor(const QString &colorId) {
    if (colorId == QStringLiteral("green"))
        return QColor(QStringLiteral("#4caf7d"));
    if (colorId == QStringLiteral("blue"))
        return QColor(QStringLiteral("#5b9bd5"));
    if (colorId == QStringLiteral("pink"))
        return QColor(QStringLiteral("#e06c9f"));
    return QColor(QStringLiteral("#f5c542"));
}

QColor fromWebColor(const litehtml::web_color &c) {
    return QColor(c.red, c.green, c.blue, c.alpha);
}

double relativeLuminance(const QColor &c) {
    auto lin = [](double v) {
        return v <= 0.03928 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4);
    };
    return 0.2126 * lin(c.redF()) + 0.7152 * lin(c.greenF()) + 0.0722 * lin(c.blueF());
}

double contrastRatio(const QColor &a, const QColor &b) {
    const double la = relativeLuminance(a);
    const double lb = relativeLuminance(b);
    const double hi = std::max(la, lb);
    const double lo = std::min(la, lb);
    return (hi + 0.05) / (lo + 0.05);
}

QColor adaptTextColor(const QColor &author, const QColor &bg, const QColor &fg) {
    if (author.alpha() == 0)
        return author;
    if (contrastRatio(author, bg) >= 4.5)
        return author;
    if (author.hslSaturationF() < 0.14) {
        QColor out = fg;
        out.setAlpha(author.alpha());
        return out;
    }
    const bool bgDark = relativeLuminance(bg) < 0.25;
    float h = 0.0f, s = 0.0f, l = 0.0f, a = 1.0f;
    author.getHslF(&h, &s, &l, &a);
    float lo = bgDark ? std::max(0.0f, l) : 0.0f;
    float hi = bgDark ? 1.0f : std::min(1.0f, l);
    QColor best = fg;
    for (int i = 0; i < 12; ++i) {
        const float mid = (lo + hi) * 0.5f;
        QColor cand;
        cand.setHslF(h < 0.0f ? 0.0f : h, std::clamp(s, 0.2f, 0.9f), mid, a);
        if (contrastRatio(cand, bg) >= 4.5) {
            best = cand;
            if (bgDark)
                hi = mid;
            else
                lo = mid;
        } else {
            if (bgDark)
                lo = mid;
            else
                hi = mid;
        }
    }
    best.setAlpha(author.alpha());
    return best;
}

QColor adaptFillColor(const QColor &author, const QColor &bg, bool lightTheme) {
    if (author.alpha() == 0)
        return Qt::transparent;
    float h = 0.0f, s = 0.0f, l = 0.0f, a = 1.0f;
    author.getHslF(&h, &s, &l, &a);
    if (s < 0.12f) {
        if (!lightTheme) {
            if (l >= 0.95f || l <= 0.06f)
                return Qt::transparent;
            if (l > 0.72f)
                return QColor(255, 255, 255, 18);
            QColor out = author;
            out.setAlphaF(std::min<double>(a, 0.22));
            return out;
        }
        if (l >= 0.96f || l <= 0.08f)
            return Qt::transparent;
        QColor out = author;
        out.setAlphaF(std::min<double>(a, 0.28));
        return out;
    }
    QColor tinted;
    const float targetL = lightTheme ? std::clamp(l, 0.78f, 0.93f) : std::clamp(l, 0.40f, 0.62f);
    tinted.setHslF(h < 0.0f ? 0.0f : h, std::clamp(s, 0.25f, 0.75f), targetL, lightTheme ? 0.28f : 0.16f);
    if (contrastRatio(tinted, bg) < 1.05)
        tinted.setAlphaF(lightTheme ? 0.34 : 0.22);
    return tinted;
}

QColor adaptBorderColor(const QColor &author, const QColor &bg, const QColor &fg) {
    if (author.alpha() == 0)
        return author;
    if (contrastRatio(author, bg) >= 2.2)
        return author;
    if (author.hslSaturationF() < 0.14) {
        QColor out = fg;
        out.setAlphaF(0.45);
        return out;
    }
    return adaptTextColor(author, bg, fg);
}

QByteArray decodeWoff2IfNeeded(const QByteArray &data) {
    if (data.size() < 4 || data.left(4) != "wOF2")
        return data;
#ifdef OMAREAD_HAS_WOFF2
    const size_t outSize = woff2::ComputeWOFF2FinalSize(
        reinterpret_cast<const uint8_t *>(data.constData()), static_cast<size_t>(data.size()));
    if (outSize == 0 || outSize > 32u * 1024u * 1024u)
        return {};
    std::string out(outSize, '\0');
    woff2::WOFF2StringOut sink(&out);
    if (!woff2::ConvertWOFF2ToTTF(reinterpret_cast<const uint8_t *>(data.constData()),
                                  static_cast<size_t>(data.size()), &sink))
        return {};
    return QByteArray(out.data(), static_cast<qsizetype>(sink.Size()));
#else
    return {};
#endif
}

bool isCjkCodepoint(char32_t cp) {
    return (cp >= 0x3040 && cp <= 0x30FF)
        || (cp >= 0x3400 && cp <= 0x4DBF)
        || (cp >= 0x4E00 && cp <= 0x9FFF)
        || (cp >= 0xAC00 && cp <= 0xD7AF)
        || (cp >= 0xF900 && cp <= 0xFAFF)
        || (cp >= 0xFF00 && cp <= 0xFFEF)
        || (cp >= 0x20000 && cp <= 0x2A6DF);
}

bool isKinsokuNoStart(char32_t cp) {
    switch (cp) {
    case 0x3001: case 0x3002: case 0x3009: case 0x300B: case 0x300D:
    case 0x300F: case 0x3011: case 0x3015: case 0x3041: case 0x3043:
    case 0x3045: case 0x3047: case 0x3049: case 0x3063: case 0x3083:
    case 0x3085: case 0x3087: case 0x30A1: case 0x30A3: case 0x30A5:
    case 0x30A7: case 0x30A9: case 0x30C3: case 0x30E3: case 0x30E5:
    case 0x30E7: case 0x30FC: case 0xFF01: case 0xFF09: case 0xFF0C:
    case 0xFF0E: case 0xFF1A: case 0xFF1B: case 0xFF1F: case 0xFF3D:
    case 0xFF5D:
        return true;
    default:
        return false;
    }
}

QSizeF parseViewportMeta(const QString &html) {
    static const QRegularExpression metaRe(
        QStringLiteral("<meta\\b[^>]*name\\s*=\\s*['\"]viewport['\"][^>]*content\\s*=\\s*['\"]([^'\"]+)['\"]|"
                       "<meta\\b[^>]*content\\s*=\\s*['\"]([^'\"]+)['\"][^>]*name\\s*=\\s*['\"]viewport['\"]"),
        QRegularExpression::CaseInsensitiveOption);
    const auto m = metaRe.match(html);
    if (!m.hasMatch())
        return QSizeF(600.0, 900.0);
    const QString content = m.captured(1).isEmpty() ? m.captured(2) : m.captured(1);
    double w = 0.0;
    double h = 0.0;
    static const QRegularExpression wRe(QStringLiteral("\\bwidth\\s*=\\s*([0-9]+(?:\\.[0-9]+)?)"),
                                        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression hRe(QStringLiteral("\\bheight\\s*=\\s*([0-9]+(?:\\.[0-9]+)?)"),
                                        QRegularExpression::CaseInsensitiveOption);
    if (const auto wm = wRe.match(content); wm.hasMatch())
        w = wm.captured(1).toDouble();
    if (const auto hm = hRe.match(content); hm.hasMatch())
        h = hm.captured(1).toDouble();
    if (w >= 64.0 && h >= 64.0)
        return QSizeF(w, h);
    return QSizeF(600.0, 900.0);
}

QByteArray resolveSvgExternalImages(const QByteArray &svgData, const std::shared_ptr<Book> &book,
                                    const QString &baseDir, QByteArray *unwrappedRasterOut) {
    if (!book || svgData.isEmpty())
        return svgData;
    const QString text = QString::fromUtf8(svgData);
    static const QRegularExpression imgTagRe(
        QStringLiteral("<(?:[A-Za-z0-9_-]+:)?image\\b([^>]*)(?:xlink:href|href)\\s*=\\s*['\"]([^'\"]+)['\"]([^>]*)>"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression vectorElRe(
        QStringLiteral("<(?:path|rect|circle|ellipse|polygon|polyline|line|text)\\b"),
        QRegularExpression::CaseInsensitiveOption);
    const auto firstMatch = imgTagRe.match(text);
    if (!firstMatch.hasMatch())
        return svgData;

    auto readRef = [&](const QString &href) -> QByteArray {
        if (href.startsWith("data:"))
            return {};
        if (href.startsWith("mobi-res:") || href.startsWith("mobi-flow:") || href.startsWith("fb2-bin:"))
            return book->readResource(href);
        return book->readResource(Book::resolveRelativePath(baseDir, href));
    };

    if (!vectorElRe.match(text).hasMatch()) {
        const QByteArray raster = readRef(firstMatch.captured(2));
        if (!raster.isEmpty()) {
            if (unwrappedRasterOut)
                *unwrappedRasterOut = raster;
            return {};
        }
    }

    QString out;
    qsizetype last = 0;
    for (auto it = imgTagRe.globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        out += text.mid(last, m.capturedStart() - last);
        const QString href = m.captured(2);
        const QByteArray res = readRef(href);
        if (!res.isEmpty()) {
            const QString mime = res.startsWith("\x89PNG") ? QStringLiteral("image/png")
                               : res.startsWith("\xFF\xD8\xFF") ? QStringLiteral("image/jpeg")
                               : res.startsWith("GIF8") ? QStringLiteral("image/gif")
                               : QStringLiteral("application/octet-stream");
            out += QStringLiteral("<image%1xlink:href=\"data:%2;base64,%3\"%4>")
                       .arg(m.captured(1), mime, QString::fromLatin1(res.toBase64()), m.captured(3));
        } else {
            out += m.captured(0);
        }
        last = m.capturedEnd();
    }
    if (last > 0) {
        out += text.mid(last);
        return out.toUtf8();
    }
    return svgData;
}

QString normalizeCssForHtml5(QString css) {
    static const QRegularExpression epubAttrRe(QStringLiteral("epub(?:\\\\:|\\|)type\\b"),
                                               QRegularExpression::CaseInsensitiveOption);
    css.replace(epubAttrRe, QStringLiteral("data-epub-type"));
    return css;
}

QImage decodeImageData(const QByteArray &data, int maxW, int maxH, bool allowUpscale = false,
                       const std::shared_ptr<Book> &book = nullptr, const QString &baseDir = QString()) {
    if (data.isEmpty())
        return {};
    const QByteArray head = data.left(256).trimmed();
    if (head.contains("<svg")) {
        QByteArray unwrapped;
        const QByteArray resolvedSvg = resolveSvgExternalImages(data, book, baseDir, &unwrapped);
        if (!unwrapped.isEmpty())
            return decodeImageData(unwrapped, maxW, maxH, allowUpscale, book, baseDir);
        QSvgRenderer svg(resolvedSvg);
        if (!svg.isValid())
            return {};
        QSize sz = svg.defaultSize();
        if (sz.isEmpty())
            sz = QSize(maxW, maxH);
        else if (maxW > 0 && maxH > 0 && (allowUpscale || sz.width() > maxW || sz.height() > maxH))
            sz.scale(maxW, maxH, Qt::KeepAspectRatio);
        const int dpr = allowUpscale ? 1 : 2;
        QImage img(std::max(1, sz.width() * dpr), std::max(1, sz.height() * dpr), QImage::Format_ARGB32_Premultiplied);
        img.setDevicePixelRatio(static_cast<double>(dpr));
        img.fill(Qt::transparent);
        QPainter p(&img);
        svg.render(&p, QRectF(0, 0, sz.width(), sz.height()));
        return img;
    }
    return QImage::fromData(data);
}

QFont::Weight mapCssWeight(int w) {
    if (w <= 150) return QFont::Thin;
    if (w <= 250) return QFont::ExtraLight;
    if (w <= 350) return QFont::Light;
    if (w <= 450) return QFont::Normal;
    if (w <= 550) return QFont::Medium;
    if (w <= 650) return QFont::DemiBold;
    if (w <= 750) return QFont::Bold;
    if (w <= 850) return QFont::ExtraBold;
    return QFont::Black;
}

bool isMonospaceCssFamily(const std::string &family) {
    const QString lower = QString::fromStdString(family).toLower();
    return lower.contains("mono") || lower.contains("courier") || lower.contains("consolas")
        || lower.contains("menlo") || lower.contains("fira code");
}

QVector<QRectF> mergeLineRects(QVector<QRectF> rects) {
    if (rects.size() <= 1)
        return rects;
    std::sort(rects.begin(), rects.end(), [](const QRectF &a, const QRectF &b) {
        if (std::abs(a.top() - b.top()) > 3.0)
            return a.top() < b.top();
        return a.left() < b.left();
    });
    QVector<QRectF> merged;
    merged.reserve(rects.size());
    for (const QRectF &r : rects) {
        if (!merged.isEmpty()) {
            QRectF &prev = merged.last();
            if (std::abs(prev.top() - r.top()) <= 3.0
                && std::abs(prev.bottom() - r.bottom()) <= 3.0) {
                prev = prev.united(r);
                continue;
            }
        }
        merged.append(r);
    }
    return merged;
}

QString mathEscape(const QString &s) {
    QString out;
    out.reserve(s.size());
    for (QChar ch : s) {
        if (ch == '&') out += QStringLiteral("&amp;");
        else if (ch == '<') out += QStringLiteral("&lt;");
        else if (ch == '>') out += QStringLiteral("&gt;");
        else out += ch;
    }
    return out;
}

QString mathLocalTag(const char *raw) {
    if (!raw)
        return {};
    const char *colon = std::strchr(raw, ':');
    return QString::fromUtf8(colon ? (colon + 1) : raw).toLower();
}

QVector<pugi::xml_node> mathElementChildren(const pugi::xml_node &node) {
    QVector<pugi::xml_node> list;
    for (pugi::xml_node ch = node.first_child(); ch; ch = ch.next_sibling()) {
        if (ch.type() == pugi::node_element)
            list.append(ch);
    }
    return list;
}

QString collectMathPlainText(const pugi::xml_node &node) {
    QString out;
    for (pugi::xml_node ch = node.first_child(); ch; ch = ch.next_sibling()) {
        if (ch.type() == pugi::node_pcdata || ch.type() == pugi::node_cdata)
            out += QString::fromUtf8(ch.value());
        else if (ch.type() == pugi::node_element)
            out += collectMathPlainText(ch);
    }
    return out.simplified();
}

bool isSpacedMathOp(const QString &op) {
    if (op.isEmpty())
        return false;
    static const QSet<QString> spaced = {
        QStringLiteral("="), QStringLiteral("+"), QStringLiteral("-"), QStringLiteral("−"),
        QStringLiteral("±"), QStringLiteral("∓"), QStringLiteral("×"), QStringLiteral("·"),
        QStringLiteral("÷"), QStringLiteral("→"), QStringLiteral("←"), QStringLiteral("↔"),
        QStringLiteral("⇒"), QStringLiteral("⇐"), QStringLiteral("⇔"), QStringLiteral("↦"),
        QStringLiteral("∈"), QStringLiteral("∉"), QStringLiteral("⊂"), QStringLiteral("⊆"),
        QStringLiteral("⊃"), QStringLiteral("⊇"), QStringLiteral("∪"), QStringLiteral("∩"),
        QStringLiteral("≤"), QStringLiteral("≥"), QStringLiteral("≠"), QStringLiteral("≈"),
        QStringLiteral("≡"), QStringLiteral("∼"), QStringLiteral("<"), QStringLiteral(">"),
        QStringLiteral("⊥"), QStringLiteral("∥"), QStringLiteral("⊕"), QStringLiteral("⊗"),
    };
    return spaced.contains(op);
}

void convertMathNodeToHtml(const pugi::xml_node &node, QString &out) {
    if (node.type() != pugi::node_element)
        return;
    const QString tag = mathLocalTag(node.name());
    if (tag == "annotation" || tag == "annotation-xml")
        return;
    if (tag == "mn") {
        out += mathEscape(collectMathPlainText(node));
        return;
    }
    if (tag == "mi") {
        const QString t = collectMathPlainText(node);
        if (t.size() == 1 && t.front().isLetter())
            out += QStringLiteral("<i>%1</i>").arg(mathEscape(t));
        else
            out += mathEscape(t);
        return;
    }
    if (tag == "mo") {
        const QString t = collectMathPlainText(node);
        if (isSpacedMathOp(t))
            out += QStringLiteral("\u2009%1\u2009").arg(mathEscape(t));
        else if (t == "," || t == ";" || t == ":")
            out += mathEscape(t) + QChar(0x2009);
        else
            out += mathEscape(t);
        return;
    }
    if (tag == "mtext" || tag == "ms") {
        out += mathEscape(collectMathPlainText(node));
        return;
    }
    if (tag == "mspace") {
        const QString w = QString::fromUtf8(node.attribute("width").value()).trimmed();
        if (!w.isEmpty() && !w.startsWith("0"))
            out += QStringLiteral("&nbsp;");
        return;
    }

    const QVector<pugi::xml_node> kids = mathElementChildren(node);
    if (tag == "msup" && kids.size() >= 2) {
        convertMathNodeToHtml(kids[0], out);
        out += QStringLiteral("<sup>");
        convertMathNodeToHtml(kids[1], out);
        out += QStringLiteral("</sup>");
        return;
    }
    if (tag == "msub" && kids.size() >= 2) {
        convertMathNodeToHtml(kids[0], out);
        out += QStringLiteral("<sub>");
        convertMathNodeToHtml(kids[1], out);
        out += QStringLiteral("</sub>");
        return;
    }
    if (tag == "msubsup" && kids.size() >= 3) {
        convertMathNodeToHtml(kids[0], out);
        out += QStringLiteral("<sub>");
        convertMathNodeToHtml(kids[1], out);
        out += QStringLiteral("</sub><sup>");
        convertMathNodeToHtml(kids[2], out);
        out += QStringLiteral("</sup>");
        return;
    }
    if (tag == "mfrac" && kids.size() >= 2) {
        out += QStringLiteral("<span class=\"om-frac\"><span class=\"om-frow\"><span class=\"om-num\">");
        convertMathNodeToHtml(kids[0], out);
        out += QStringLiteral("</span></span><span class=\"om-frow\"><span class=\"om-den\">");
        convertMathNodeToHtml(kids[1], out);
        out += QStringLiteral("</span></span></span>");
        return;
    }
    if (tag == "msqrt") {
        out += QStringLiteral("√<span class=\"om-sqrt\">");
        for (const auto &k : kids)
            convertMathNodeToHtml(k, out);
        out += QStringLiteral("</span>");
        return;
    }
    if (tag == "mroot" && kids.size() >= 2) {
        out += QStringLiteral("<sup>");
        convertMathNodeToHtml(kids[1], out);
        out += QStringLiteral("</sup>√<span class=\"om-sqrt\">");
        convertMathNodeToHtml(kids[0], out);
        out += QStringLiteral("</span>");
        return;
    }
    if (tag == "mover" && kids.size() >= 2) {
        const QString overTxt = collectMathPlainText(kids[1]);
        if (overTxt == "¯" || overTxt == "‾" || overTxt == "_" || overTxt == "—" || overTxt == "−") {
            out += QStringLiteral("<span class=\"om-over\">");
            convertMathNodeToHtml(kids[0], out);
            out += QStringLiteral("</span>");
        } else {
            convertMathNodeToHtml(kids[0], out);
            out += QStringLiteral("<sup>");
            convertMathNodeToHtml(kids[1], out);
            out += QStringLiteral("</sup>");
        }
        return;
    }
    if (tag == "munder" && kids.size() >= 2) {
        convertMathNodeToHtml(kids[0], out);
        out += QStringLiteral("<sub>");
        convertMathNodeToHtml(kids[1], out);
        out += QStringLiteral("</sub>");
        return;
    }
    if (tag == "munderover" && kids.size() >= 3) {
        convertMathNodeToHtml(kids[0], out);
        out += QStringLiteral("<sub>");
        convertMathNodeToHtml(kids[1], out);
        out += QStringLiteral("</sub><sup>");
        convertMathNodeToHtml(kids[2], out);
        out += QStringLiteral("</sup>");
        return;
    }
    if (tag == "mfenced") {
        const QString open = node.attribute("open") ? QString::fromUtf8(node.attribute("open").value()) : QStringLiteral("(");
        const QString close = node.attribute("close") ? QString::fromUtf8(node.attribute("close").value()) : QStringLiteral(")");
        const QString seps = node.attribute("separators") ? QString::fromUtf8(node.attribute("separators").value()) : QStringLiteral(",");
        pugi::xml_node innerTable;
        if (kids.size() == 1) {
            const QString ktag = mathLocalTag(kids[0].name());
            if (ktag == "mtable") {
                innerTable = kids[0];
            } else if (ktag == "mrow") {
                const auto grand = mathElementChildren(kids[0]);
                if (grand.size() == 1 && mathLocalTag(grand[0].name()) == "mtable")
                    innerTable = grand[0];
            }
        }
        if (innerTable) {
            QString cls = QStringLiteral("om-mat-bracket");
            if (open == "(" || close == ")")
                cls = QStringLiteral("om-mat-paren");
            else if (open == "|" || close == "|")
                cls = QStringLiteral("om-mat-bar");
            out += QStringLiteral("<span class=\"om-matrix %1\">").arg(cls);
            convertMathNodeToHtml(innerTable, out);
            out += QStringLiteral("</span>");
            return;
        }
        out += mathEscape(open);
        for (int i = 0; i < kids.size(); ++i) {
            if (i > 0 && !seps.isEmpty()) {
                const QChar sep = seps[std::min<int>(i - 1, seps.size() - 1)];
                out += mathEscape(QString(sep)) + QLatin1Char(' ');
            }
            convertMathNodeToHtml(kids[i], out);
        }
        out += mathEscape(close);
        return;
    }
    if (tag == "mtable") {
        out += QStringLiteral("<span class=\"om-mtable\">");
        for (const auto &row : kids) {
            if (mathLocalTag(row.name()) != "mtr" && mathLocalTag(row.name()) != "mlabeledtr")
                continue;
            out += QStringLiteral("<span class=\"om-mtr\">");
            for (const auto &cell : mathElementChildren(row)) {
                const QString align = QString::fromUtf8(cell.attribute("columnalign").value()).toLower();
                const QString cellPlain = collectMathPlainText(cell);
                const QString clsAttr = cellPlain.size() <= 28
                    ? QStringLiteral(" class=\"om-mtd om-mcell-nw\"")
                    : QStringLiteral(" class=\"om-mtd\"");
                const QString styleAttr = (align == "right" || align == "center" || align == "left")
                    ? QStringLiteral(" style=\"text-align:%1;\"").arg(align) : QString();
                out += QStringLiteral("<span%1%2>").arg(clsAttr, styleAttr);
                for (const auto &ck : mathElementChildren(cell))
                    convertMathNodeToHtml(ck, out);
                out += QStringLiteral("</span>");
            }
            out += QStringLiteral("</span>");
        }
        out += QStringLiteral("</span>");
        return;
    }

    for (const auto &k : kids)
        convertMathNodeToHtml(k, out);
}

QString convertMathMlBlocks(const QString &html) {
    if (!html.contains(QStringLiteral("<math"), Qt::CaseInsensitive))
        return html;
    QString out;
    out.reserve(html.size() / 2 + 1024);
    qsizetype pos = 0;
    const qsizetype n = html.size();
    while (pos < n) {
        const qsizetype start = html.indexOf(QStringLiteral("<math"), pos, Qt::CaseInsensitive);
        if (start < 0) {
            out += QStringView(html).mid(pos);
            break;
        }
        if (start + 5 < n && (html[start + 5].isLetterOrNumber() || html[start + 5] == '-')) {
            out += QStringView(html).mid(pos, start + 5 - pos);
            pos = start + 5;
            continue;
        }
        const qsizetype endTag = html.indexOf(QStringLiteral("</math>"), start, Qt::CaseInsensitive);
        if (endTag < 0) {
            out += QStringView(html).mid(pos);
            break;
        }
        out += QStringView(html).mid(pos, start - pos);
        const qsizetype blockEnd = endTag + 7;
        const QByteArray blockUtf8 = html.mid(start, blockEnd - start).toUtf8();
        pugi::xml_document doc;
        if (doc.load_buffer(blockUtf8.constData(), blockUtf8.size())) {
            const pugi::xml_node root = doc.document_element();
            const QString disp = QString::fromUtf8(root.attribute("display").value()).toLower();
            const auto kids = mathElementChildren(root);
            const bool hasOuterTable = kids.size() == 1 && mathLocalTag(kids[0].name()) == "mtable";
            const bool isBlock = (disp == "block") || hasOuterTable;
            QString rendered;
            convertMathNodeToHtml(root, rendered);
            if (isBlock)
                out += QStringLiteral("<div class=\"om-math-block\">%1</div>").arg(rendered);
            else
                out += QStringLiteral("<span class=\"om-math\">%1</span>").arg(rendered);
        } else {
            out += QStringView(html).mid(start, blockEnd - start);
        }
        pos = blockEnd;
    }
    return out;
}

QString convertRubyBlocks(const QString &html) {
    if (!html.contains(QStringLiteral("<ruby"), Qt::CaseInsensitive))
        return html;
    QString out;
    out.reserve(html.size() + 1024);
    qsizetype pos = 0;
    const qsizetype n = html.size();
    while (pos < n) {
        const qsizetype start = html.indexOf(QStringLiteral("<ruby"), pos, Qt::CaseInsensitive);
        if (start < 0) {
            out += QStringView(html).mid(pos);
            break;
        }
        if (start + 5 < n && (html[start + 5].isLetterOrNumber() || html[start + 5] == '-')) {
            out += QStringView(html).mid(pos, start + 5 - pos);
            pos = start + 5;
            continue;
        }
        const qsizetype endTag = html.indexOf(QStringLiteral("</ruby>"), start, Qt::CaseInsensitive);
        if (endTag < 0) {
            out += QStringView(html).mid(pos);
            break;
        }
        out += QStringView(html).mid(pos, start - pos);
        const qsizetype blockEnd = endTag + 7;
        const QByteArray blockUtf8 = html.mid(start, blockEnd - start).toUtf8();
        pugi::xml_document doc;
        if (doc.load_buffer(blockUtf8.constData(), blockUtf8.size())) {
            const pugi::xml_node root = doc.document_element();
            QVector<QPair<QString, QString>> pairs;
            QString pendingBase;
            auto serializeNode = [](const pugi::xml_node &nd) {
                QString s;
                for (pugi::xml_node c = nd.first_child(); c; c = c.next_sibling()) {
                    if (c.type() == pugi::node_pcdata || c.type() == pugi::node_cdata)
                        s += mathEscape(QString::fromUtf8(c.value()));
                    else if (c.type() == pugi::node_element)
                        s += mathEscape(collectMathPlainText(c));
                }
                return s;
            };
            for (pugi::xml_node ch = root.first_child(); ch; ch = ch.next_sibling()) {
                if (ch.type() == pugi::node_pcdata || ch.type() == pugi::node_cdata) {
                    const QString txt = QString::fromUtf8(ch.value());
                    if (!txt.trimmed().isEmpty())
                        pendingBase += mathEscape(txt);
                } else if (ch.type() == pugi::node_element) {
                    const QString tag = mathLocalTag(ch.name());
                    if (tag == "rp") {
                        continue;
                    } else if (tag == "rt") {
                        const QString rt = serializeNode(ch).trimmed();
                        if (!pendingBase.isEmpty() || !rt.isEmpty()) {
                            pairs.append({pendingBase, rt});
                            pendingBase.clear();
                        }
                    } else if (tag == "rb") {
                        pendingBase += serializeNode(ch);
                    } else {
                        pendingBase += serializeNode(ch);
                    }
                }
            }
            if (!pendingBase.isEmpty())
                pairs.append({pendingBase, QString()});
            if (!pairs.isEmpty()) {
                for (const auto &[rb, rt] : pairs) {
                    if (rt.isEmpty()) {
                        out += rb;
                    } else {
                        out += QStringLiteral(
                            "<span class=\"om-ruby\"><span class=\"om-rrow\"><span class=\"om-rt\">%1</span></span>"
                            "<span class=\"om-rrow\"><span class=\"om-rb\">%2</span></span></span>")
                            .arg(rt, rb);
                    }
                }
            } else {
                out += QStringView(html).mid(start, blockEnd - start);
            }
        } else {
            out += QStringView(html).mid(start, blockEnd - start);
        }
        pos = blockEnd;
    }
    return out;
}

QString normalizeXhtmlForHtml5(QString html) {
    if (html.startsWith(QStringLiteral("<?xml"), Qt::CaseInsensitive)
        || html.contains(QStringLiteral("<?xml"), Qt::CaseInsensitive)) {
        const qsizetype s = html.indexOf(QStringLiteral("<?xml"), 0, Qt::CaseInsensitive);
        if (s >= 0) {
            const qsizetype e = html.indexOf(QStringLiteral("?>"), s);
            if (e >= 0)
                html.remove(s, e + 2 - s);
        }
    }

    html = convertMathMlBlocks(html);
    html = convertRubyBlocks(html);

    if (html.contains(QStringLiteral("alternate stylesheet"), Qt::CaseInsensitive)
        && html.contains(QStringLiteral("horizontal"), Qt::CaseInsensitive)
        && html.contains(QStringLiteral("vertical"), Qt::CaseInsensitive)) {
        static const QRegularExpression linkTagRe(QStringLiteral("<link\\b[^>]*>"),
                                                  QRegularExpression::CaseInsensitiveOption);
        static const QRegularExpression altRelRe(QStringLiteral("rel\\s*=\\s*(['\"])alternate\\s+stylesheet\\1"),
                                                 QRegularExpression::CaseInsensitiveOption);
        static const QRegularExpression stdRelRe(QStringLiteral("rel\\s*=\\s*(['\"])stylesheet\\1"),
                                                 QRegularExpression::CaseInsensitiveOption);
        bool hasAltHoriz = false;
        bool hasStdVert = false;
        for (auto it = linkTagRe.globalMatch(html); it.hasNext();) {
            const QString tag = it.next().captured(0);
            if (altRelRe.match(tag).hasMatch() && tag.contains(QStringLiteral("horizontal"), Qt::CaseInsensitive))
                hasAltHoriz = true;
            if (stdRelRe.match(tag).hasMatch() && tag.contains(QStringLiteral("vertical"), Qt::CaseInsensitive))
                hasStdVert = true;
        }
        if (hasAltHoriz && hasStdVert) {
            QString swapped;
            swapped.reserve(html.size());
            qsizetype last = 0;
            for (auto it = linkTagRe.globalMatch(html); it.hasNext();) {
                const auto m = it.next();
                swapped += QStringView(html).mid(last, m.capturedStart() - last);
                QString tag = m.captured(0);
                if (altRelRe.match(tag).hasMatch() && tag.contains(QStringLiteral("horizontal"), Qt::CaseInsensitive))
                    tag.replace(altRelRe, QStringLiteral("rel=\\1stylesheet\\1"));
                else if (stdRelRe.match(tag).hasMatch() && tag.contains(QStringLiteral("vertical"), Qt::CaseInsensitive))
                    tag.replace(stdRelRe, QStringLiteral("rel=\\1alternate stylesheet\\1"));
                swapped += tag;
                last = m.capturedEnd();
            }
            swapped += QStringView(html).mid(last);
            html = std::move(swapped);
        }
    }

    if (html.contains(QStringLiteral("<svg"), Qt::CaseInsensitive)) {
        static const QRegularExpression svgImageHrefRe(
            QStringLiteral("<(?:[A-Za-z0-9_-]+:)?image\\b[^>]*(?:xlink:href|href)\\s*=\\s*['\"]([^'\"]+)['\"][^>]*/?>"),
            QRegularExpression::CaseInsensitiveOption);
        QString replaced;
        replaced.reserve(html.size());
        qsizetype pos = 0;
        const qsizetype n = html.size();
        while (pos < n) {
            const qsizetype start = html.indexOf(QStringLiteral("<svg"), pos, Qt::CaseInsensitive);
            if (start < 0) {
                replaced += QStringView(html).mid(pos);
                break;
            }
            if (start + 4 < n && (html[start + 4].isLetterOrNumber() || html[start + 4] == '-')) {
                replaced += QStringView(html).mid(pos, start + 4 - pos);
                pos = start + 4;
                continue;
            }
            const qsizetype endTag = html.indexOf(QStringLiteral("</svg>"), start, Qt::CaseInsensitive);
            if (endTag < 0) {
                replaced += QStringView(html).mid(pos);
                break;
            }
            replaced += QStringView(html).mid(pos, start - pos);
            const QString block = html.mid(start, endTag + 6 - start);
            const auto imgMatch = svgImageHrefRe.match(block);
            if (imgMatch.hasMatch()) {
                replaced += QStringLiteral("<div style=\"text-align:center;\"><img src=\"%1\"/></div>")
                                .arg(imgMatch.captured(1));
            } else {
                QString svgDoc = block;
                if (!svgDoc.contains(QStringLiteral("xmlns="), Qt::CaseInsensitive))
                    svgDoc.replace(0, 4, QStringLiteral("<svg xmlns=\"http://www.w3.org/2000/svg\""));
                const QString b64 = QString::fromLatin1(svgDoc.toUtf8().toBase64());
                replaced += QStringLiteral("<div style=\"text-align:center;\"><img src=\"data:image/svg+xml;base64,%1\"/></div>")
                                .arg(b64);
            }
            pos = endTag + 6;
        }
        html = std::move(replaced);
    }

    static const QSet<QString> voidTags = {
        QStringLiteral("area"), QStringLiteral("base"), QStringLiteral("br"),
        QStringLiteral("col"), QStringLiteral("embed"), QStringLiteral("hr"),
        QStringLiteral("img"), QStringLiteral("input"), QStringLiteral("link"),
        QStringLiteral("meta"), QStringLiteral("param"), QStringLiteral("source"),
        QStringLiteral("track"), QStringLiteral("wbr"),
    };
    {
        QString expanded;
        expanded.reserve(html.size() + 256);
        const qsizetype n = html.size();
        qsizetype i = 0;
        qsizetype lastCopy = 0;
        while (i < n) {
            const qsizetype lt = html.indexOf(QLatin1Char('<'), i);
            if (lt < 0)
                break;
            if (lt + 1 >= n || !html[lt + 1].isLetter()) {
                i = lt + 1;
                continue;
            }
            qsizetype nameEnd = lt + 1;
            while (nameEnd < n && (html[nameEnd].isLetterOrNumber() || html[nameEnd] == ':' || html[nameEnd] == '-'))
                ++nameEnd;
            qsizetype j = nameEnd;
            QChar quote;
            while (j < n) {
                const QChar c = html[j];
                if (!quote.isNull()) {
                    if (c == quote)
                        quote = QChar();
                } else if (c == '"' || c == '\'') {
                    quote = c;
                } else if (c == '>') {
                    break;
                }
                ++j;
            }
            if (j >= n)
                break;
            const QString tagLower = html.mid(lt + 1, nameEnd - (lt + 1)).toLower();
            if (tagLower == "br") {
                expanded += QStringView(html).mid(lastCopy, lt - lastCopy);
                qsizetype nextPos = j + 1;
                while (nextPos < n && html[nextPos].isSpace())
                    ++nextPos;
                bool doubleBr = false;
                if (nextPos + 3 <= n && html[nextPos] == '<'
                    && html.mid(nextPos + 1, 2).compare(QStringLiteral("br"), Qt::CaseInsensitive) == 0) {
                    const qsizetype close2 = html.indexOf(QLatin1Char('>'), nextPos + 3);
                    if (close2 > 0 && close2 - nextPos <= 6) {
                        doubleBr = true;
                        j = close2;
                    }
                }
                expanded += doubleBr
                    ? QStringLiteral("<span class=\"om-br-gap\"></span>")
                    : QStringLiteral("<span class=\"om-br\"></span>");
                lastCopy = j + 1;
                i = j + 1;
                continue;
            }
            if (j > nameEnd && html[j - 1] == QLatin1Char('/') && !voidTags.contains(tagLower)) {
                const QString tag = html.mid(lt + 1, nameEnd - (lt + 1));
                expanded += QStringView(html).mid(lastCopy, lt - lastCopy);
                expanded += QLatin1Char('<');
                expanded += tag;
                expanded += QStringView(html).mid(nameEnd, (j - 1) - nameEnd);
                expanded += QStringLiteral("></");
                expanded += tag;
                expanded += QLatin1Char('>');
                lastCopy = j + 1;
            }
            i = j + 1;
        }
        if (lastCopy > 0) {
            expanded += QStringView(html).mid(lastCopy);
            html = std::move(expanded);
        }
    }

    if (html.contains(QStringLiteral("epub:type"), Qt::CaseInsensitive)) {
        static const QRegularExpression epubTypeRe(QStringLiteral("\\bepub:type\\s*="),
                                                   QRegularExpression::CaseInsensitiveOption);
        html.replace(epubTypeRe, QStringLiteral("data-epub-type="));
    }

    static const QSet<QString> blockTags = {
        QStringLiteral("html"), QStringLiteral("head"), QStringLiteral("body"),
        QStringLiteral("div"), QStringLiteral("p"), QStringLiteral("section"),
        QStringLiteral("article"), QStringLiteral("aside"), QStringLiteral("header"),
        QStringLiteral("footer"), QStringLiteral("nav"), QStringLiteral("main"),
        QStringLiteral("table"), QStringLiteral("thead"), QStringLiteral("tbody"),
        QStringLiteral("tfoot"), QStringLiteral("tr"), QStringLiteral("td"),
        QStringLiteral("th"), QStringLiteral("ul"), QStringLiteral("ol"),
        QStringLiteral("li"), QStringLiteral("dl"), QStringLiteral("dt"),
        QStringLiteral("dd"), QStringLiteral("blockquote"), QStringLiteral("figure"),
        QStringLiteral("figcaption"), QStringLiteral("hr"),
        QStringLiteral("h1"), QStringLiteral("h2"), QStringLiteral("h3"),
        QStringLiteral("h4"), QStringLiteral("h5"), QStringLiteral("h6"),
    };
    auto isAsciiWs = [](QChar c) {
        return c == ' ' || c == '\t' || c == '\r' || c == '\n';
    };
    {
        QString compact;
        compact.reserve(html.size());
        const qsizetype n = html.size();
        qsizetype i = 0;
        int preDepth = 0;
        QString lastTag;
        while (i < n) {
            if (html[i] == '<') {
                qsizetype j = i + 1;
                QChar quote;
                while (j < n) {
                    const QChar c = html[j];
                    if (!quote.isNull()) {
                        if (c == quote)
                            quote = QChar();
                    } else if (c == '"' || c == '\'') {
                        quote = c;
                    } else if (c == '>') {
                        break;
                    }
                    ++j;
                }
                const qsizetype end = (j < n) ? (j + 1) : n;
                const bool isClosing = (i + 1 < n && html[i + 1] == '/');
                qsizetype nameStart = i + (isClosing ? 2 : 1);
                qsizetype nameEnd = nameStart;
                while (nameEnd < end && (html[nameEnd].isLetterOrNumber() || html[nameEnd] == '-'))
                    ++nameEnd;
                const QString tname = html.mid(nameStart, nameEnd - nameStart).toLower();
                if (tname == "pre" || tname == "textarea" || tname == "style" || tname == "script") {
                    if (isClosing)
                        preDepth = std::max(0, preDepth - 1);
                    else if (end < 2 || html[end - 2] != '/')
                        ++preDepth;
                }
                compact += QStringView(html).mid(i, end - i);
                lastTag = tname;
                i = end;
            } else if (preDepth > 0) {
                const qsizetype nextLt = html.indexOf(QLatin1Char('<'), i);
                const qsizetype end = nextLt >= 0 ? nextLt : n;
                compact += QStringView(html).mid(i, end - i);
                i = end;
            } else if (isAsciiWs(html[i])) {
                const qsizetype wsStart = i;
                while (i < n && isAsciiWs(html[i]))
                    ++i;
                bool dropWs = false;
                if (wsStart > 0 && html[wsStart - 1] == '>' && i < n && html[i] == '<') {
                    if (blockTags.contains(lastTag)) {
                        dropWs = true;
                    } else {
                        const bool nextClosing = (i + 1 < n && html[i + 1] == '/');
                        qsizetype ns = i + (nextClosing ? 2 : 1);
                        qsizetype ne = ns;
                        while (ne < n && (html[ne].isLetterOrNumber() || html[ne] == '-'))
                            ++ne;
                        if (blockTags.contains(html.mid(ns, ne - ns).toLower()))
                            dropWs = true;
                    }
                }
                if (!dropWs)
                    compact.append(QLatin1Char(' '));
            } else {
                const qsizetype runStart = i;
                while (i < n && html[i] != '<' && !isAsciiWs(html[i]))
                    ++i;
                compact += QStringView(html).mid(runStart, i - runStart);
                lastTag.clear();
            }
        }
        html = std::move(compact);
    }
    return html;
}

}

class ReaderView::Container : public litehtml::document_container {
public:
    struct FontHandle {
        QFont font;
        QFontMetricsF metrics{QFont()};
        double ascent = 0.0;
        double underlinePos = 1.5;
        mutable QHash<QByteArray, litehtml::pixel_t> widthCache;
        int decorationLine = litehtml::text_decoration_line_none;
        litehtml::web_color decorationColor = litehtml::web_color::current_color;
    };

    std::shared_ptr<Book> book;
    QString baseDir;
    QString defaultFontFamily;
    QString monoFontFamily;
    int defaultFontSize = 19;
    int viewportWidth = 640;
    int viewportHeight = 640;
    bool indexing = false;
    QString *plainTextOut = nullptr;
    QVector<TextRun> *runsOut = nullptr;
    QVector<QRectF> *imageRectsOut = nullptr;
    QVector<BorderBand> *borderRectsOut = nullptr;
    QString singleImageSrc;
    QString singleImageBase;
    QString clickedUrl;
    bool clickedNoteRef = false;
    bool hoverLink = false;
    QColor themeBg = QColor("#121212");
    QColor themeFg = QColor("#e5e5e5");
    bool themeLight = false;
    QHash<QString, QImage> imageCache;
    QHash<QString, QString> embeddedFonts;
    QVector<int> loadedFontIds;
    QSet<QString> loadedFontPaths;
    QStringList breakBeforeSelectors;
    QStringList breakAfterSelectors;

    ~Container() override {
        clearEmbeddedFonts();
    }

    void clearImageCache() {
        imageCache.clear();
    }

    void clearPageBreakSelectors() {
        breakBeforeSelectors.clear();
        breakAfterSelectors.clear();
    }

    void collectPageBreakRulesFromCss(const QString &css) {
        if (css.isEmpty())
            return;
        static const QRegularExpression ruleRe(QStringLiteral("([^{}@]+)\\{([^}]*)\\}"));
        static const QRegularExpression beforeRe(
            QStringLiteral("(?:page-break-before\\s*:\\s*always|break-before\\s*:\\s*(?:page|always))"),
            QRegularExpression::CaseInsensitiveOption);
        static const QRegularExpression afterRe(
            QStringLiteral("(?:page-break-after\\s*:\\s*always|break-after\\s*:\\s*(?:page|always))"),
            QRegularExpression::CaseInsensitiveOption);
        for (auto it = ruleRe.globalMatch(css); it.hasNext();) {
            const auto m = it.next();
            const QString body = m.captured(2);
            const bool hasBefore = beforeRe.match(body).hasMatch();
            const bool hasAfter = afterRe.match(body).hasMatch();
            if (!hasBefore && !hasAfter)
                continue;
            const QStringList sels = m.captured(1).split(',', Qt::SkipEmptyParts);
            for (QString sel : sels) {
                sel = sel.trimmed();
                if (sel.isEmpty() || sel.contains(':'))
                    continue;
                if (hasBefore && !breakBeforeSelectors.contains(sel))
                    breakBeforeSelectors.append(sel);
                if (hasAfter && !breakAfterSelectors.contains(sel))
                    breakAfterSelectors.append(sel);
            }
        }
    }

    void clearEmbeddedFonts() {
        for (int id : loadedFontIds)
            QFontDatabase::removeApplicationFont(id);
        loadedFontIds.clear();
        embeddedFonts.clear();
        loadedFontPaths.clear();
    }

    void registerEmbeddedFontsFromCss(const QString &css, const QString &cssBaseDir) {
        if (!book || css.isEmpty())
            return;
        static const QRegularExpression ffRe(QStringLiteral("@font-face\\s*\\{([^}]*)\\}"),
                                             QRegularExpression::CaseInsensitiveOption);
        static const QRegularExpression famRe(QStringLiteral("font-family\\s*:\\s*['\"]?([^;'\"\\r\\n]+)['\"]?"),
                                              QRegularExpression::CaseInsensitiveOption);
        static const QRegularExpression urlRe(QStringLiteral("url\\s*\\(\\s*['\"]?([^'\"\\)]+)['\"]?\\s*\\)"),
                                              QRegularExpression::CaseInsensitiveOption);
        for (auto it = ffRe.globalMatch(css); it.hasNext();) {
            const QString block = it.next().captured(1);
            const auto fm = famRe.match(block);
            if (!fm.hasMatch())
                continue;
            const QString cssFamily = fm.captured(1).trimmed().toLower();
            if (cssFamily.isEmpty())
                continue;
            for (auto uit = urlRe.globalMatch(block); uit.hasNext();) {
                const QString rawUrl = uit.next().captured(1).trimmed();
                if (rawUrl.isEmpty() || rawUrl.startsWith("data:"))
                    continue;
                const QString resolved = Book::resolveRelativePath(cssBaseDir, rawUrl.section('#', 0, 0).section('?', 0, 0));
                if (resolved.isEmpty() || loadedFontPaths.contains(resolved))
                    continue;
                QByteArray fontData = book->readResource(resolved);
                if (fontData.isEmpty())
                    continue;
                fontData = decodeWoff2IfNeeded(fontData);
                if (fontData.isEmpty())
                    continue;
                const int id = QFontDatabase::addApplicationFontFromData(fontData);
                if (id >= 0) {
                    loadedFontIds.append(id);
                    loadedFontPaths.insert(resolved);
                    const QStringList fams = QFontDatabase::applicationFontFamilies(id);
                    if (!fams.isEmpty()) {
                        embeddedFonts.insert(cssFamily, fams.first());
                        break;
                    }
                }
            }
        }
    }

    litehtml::uint_ptr create_font(const litehtml::font_description &descr,
                                   const litehtml::document *,
                                   litehtml::font_metrics *fm) override {
        auto *handle = new FontHandle();
        QString family = defaultFontFamily;
        if (defaultFontFamily != QLatin1String("OpenDyslexic")) {
            QString matchedEmbedded;
            const QStringList requested = QString::fromStdString(descr.family).split(',', Qt::SkipEmptyParts);
            for (QString part : requested) {
                part = part.trimmed();
                if ((part.startsWith('"') && part.endsWith('"')) || (part.startsWith('\'') && part.endsWith('\'')))
                    part = part.mid(1, part.size() - 2).trimmed();
                const QString key = part.toLower();
                if (embeddedFonts.contains(key)) {
                    matchedEmbedded = embeddedFonts.value(key);
                    break;
                }
            }
            if (!matchedEmbedded.isEmpty())
                family = matchedEmbedded;
            else if (isMonospaceCssFamily(descr.family))
                family = monoFontFamily;
        }
        handle->font = QFont(family);
        const double px = descr.size > 0.0f ? static_cast<double>(descr.size) : static_cast<double>(defaultFontSize);
        handle->font.setPixelSize(std::max(8, static_cast<int>(std::round(px))));
        handle->font.setWeight(mapCssWeight(descr.weight));
        handle->font.setItalic(descr.style == litehtml::font_style_italic);
        handle->metrics = QFontMetricsF(handle->font);
        handle->ascent = handle->metrics.ascent();
        handle->underlinePos = std::max(1.5, handle->metrics.underlinePos());
        handle->decorationLine = descr.decoration_line;
        handle->decorationColor = descr.decoration_color;

        if (fm) {
            fm->font_size = static_cast<litehtml::pixel_t>(px);
            fm->ascent = static_cast<litehtml::pixel_t>(handle->ascent);
            fm->descent = static_cast<litehtml::pixel_t>(handle->metrics.descent());
            fm->height = static_cast<litehtml::pixel_t>(handle->metrics.height());
            fm->x_height = static_cast<litehtml::pixel_t>(handle->metrics.xHeight());
            fm->ch_width = static_cast<litehtml::pixel_t>(handle->metrics.horizontalAdvance(QChar('0')));
            fm->draw_spaces = true;
            fm->sub_shift = static_cast<litehtml::pixel_t>(px * 0.2);
            fm->super_shift = static_cast<litehtml::pixel_t>(px * 0.35);
        }
        return reinterpret_cast<litehtml::uint_ptr>(handle);
    }

    void delete_font(litehtml::uint_ptr hFont) override {
        delete reinterpret_cast<FontHandle *>(hFont);
    }

    litehtml::pixel_t text_width(const char *text, litehtml::uint_ptr hFont) override {
        if (!text || !*text || !hFont)
            return 0;
        const auto *handle = reinterpret_cast<const FontHandle *>(hFont);
        const QByteArray key(text);
        auto it = handle->widthCache.constFind(key);
        if (it != handle->widthCache.constEnd())
            return it.value();
        const litehtml::pixel_t w = static_cast<litehtml::pixel_t>(
            handle->metrics.horizontalAdvance(QString::fromUtf8(key.constData(), key.size())));
        if (handle->widthCache.size() < 4096)
            handle->widthCache.insert(key, w);
        return w;
    }

    void draw_text(litehtml::uint_ptr hdc, const char *text, litehtml::uint_ptr hFont,
                   litehtml::web_color color, const litehtml::position &pos) override {
        if (!text || !hFont)
            return;
        const auto *handle = reinterpret_cast<const FontHandle *>(hFont);
        const QString str = QString::fromUtf8(text);
        if (indexing) {
            if (plainTextOut && runsOut && !str.isEmpty()) {
                if (!runsOut->isEmpty()) {
                    const QRectF &prev = runsOut->last().rect;
                    const bool prevCjk = !plainTextOut->isEmpty() && isCjkCodepoint(plainTextOut->back().unicode());
                    const bool nextCjk = isCjkCodepoint(str.front().unicode());
                    if (pos.y > prev.bottom() - 2.0) {
                        const bool cjkSoftWrap = prevCjk && nextCjk && (pos.y - prev.bottom()) < std::max(6.0, prev.height() * 0.55);
                        if (!cjkSoftWrap && !plainTextOut->endsWith('\n') && !plainTextOut->endsWith(' '))
                            plainTextOut->append('\n');
                    } else if (pos.x > prev.right() + 1.5
                               && !(prevCjk && nextCjk && (pos.x - prev.right()) < std::max(4.0, prev.height() * 0.4))
                               && !plainTextOut->endsWith(' ') && !str.startsWith(' ')) {
                        plainTextOut->append(' ');
                    }
                }
                const int start = plainTextOut->size();
                plainTextOut->append(str);
                const int end = plainTextOut->size();
                runsOut->append({start, end, QRectF(pos.x, pos.y, pos.width, pos.height), str, handle->font});
            }
            return;
        }
        if (!hdc)
            return;
        auto *painter = reinterpret_cast<QPainter *>(hdc);
        painter->save();
        painter->setFont(handle->font);
        const QColor textColor = adaptTextColor(fromWebColor(color), themeBg, themeFg);
        painter->setPen(textColor);
        const double baselineY = pos.y + handle->ascent;
        painter->drawText(QPointF(pos.x, baselineY), str);
        if (handle->decorationLine != litehtml::text_decoration_line_none) {
            const QColor decoColor = handle->decorationColor.is_current_color
                ? textColor : adaptTextColor(fromWebColor(handle->decorationColor), themeBg, themeFg);
            painter->setPen(QPen(decoColor, std::max(1.0, handle->font.pixelSize() / 16.0)));
            if (handle->decorationLine & litehtml::text_decoration_line_underline) {
                const double uy = baselineY + handle->underlinePos;
                painter->drawLine(QPointF(pos.x, uy), QPointF(pos.right(), uy));
            }
            if (handle->decorationLine & litehtml::text_decoration_line_line_through) {
                const double sy = pos.y + pos.height * 0.52;
                painter->drawLine(QPointF(pos.x, sy), QPointF(pos.right(), sy));
            }
            if (handle->decorationLine & litehtml::text_decoration_line_overline) {
                painter->drawLine(QPointF(pos.x, pos.y + 1.0), QPointF(pos.right(), pos.y + 1.0));
            }
        }
        painter->restore();
    }

    litehtml::pixel_t pt_to_px(float pt) const override {
        return static_cast<litehtml::pixel_t>(pt * 96.0f / 72.0f);
    }

    litehtml::pixel_t get_default_font_size() const override {
        return static_cast<litehtml::pixel_t>(defaultFontSize);
    }

    const char *get_default_font_name() const override {
        m_defaultFontUtf8 = defaultFontFamily.toUtf8();
        return m_defaultFontUtf8.constData();
    }

    void draw_list_marker(litehtml::uint_ptr hdc, const litehtml::list_marker &marker) override {
        if (indexing || !hdc)
            return;
        auto *painter = reinterpret_cast<QPainter *>(hdc);
        painter->save();
        const QColor col = fromWebColor(marker.color);
        painter->setPen(col);
        painter->setBrush(col);
        const QRectF r(marker.pos.x, marker.pos.y, marker.pos.width, marker.pos.height);
        switch (marker.marker_type) {
        case litehtml::list_style_type_none:
            break;
        case litehtml::list_style_type_circle:
            painter->setBrush(Qt::NoBrush);
            painter->drawEllipse(r);
            break;
        case litehtml::list_style_type_disc:
            painter->drawEllipse(r);
            break;
        case litehtml::list_style_type_square:
            painter->drawRect(r);
            break;
        default: {
            if (marker.font) {
                const auto *handle = reinterpret_cast<const FontHandle *>(marker.font);
                painter->setFont(handle->font);
                painter->drawText(QPointF(marker.pos.x, marker.pos.y + handle->ascent),
                                  QStringLiteral("%1.").arg(marker.index));
            }
            break;
        }
        }
        painter->restore();
    }

    QImage resolveImage(const char *src, const char *baseurl) {
        if (!book || !src || !*src)
            return {};
        const QString base = (baseurl && *baseurl) ? QString::fromUtf8(baseurl) : baseDir;
        const QString resolved = Book::resolveRelativePath(base, QString::fromUtf8(src));
        if (resolved.isEmpty())
            return {};
        if (imageCache.contains(resolved))
            return imageCache.value(resolved);
        if (imageCache.size() >= 24)
            imageCache.clear();
        QByteArray data;
        if (resolved.startsWith("data:")) {
            const qsizetype comma = resolved.indexOf(',');
            if (comma > 0 && resolved.left(comma).contains("base64", Qt::CaseInsensitive))
                data = QByteArray::fromBase64(resolved.mid(comma + 1).toLatin1());
        } else {
            data = book->readResource(resolved);
        }
        QImage img = decodeImageData(data, viewportWidth, viewportHeight, false, book, Book::dirOfPath(resolved));
        imageCache.insert(resolved, img);
        return img;
    }

    void load_image(const char *src, const char *baseurl, bool) override {
        resolveImage(src, baseurl);
    }

    void get_image_size(const char *src, const char *baseurl, litehtml::size &sz) override {
        const QImage img = resolveImage(src, baseurl);
        if (img.isNull()) {
            sz.width = 0;
            sz.height = 0;
            return;
        }
        const QSizeF dip = img.deviceIndependentSize();
        double w = dip.width();
        double h = dip.height();
        const double maxW = std::max(64, viewportWidth);
        const double maxH = std::max(64, viewportHeight - 16);
        if (w > maxW) {
            h *= maxW / w;
            w = maxW;
        }
        if (h > maxH) {
            w *= maxH / h;
            h = maxH;
        }
        sz.width = static_cast<litehtml::pixel_t>(std::round(w));
        sz.height = static_cast<litehtml::pixel_t>(std::round(h));
    }

    void draw_image(litehtml::uint_ptr hdc, const litehtml::background_layer &layer,
                    const std::string &url, const std::string &base_url) override {
        if (indexing) {
            if (imageRectsOut) {
                imageRectsOut->append(QRectF(layer.border_box.x, layer.border_box.y,
                                             layer.border_box.width, layer.border_box.height));
                if (imageRectsOut->size() == 1) {
                    singleImageSrc = QString::fromStdString(url);
                    singleImageBase = QString::fromStdString(base_url);
                } else {
                    singleImageSrc.clear();
                    singleImageBase.clear();
                }
            }
            return;
        }
        if (!hdc)
            return;
        const QImage img = resolveImage(url.c_str(), base_url.c_str());
        if (img.isNull())
            return;
        auto *painter = reinterpret_cast<QPainter *>(hdc);
        painter->save();
        painter->setRenderHint(QPainter::SmoothPixmapTransform, true);
        const QRectF clipRect(layer.clip_box.x, layer.clip_box.y, layer.clip_box.width, layer.clip_box.height);
        if (clipRect.width() > 0 && clipRect.height() > 0)
            painter->setClipRect(clipRect, Qt::IntersectClip);
        const QRectF target(layer.origin_box.x, layer.origin_box.y,
                            layer.origin_box.width, layer.origin_box.height);
        painter->drawImage(target, img);
        painter->restore();
    }

    void draw_solid_fill(litehtml::uint_ptr hdc, const litehtml::background_layer &layer,
                         const litehtml::web_color &color) override {
        if (indexing || !hdc || layer.is_root || color.alpha == 0)
            return;
        const QColor adapted = adaptFillColor(fromWebColor(color), themeBg, themeLight);
        if (adapted.alpha() == 0)
            return;
        auto *painter = reinterpret_cast<QPainter *>(hdc);
        painter->save();
        const QRectF box(layer.border_box.x, layer.border_box.y,
                         layer.border_box.width, layer.border_box.height);
        const double rx = layer.border_radius.top_left_x;
        const double ry = layer.border_radius.top_left_y;
        painter->setPen(Qt::NoPen);
        painter->setBrush(adapted);
        if (rx > 0.5 || ry > 0.5)
            painter->drawRoundedRect(box, rx, ry);
        else
            painter->drawRect(box);
        painter->restore();
    }

    void draw_linear_gradient(litehtml::uint_ptr hdc, const litehtml::background_layer &layer,
                              const litehtml::background_layer::linear_gradient &grad) override {
        if (indexing || !hdc || layer.is_root)
            return;
        auto *painter = reinterpret_cast<QPainter *>(hdc);
        painter->save();
        QLinearGradient lg(grad.start.x, grad.start.y, grad.end.x, grad.end.y);
        for (const auto &pt : grad.color_points)
            lg.setColorAt(std::clamp(static_cast<double>(pt.offset), 0.0, 1.0), fromWebColor(pt.color));
        painter->fillRect(QRectF(layer.border_box.x, layer.border_box.y,
                                 layer.border_box.width, layer.border_box.height), lg);
        painter->restore();
    }

    void draw_radial_gradient(litehtml::uint_ptr hdc, const litehtml::background_layer &layer,
                              const litehtml::background_layer::radial_gradient &grad) override {
        if (indexing || !hdc || layer.is_root)
            return;
        auto *painter = reinterpret_cast<QPainter *>(hdc);
        painter->save();
        QRadialGradient rg(grad.position.x, grad.position.y, std::max(1.0f, std::max(grad.radius.x, grad.radius.y)));
        for (const auto &pt : grad.color_points)
            rg.setColorAt(std::clamp(static_cast<double>(pt.offset), 0.0, 1.0), fromWebColor(pt.color));
        painter->fillRect(QRectF(layer.border_box.x, layer.border_box.y,
                                 layer.border_box.width, layer.border_box.height), rg);
        painter->restore();
    }

    void draw_conic_gradient(litehtml::uint_ptr, const litehtml::background_layer &,
                             const litehtml::background_layer::conic_gradient &) override {}

    void draw_borders(litehtml::uint_ptr hdc, const litehtml::borders &borders,
                      const litehtml::position &draw_pos, bool root) override {
        if (indexing) {
            if (borderRectsOut && !root) {
                auto visible = [](const litehtml::border &b) {
                    return b.width > 0 && b.style != litehtml::border_style_none
                        && b.style != litehtml::border_style_hidden;
                };
                const bool hasTop = visible(borders.top);
                const bool hasBottom = visible(borders.bottom);
                if (hasTop || hasBottom || visible(borders.left) || visible(borders.right)) {
                    borderRectsOut->append({
                        QRectF(draw_pos.left(), draw_pos.top(),
                               std::max(1.0f, draw_pos.width),
                               std::max(1.0f, draw_pos.height)),
                        hasTop,
                        hasBottom,
                    });
                }
            }
            return;
        }
        if (!hdc || root)
            return;
        auto *painter = reinterpret_cast<QPainter *>(hdc);
        painter->save();
        auto makePen = [&](const litehtml::border &b) {
            QPen pen(adaptBorderColor(fromWebColor(b.color), themeBg, themeFg), b.width, Qt::SolidLine, Qt::FlatCap, Qt::MiterJoin);
            if (b.style == litehtml::border_style_dashed)
                pen.setStyle(Qt::DashLine);
            else if (b.style == litehtml::border_style_dotted)
                pen.setStyle(Qt::DotLine);
            return pen;
        };
        auto visible = [](const litehtml::border &b) {
            return b.width > 0 && b.style != litehtml::border_style_none && b.style != litehtml::border_style_hidden;
        };
        const double l = draw_pos.left();
        const double t = draw_pos.top();
        const double r = draw_pos.right();
        const double bt = draw_pos.bottom();
        const bool sameAll = visible(borders.top) && visible(borders.bottom)
            && visible(borders.left) && visible(borders.right)
            && borders.top.width == borders.bottom.width
            && borders.top.width == borders.left.width
            && borders.top.width == borders.right.width
            && borders.top.style == borders.bottom.style
            && borders.top.style == borders.left.style
            && borders.top.style == borders.right.style
            && borders.top.color == borders.bottom.color
            && borders.top.color == borders.left.color
            && borders.top.color == borders.right.color;
        if (sameAll) {
            const double half = borders.top.width * 0.5;
            painter->setPen(makePen(borders.top));
            painter->setBrush(Qt::NoBrush);
            painter->drawRect(QRectF(l + half, t + half, std::max(0.0, r - l - borders.top.width),
                                     std::max(0.0, bt - t - borders.top.width)));
        } else {
            auto drawSide = [&](const litehtml::border &b, const QPointF &a, const QPointF &c) {
                if (!visible(b))
                    return;
                painter->setPen(makePen(b));
                painter->drawLine(a, c);
            };
            drawSide(borders.top, QPointF(l, t + borders.top.width * 0.5), QPointF(r, t + borders.top.width * 0.5));
            drawSide(borders.bottom, QPointF(l, bt - borders.bottom.width * 0.5), QPointF(r, bt - borders.bottom.width * 0.5));
            drawSide(borders.left, QPointF(l + borders.left.width * 0.5, t), QPointF(l + borders.left.width * 0.5, bt));
            drawSide(borders.right, QPointF(r - borders.right.width * 0.5, t), QPointF(r - borders.right.width * 0.5, bt));
        }
        painter->restore();
    }

    void set_caption(const char *) override {}
    void set_base_url(const char *base_url) override {
        if (base_url && *base_url)
            baseDir = QString::fromUtf8(base_url);
    }
    void link(const std::shared_ptr<litehtml::document> &, const litehtml::element::ptr &) override {}

    void on_anchor_click(const char *url, const litehtml::element::ptr &el) override {
        if (!url || !*url)
            return;
        clickedUrl = QString::fromUtf8(url);
        clickedNoteRef = false;
        if (el) {
            const char *epubType = el->get_attr("data-epub-type");
            if (!epubType)
                epubType = el->get_attr("epub:type");
            const char *role = el->get_attr("role");
            const char *cls = el->get_attr("class");
            const QString et = epubType ? QString::fromUtf8(epubType).toLower() : QString();
            const QString rl = role ? QString::fromUtf8(role).toLower() : QString();
            const QString cl = cls ? QString::fromUtf8(cls).toLower() : QString();
            if (et.contains("noteref") || et.contains("footnote") || rl.contains("noteref")
                || cl.contains("noteref") || cl.contains("footnote") || cl.contains("endnote")) {
                clickedNoteRef = true;
            } else if (clickedUrl.contains('#')) {
                litehtml::string txt;
                el->get_text(txt);
                const QString label = QString::fromStdString(txt).trimmed();
                static const QRegularExpression fnMarkerRe(
                    QStringLiteral("^(?:\\[\\d+\\]|\\(\\d+\\)|\\d{1,3}|[*†‡§]+)$"));
                if (!label.isEmpty() && label.size() <= 6 && fnMarkerRe.match(label).hasMatch())
                    clickedNoteRef = true;
            }
        }
    }

    void on_mouse_event(const litehtml::element::ptr &, litehtml::mouse_event) override {}
    void set_cursor(const char *cursor) override {
        hoverLink = cursor && std::strcmp(cursor, "pointer") == 0;
    }

    void transform_text(litehtml::string &text, litehtml::text_transform tt) override {
        if (tt == litehtml::text_transform_none)
            return;
        QString s = QString::fromStdString(text);
        if (tt == litehtml::text_transform_uppercase)
            s = s.toUpper();
        else if (tt == litehtml::text_transform_lowercase)
            s = s.toLower();
        else if (tt == litehtml::text_transform_capitalize) {
            bool cap = true;
            for (QChar &ch : s) {
                if (ch.isSpace()) {
                    cap = true;
                } else if (cap) {
                    ch = ch.toUpper();
                    cap = false;
                }
            }
        }
        text = s.toStdString();
    }

    void import_css(litehtml::string &text, const litehtml::string &url, litehtml::string &baseurl) override {
        if (!book)
            return;
        const QString base = baseurl.empty() ? baseDir : QString::fromStdString(baseurl);
        const QString resolved = Book::resolveRelativePath(base, QString::fromStdString(url));
        const QByteArray cssData = book->readResource(resolved);
        if (cssData.isEmpty())
            return;
        const QString cssDir = Book::dirOfPath(resolved);
        const QString normalizedCss = normalizeCssForHtml5(QString::fromUtf8(cssData));
        registerEmbeddedFontsFromCss(normalizedCss, cssDir);
        collectPageBreakRulesFromCss(normalizedCss);
        baseurl = cssDir.toStdString();
        text = normalizedCss.toStdString();
    }

    void set_clip(const litehtml::position &, const litehtml::border_radiuses &) override {}
    void del_clip() override {}

    void get_viewport(litehtml::position &viewport) const override {
        viewport.x = 0;
        viewport.y = 0;
        viewport.width = static_cast<litehtml::pixel_t>(viewportWidth);
        viewport.height = static_cast<litehtml::pixel_t>(viewportHeight);
    }

    litehtml::element::ptr create_element(const char *, const litehtml::string_map &,
                                          const std::shared_ptr<litehtml::document> &) override {
        return nullptr;
    }

    void get_media_features(litehtml::media_features &media) const override {
        media.type = litehtml::media_type_screen;
        media.width = static_cast<litehtml::pixel_t>(viewportWidth);
        media.height = static_cast<litehtml::pixel_t>(viewportHeight);
        media.device_width = media.width;
        media.device_height = media.height;
        media.color = 8;
        media.color_index = 0;
        media.monochrome = 0;
        media.resolution = 96;
    }

    void get_language(litehtml::string &language, litehtml::string &culture) const override {
        if (book && !book->language().isEmpty()) {
            const QStringList parts = book->language().split('-');
            language = parts[0].toLower().toStdString();
            culture = parts.size() > 1 ? parts[1].toUpper().toStdString() : "";
            return;
        }
        language = "en";
        culture = "";
    }

    void split_text(const char *text, const std::function<void(const char *)> &on_word,
                    const std::function<void(const char *)> &on_space) override {
        if (!text || !*text)
            return;
        std::string cur;
        cur.reserve(64);
        int curChars = 0;
        auto flushWord = [&]() {
            if (!cur.empty()) {
                on_word(cur.c_str());
                cur.clear();
                curChars = 0;
            }
        };
        auto decodeNext = [](const unsigned char *p, char32_t *cpOut) -> int {
            const unsigned char c0 = p[0];
            if (c0 < 0x80) {
                *cpOut = c0;
                return 1;
            }
            if ((c0 & 0xE0) == 0xC0 && p[1]) {
                *cpOut = ((c0 & 0x1Fu) << 6) | (p[1] & 0x3Fu);
                return 2;
            }
            if ((c0 & 0xF0) == 0xE0 && p[1] && p[2]) {
                *cpOut = ((c0 & 0x0Fu) << 12) | ((p[1] & 0x3Fu) << 6) | (p[2] & 0x3Fu);
                return 3;
            }
            if ((c0 & 0xF8) == 0xF0 && p[1] && p[2] && p[3]) {
                *cpOut = ((c0 & 0x07u) << 18) | ((p[1] & 0x3Fu) << 12)
                       | ((p[2] & 0x3Fu) << 6) | (p[3] & 0x3Fu);
                return 4;
            }
            *cpOut = c0;
            return 1;
        };

        const auto *p = reinterpret_cast<const unsigned char *>(text);
        while (*p) {
            if (*p < 0x80) {
                const unsigned char ch = *p++;
                if (ch == ' ' || ch == '\n' || ch == '\r' || ch == '\t') {
                    flushWord();
                    char sp[2] = {static_cast<char>(ch), '\0'};
                    on_space(sp);
                } else {
                    cur.push_back(static_cast<char>(ch));
                    ++curChars;
                    if (ch == '/' && curChars >= 3)
                        flushWord();
                }
                continue;
            }
            char32_t cp = 0;
            const int len = decodeNext(p, &cp);
            if (cp == 0x00AD) {
                p += len;
                continue;
            }
            if (isCjkCodepoint(cp)) {
                flushWord();
                cur.append(reinterpret_cast<const char *>(p), static_cast<size_t>(len));
                p += len;
                while (*p) {
                    char32_t nextCp = 0;
                    const int nlen = decodeNext(p, &nextCp);
                    if (!isKinsokuNoStart(nextCp))
                        break;
                    cur.append(reinterpret_cast<const char *>(p), static_cast<size_t>(nlen));
                    p += nlen;
                }
                flushWord();
                continue;
            }
            cur.append(reinterpret_cast<const char *>(p), static_cast<size_t>(len));
            p += len;
            ++curChars;
            if ((cp == 0x2014 || cp == 0x2013) && curChars >= 3)
                flushWord();
        }
        flushWord();
    }

private:
    mutable QByteArray m_defaultFontUtf8;
};

ReaderView::ReaderView(QWidget *parent)
    : QWidget(parent)
    , m_container(std::make_unique<Container>()) {
    setAttribute(Qt::WA_OpaquePaintEvent, true);
    setMouseTracking(true);
    setFocusPolicy(Qt::ClickFocus);

    m_transitionAnim.setStartValue(0.0);
    m_transitionAnim.setEndValue(1.0);
    connect(&m_transitionAnim, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
        m_transitionProgress = v.toDouble();
        update();
    });
    connect(&m_transitionAnim, &QVariantAnimation::finished, this, [this]() {
        m_transitionActive = false;
        m_prevSnapshot = QImage();
        m_nextSnapshot = QImage();
        update();
    });
}

ReaderView::~ReaderView() = default;

void ReaderView::setBackend(Backend *backend) {
    if (m_backend == backend)
        return;
    if (m_backend)
        m_backend->disconnect(this);
    m_backend = backend;
    if (m_backend) {
        connect(m_backend, &Backend::readerOpenRequested, this, [this](const QString &, const QString &) {
            openBookFromBackend();
        });
        connect(m_backend, &Backend::readerCloseRequested, this, &ReaderView::closeBook);
        connect(m_backend, &Backend::readerNavigate, this, &ReaderView::navigate);
        connect(m_backend, &Backend::readerGoTo, this, &ReaderView::goToTarget);
        connect(m_backend, &Backend::readerGoToFraction, this, &ReaderView::goToFraction);
        connect(m_backend, &Backend::readerSearchRequested, this, &ReaderView::runSearch);
        connect(m_backend, &Backend::readerClearSearchRequested, this, &ReaderView::clearSearch);
        connect(m_backend, &Backend::readerHighlightsChanged, this, [this](const QString &) {
            syncHighlights();
            update();
        });
        connect(m_backend, &Backend::readerClearSelectionRequested, this, &ReaderView::clearSelection);
        connect(m_backend, &Backend::styleChanged, this, [this]() {
            if (m_book && !m_showingCover && m_sectionIndex >= 0) {
                clearSelection();
                relayoutSection(currentTopCharOffset());
            } else {
                update();
            }
        });
        if (m_backend->hasBook())
            openBookFromBackend();
    }
}

void ReaderView::setTheme(Theme *theme) {
    if (m_theme == theme)
        return;
    if (m_theme)
        m_theme->disconnect(this);
    m_theme = theme;
    if (m_theme) {
        connect(m_theme, &Theme::changed, this, [this]() {
            if (m_book && !m_showingCover && m_sectionIndex >= 0)
                relayoutSection(currentTopCharOffset());
            else
                update();
        });
    }
}

void ReaderView::closeFootnote() {
    if (m_footnoteText.isEmpty())
        return;
    m_footnoteText.clear();
    emit footnoteChanged();
}

void ReaderView::resizeEvent(QResizeEvent *event) {
    QWidget::resizeEvent(event);
    if (event->size() == event->oldSize())
        return;
    stopTransition();
    clearSelection();
    if (m_book && !m_showingCover && m_sectionIndex >= 0 && width() > 32 && height() > 32)
        relayoutSection(currentTopCharOffset());
    else
        update();
}

ReaderView::LayoutMetrics ReaderView::computeMetrics() const {
    LayoutMetrics m;
    const QString margins = m_backend ? m_backend->margins() : QStringLiteral("normal");
    const double w = std::max(240.0, static_cast<double>(width()));
    const double h = std::max(200.0, static_cast<double>(height()));
    double maxCol = 700.0;
    if (margins == QStringLiteral("narrow")) {
        m.padX = 28.0;
        m.padY = std::round(std::clamp(h * 0.032, 24.0, 56.0));
        m.gutter = 36.0;
        maxCol = 840.0;
    } else if (margins == QStringLiteral("wide")) {
        m.padX = 76.0;
        m.padY = std::round(std::clamp(h * 0.075, 48.0, 136.0));
        m.gutter = 76.0;
        maxCol = 580.0;
    } else {
        m.padX = 48.0;
        m.padY = std::round(std::clamp(h * 0.052, 36.0, 96.0));
        m.gutter = 56.0;
        maxCol = 700.0;
    }

    const bool paginated = !m_backend || m_backend->paginated();
    const int cols = m_backend ? m_backend->pageColumns() : 2;
    m.twoPage = paginated && cols == 2 && w > h && !m_showingCover && !m_fixedSection;
    m.pageHeight = std::max(120.0, h - 2.0 * m.padY);

    if (m.twoPage) {
        const double avail = std::max(180.0, (w - 2.0 * m.padX - m.gutter) * 0.5);
        m.colWidth = std::min(maxCol, avail);
        const double spreadW = m.colWidth * 2.0 + m.gutter;
        m.leftColX = std::round((w - spreadW) * 0.5);
        m.rightColX = m.leftColX + m.colWidth + m.gutter;
    } else {
        const double avail = std::max(180.0, w - 2.0 * m.padX);
        m.colWidth = std::min(maxCol, avail);
        m.leftColX = std::round((w - m.colWidth) * 0.5);
        m.rightColX = m.leftColX;
    }
    return m;
}

QString ReaderView::resolvedFontFamily() const {
    const QString key = m_backend ? m_backend->fontFamily() : QStringLiteral("serif");
    if (key == QStringLiteral("dyslexic"))
        return QStringLiteral("OpenDyslexic");
    if (m_backend) {
        const QString f = m_backend->previewFontFamily(key);
        if (!f.isEmpty())
            return f;
    }
    return QStringLiteral("Georgia");
}

QString ReaderView::buildMasterCss() const {
    const QString fg = m_theme ? m_theme->foreground().name() : QStringLiteral("#e5e5e5");
    return QString::fromUtf8(litehtml::master_css) + QStringLiteral(
        "\ncanvas, main, figure, figcaption, details, summary, section, article, aside, header, footer, nav { display: block; } "
        "p { margin-top: 0.4em; margin-bottom: 0.6em; } "
        "h1 { font-size: 1.65em; margin: 0.4em 0 0.6em 0; font-weight: bold; } "
        "h2 { font-size: 1.35em; margin: 0.5em 0 0.5em 0; font-weight: bold; } "
        "h3 { font-size: 1.15em; margin: 0.5em 0 0.4em 0; font-weight: bold; } "
        "blockquote { margin: 0.8em 1.4em; font-style: italic; } "
        "ul, ol { margin: 0.5em 0; padding-left: 1.6em; } "
        "hr { border: none; border-top: 1px solid %1; height: 0; margin: 1.2em auto; } "
        "table { border-collapse: collapse; margin: 0.8em 0; max-width: 100%; } "
        "th, td { padding: 4px 8px; } "
        "table[border=\"1\"] th, table[border=\"1\"] td { border: 1px solid %1; } "
        "pre { white-space: pre-wrap; overflow-wrap: anywhere; margin: 0.8em 0; padding: 6px 8px; } "
        "sup, sub { font-size: 0.75em; line-height: 0; } "
        "figure { margin: 0.8em 0; text-align: center; } "
        "figcaption { font-size: 0.88em; margin-top: 0.4em; } "
        "img { max-width: 100%; height: auto; } "
        ".om-br { display: block; height: 0; } "
        ".om-br-gap { display: block; height: 1em; } "
        ".om-math-block { display: block; margin: 0.6em auto; text-align: center; } "
        ".om-mtable { display: inline-table; border-collapse: collapse; margin: 0.2em auto; vertical-align: middle; text-indent: 0 !important; } "
        ".om-mtr { display: table-row; } "
        ".om-mtd { display: table-cell; padding: 2px 6px; border: none !important; vertical-align: middle; text-indent: 0 !important; } "
        ".om-mcell-nw { white-space: nowrap; } "
        ".om-matrix { display: inline-block; vertical-align: middle; padding: 2px 5px; margin: 0 2px; text-indent: 0 !important; } "
        ".om-mat-bracket { border-left: 2px solid %1; border-right: 2px solid %1; } "
        ".om-mat-paren { border-left: 2px solid %1; border-right: 2px solid %1; border-radius: 8px; } "
        ".om-mat-bar { border-left: 1.5px solid %1; border-right: 1.5px solid %1; } "
        ".om-frac { display: inline-table; border-collapse: collapse; vertical-align: middle; text-align: center; line-height: 1.05 !important; margin: 0 2px; text-indent: 0 !important; } "
        ".om-frow { display: table-row; } "
        ".om-num { display: table-cell; border-bottom: 1px solid %1; padding: 0 3px 1px 3px; font-size: 0.8em; line-height: 1.05 !important; text-indent: 0 !important; } "
        ".om-den { display: table-cell; padding: 1px 3px 0 3px; font-size: 0.8em; line-height: 1.05 !important; text-indent: 0 !important; } "
        ".om-sqrt { display: inline-block; border-top: 1px solid %1; padding: 0 2px; line-height: 1.05 !important; text-indent: 0 !important; } "
        ".om-over { display: inline-block; border-top: 1px solid %1; padding-top: 1px; line-height: 1.05 !important; text-indent: 0 !important; } "
        ".om-ruby { display: inline-table; border-collapse: collapse; vertical-align: bottom; text-align: center; line-height: 1.0 !important; text-indent: 0 !important; } "
        ".om-rrow { display: table-row; } "
        ".om-rt { display: table-cell; font-size: 0.48em; line-height: 1.0 !important; padding: 0 1px; white-space: nowrap; text-indent: 0 !important; } "
        ".om-rb { display: table-cell; line-height: 1.15 !important; white-space: nowrap; text-indent: 0 !important; } "
    ).arg(fg);
}

QString ReaderView::buildUserCss(double maxImgHeight) const {
    const QString fg = m_theme ? m_theme->foreground().name() : QStringLiteral("#e5e5e5");
    const QString accent = m_theme ? m_theme->accent().name() : QStringLiteral("#ffd60a");
    const int fontSize = m_backend ? m_backend->fontSize() : 19;
    const QString spacing = m_backend ? m_backend->lineSpacing() : QStringLiteral("normal");
    const double lh = spacing == QStringLiteral("tight") ? 1.35
                    : spacing == QStringLiteral("wide")  ? 1.9
                                                         : 1.6;
    const bool justify = !m_backend || m_backend->justify();
    const QString family = resolvedFontFamily();
    const int imgMaxH = std::max(120, static_cast<int>(std::floor(maxImgHeight)));

    return QStringLiteral(
        "html, body { background: transparent !important; color: %1 !important; "
        "font-family: \"%2\" !important; font-size: %3px !important; "
        "line-height: %4 !important; margin: 0 !important; padding: 0 !important; "
        "max-width: none !important; width: auto !important; "
        "overflow-wrap: break-word; text-align: %5; } "
        "p, li, dd, dt { font-family: \"%2\" !important; line-height: %4 !important; } "
        "a, a * { color: %6 !important; text-decoration: none; } "
        "pre, code, kbd, samp, tt { font-family: monospace !important; } "
        "img { max-width: 100% !important; max-height: %7px !important; height: auto !important; } "
        "[hidden], nav[data-epub-type~=\"page-list\"], nav[data-epub-type~=\"landmarks\"], "
        "aside[data-epub-type~=\"footnote\"], aside[data-epub-type~=\"note\"], "
        "aside[data-epub-type~=\"rearnote\"], aside[role=\"doc-footnote\"] { display: none !important; }"
    ).arg(fg, family).arg(fontSize).arg(lh, 0, 'f', 2)
     .arg(justify ? QStringLiteral("justify") : QStringLiteral("left"), accent).arg(imgMaxH);
}

void ReaderView::openBookFromBackend() {
    if (!m_backend || !m_backend->hasBook())
        return;
    stopTransition();
    closeFootnote();
    clearSelection();
    m_activeSearchQuery.clear();
    m_searchMatchesInSection.clear();
    m_history.clear();
    m_historyPos = -1;
    m_doc.reset();
    m_container->clearImageCache();
    m_container->clearEmbeddedFonts();

    auto book = std::make_shared<Book>();
    QString err;
    if (!book->load(m_backend->bookPath(), &err)) {
        m_book.reset();
        m_backend->onBookError(err.isEmpty() ? QStringLiteral("Failed to load book.") : err);
        update();
        return;
    }

    m_book = std::move(book);
    m_container->book = m_book;
    m_coverImage = decodeImageData(m_book->coverData(), 1600, 1600, true, m_book);
    syncHighlights();

    QJsonArray tocArr;
    if (!m_coverImage.isNull()) {
        QJsonObject c;
        c.insert(QStringLiteral("label"), QStringLiteral("Cover"));
        c.insert(QStringLiteral("href"), QString::fromLatin1(COVER_TOKEN));
        c.insert(QStringLiteral("depth"), 0);
        tocArr.append(c);
    }
    for (const TocEntry &t : m_book->toc()) {
        if (!m_coverImage.isNull() && tocArr.size() == 1 && t.label.compare("cover", Qt::CaseInsensitive) == 0)
            continue;
        QJsonObject o;
        o.insert(QStringLiteral("label"), t.label);
        o.insert(QStringLiteral("href"), t.href);
        o.insert(QStringLiteral("depth"), t.depth);
        tocArr.append(o);
    }

    m_backend->onBookLoaded(m_book->title(), m_book->author(),
                            QString::fromUtf8(QJsonDocument(tocArr).toJson(QJsonDocument::Compact)));

    const QString initial = m_backend->currentCfi();
    int sec = -1;
    int chOff = 0;
    if (initial == QLatin1String(COVER_TOKEN) || (initial.isEmpty() && !m_coverImage.isNull())) {
        m_showingCover = true;
        m_sectionIndex = m_book->firstLinearSection();
        m_pageIndex = 0;
        m_scrollY = 0.0;
        pushHistory();
        reportRelocate();
        update();
        return;
    }

    if (parseLocationToken(initial, &sec, &chOff, nullptr)
        && sec >= 0 && sec < m_book->sections().size()) {
        m_showingCover = false;
        loadSection(sec, chOff, false);
    } else if (!initial.isEmpty() && m_backend->progress() > 0.001) {
        double localFrac = 0.0;
        sec = m_book->sectionForFraction(m_backend->progress(), &localFrac);
        m_showingCover = false;
        loadSection(sec, 0, false);
        if (!m_pages.isEmpty())
            m_pageIndex = std::clamp(static_cast<int>(std::floor(localFrac * m_pages.size())),
                                     0, static_cast<int>(m_pages.size()) - 1);
    } else {
        m_showingCover = false;
        loadSection(m_book->firstLinearSection(), 0, false);
    }
    pushHistory();
    reportRelocate();
    update();
}

void ReaderView::closeBook() {
    stopTransition();
    closeFootnote();
    clearSelection();
    m_book.reset();
    m_doc.reset();
#ifdef __GLIBC__
    malloc_trim(0);
#endif
    m_coverImage = QImage();
    m_currentImagePage = QImage();
    m_secondImagePage = QImage();
    m_secondImageSection = -1;
    m_fixedSection = false;
    m_fixedSize = QSizeF();
    m_container->book.reset();
    m_container->clearImageCache();
    m_container->clearEmbeddedFonts();
    m_showingCover = false;
    m_sectionIndex = -1;
    m_pages.clear();
    m_runs.clear();
    m_imageRects.clear();
    m_borderRects.clear();
    m_highlights.clear();
    m_legacyHighlights.clear();
    m_history.clear();
    m_historyPos = -1;
    update();
}

void ReaderView::loadSection(int sectionIndex, int targetCharOffset, bool snapToEnd, const QString &fragmentId) {
    if (!m_book || sectionIndex < 0 || sectionIndex >= m_book->sections().size())
        return;
    m_sectionIndex = sectionIndex;
    m_showingCover = false;
    m_runs.clear();
    m_imageRects.clear();
    m_borderRects.clear();
    m_pages.clear();
    m_sectionPlainText.clear();
    m_searchMatchesInSection.clear();
    m_currentImagePage = QImage();
    m_secondImagePage = QImage();
    m_secondImageSection = -1;
    m_fixedSection = false;
    m_fixedSize = QSizeF();
    const bool hadDoc = static_cast<bool>(m_doc);
    m_doc.reset();
#ifdef __GLIBC__
    if (hadDoc)
        malloc_trim(0);
#else
    Q_UNUSED(hadDoc);
#endif

    const BookSection &sec = m_book->sections()[sectionIndex];
    if (sec.isImagePage) {
        m_currentImagePage = decodeImageData(m_book->readResource(sec.href), 2400, 2400);
        const LayoutMetrics im = computeMetrics();
        if (im.twoPage) {
            const int nextSec = m_book->nextLinearSection(sectionIndex);
            if (nextSec >= 0 && m_book->sections()[nextSec].isImagePage) {
                m_secondImagePage = decodeImageData(m_book->readResource(m_book->sections()[nextSec].href), 2400, 2400);
                if (!m_secondImagePage.isNull())
                    m_secondImageSection = nextSec;
            }
        }
        m_pages.append({0.0, std::max(1.0, static_cast<double>(height()))});
        m_pageIndex = 0;
        m_scrollY = 0.0;
        return;
    }

    const QString rawHtml = m_book->sectionHtml(sectionIndex);
    m_fixedSection = sec.fixedLayout;
    if (m_fixedSection)
        m_fixedSize = parseViewportMeta(rawHtml);

    const LayoutMetrics m = computeMetrics();
    m_container->baseDir = sec.baseDir;
    m_container->defaultFontFamily = resolvedFontFamily();
    m_container->monoFontFamily = m_backend ? m_backend->previewFontFamily(QStringLiteral("mono")) : QStringLiteral("monospace");
    m_container->defaultFontSize = m_backend ? m_backend->fontSize() : 19;
    m_container->themeBg = m_theme ? m_theme->background() : QColor("#121212");
    m_container->themeFg = m_theme ? m_theme->foreground() : QColor("#e5e5e5");
    m_container->themeLight = m_theme && m_theme->light();
    const double layoutW = m_fixedSection ? m_fixedSize.width() : m.colWidth;
    const double layoutH = m_fixedSection ? m_fixedSize.height() : m.pageHeight;
    m_container->viewportWidth = static_cast<int>(std::round(layoutW));
    m_container->viewportHeight = static_cast<int>(std::round(layoutH));

    m_container->clearPageBreakSelectors();
    static const QRegularExpression styleTagRe(QStringLiteral("<style\\b[^>]*>([\\s\\S]*?)</style>"),
                                               QRegularExpression::CaseInsensitiveOption);
    for (auto it = styleTagRe.globalMatch(rawHtml); it.hasNext();) {
        const QString styleCss = normalizeCssForHtml5(it.next().captured(1));
        m_container->registerEmbeddedFontsFromCss(styleCss, sec.baseDir);
        m_container->collectPageBreakRulesFromCss(styleCss);
    }

    const QString html = normalizeXhtmlForHtml5(rawHtml);
    const std::string htmlUtf8 = html.toUtf8().toStdString();
    const std::string masterCssUtf8 = m_fixedSection
        ? std::string(litehtml::master_css)
        : buildMasterCss().toUtf8().toStdString();
    const std::string userCssUtf8 = m_fixedSection
        ? std::string("html, body { margin: 0; padding: 0; } img { max-width: 100%; height: auto; }")
        : buildUserCss(std::max(120.0, layoutH - 16.0)).toUtf8().toStdString();
    m_doc = litehtml::document::createFromString(htmlUtf8, m_container.get(), masterCssUtf8, userCssUtf8);
    if (!m_doc) {
        m_pages.append({0.0, layoutH});
        m_pageIndex = 0;
        m_scrollY = 0.0;
        return;
    }

    m_doc->render(static_cast<litehtml::pixel_t>(layoutW));
    m_docHeight = std::max(static_cast<double>(m_doc->height()), layoutH);

    m_container->indexing = true;
    m_container->plainTextOut = &m_sectionPlainText;
    m_container->runsOut = &m_runs;
    m_container->imageRectsOut = &m_imageRects;
    m_container->borderRectsOut = &m_borderRects;
    m_container->singleImageSrc.clear();
    m_container->singleImageBase.clear();
    m_doc->draw(0, 0, 0, nullptr);
    m_container->indexing = false;
    m_container->plainTextOut = nullptr;
    m_container->runsOut = nullptr;
    m_container->imageRectsOut = nullptr;
    m_container->borderRectsOut = nullptr;

    if (!m_fixedSection && m_runs.isEmpty() && m_imageRects.size() == 1 && !m_container->singleImageSrc.isEmpty()) {
        const QString base = m_container->singleImageBase.isEmpty() ? sec.baseDir : m_container->singleImageBase;
        const QString resolved = Book::resolveRelativePath(base, m_container->singleImageSrc);
        QByteArray imgBytes;
        if (resolved.startsWith("data:")) {
            const qsizetype comma = resolved.indexOf(',');
            if (comma > 0 && resolved.left(comma).contains("base64", Qt::CaseInsensitive))
                imgBytes = QByteArray::fromBase64(resolved.mid(comma + 1).toLatin1());
        } else {
            imgBytes = m_book->readResource(resolved);
        }
        const QImage plate = decodeImageData(imgBytes, 2400, 2400, true, m_book, Book::dirOfPath(resolved));
        if (!plate.isNull()) {
            m_currentImagePage = plate;
            m_pages.clear();
            m_pages.append({0.0, std::max(1.0, static_cast<double>(height()))});
            m_pageIndex = 0;
            m_scrollY = 0.0;
            return;
        }
    }

    if (m_fixedSection) {
        m_fixedSize.setWidth(std::max(m_fixedSize.width(), static_cast<double>(m_doc->width())));
        m_fixedSize.setHeight(std::max(m_fixedSize.height(), m_docHeight));
        m_pages.clear();
        m_pages.append({0.0, m_fixedSize.height()});
    } else {
        computePageBreaks();
    }
    resolveLegacyHighlightsForCurrentSection();

    if (!m_activeSearchQuery.isEmpty()) {
        const QString lowerText = m_sectionPlainText.toLower();
        const QString lowerQ = m_activeSearchQuery.toLower();
        qsizetype pos = 0;
        while ((pos = lowerText.indexOf(lowerQ, pos)) >= 0) {
            m_searchMatchesInSection.append({static_cast<int>(pos), static_cast<int>(pos + lowerQ.size())});
            pos += lowerQ.size();
        }
    }

    if (!fragmentId.isEmpty() && m_doc->root()) {
        const std::string sel = "#" + fragmentId.toStdString();
        auto el = m_doc->root()->select_one(sel);
        if (el) {
            const double y = el->get_placement().y;
            m_pageIndex = pageForY(y);
            m_scrollY = std::clamp(y, 0.0, std::max(0.0, m_docHeight - m.pageHeight));
            if (m.twoPage && (m_pageIndex % 2) == 1)
                --m_pageIndex;
            return;
        }
    }

    if (snapToEnd) {
        m_pageIndex = std::max(0, static_cast<int>(m_pages.size()) - 1);
        if (m.twoPage && (m_pageIndex % 2) == 1)
            --m_pageIndex;
        m_scrollY = std::max(0.0, m_docHeight - m.pageHeight);
    } else if (targetCharOffset > 0) {
        m_pageIndex = pageForCharOffset(targetCharOffset);
        if (m.twoPage && (m_pageIndex % 2) == 1)
            --m_pageIndex;
        m_scrollY = m_pageIndex < m_pages.size() ? m_pages[m_pageIndex].yStart : 0.0;
    } else {
        m_pageIndex = 0;
        m_scrollY = 0.0;
    }
}

void ReaderView::relayoutSection(int preserveCharOffset) {
    if (!m_book || m_sectionIndex < 0)
        return;
    loadSection(m_sectionIndex, preserveCharOffset, false);
    reportRelocate();
    update();
}

void ReaderView::computePageBreaks() {
    m_pages.clear();
    const LayoutMetrics m = computeMetrics();
    const double pageH = std::max(120.0, m.pageHeight);

    struct Band {
        double top;
        double bottom;
    };

    QVector<Band> lineBands;
    lineBands.reserve(m_runs.size());
    for (const TextRun &r : m_runs) {
        if (r.rect.height() <= 0.5)
            continue;
        const double rTop = r.rect.top();
        const double rBot = r.rect.bottom();
        const double rMid = (rTop + rBot) * 0.5;
        const double rH = rBot - rTop;
        bool mergedIntoLine = false;
        for (int i = lineBands.size() - 1; i >= 0 && i >= lineBands.size() - 6; --i) {
            const double bMid = (lineBands[i].top + lineBands[i].bottom) * 0.5;
            const double bH = lineBands[i].bottom - lineBands[i].top;
            if (std::abs(rMid - bMid) <= std::min(rH, bH) * 0.45) {
                lineBands[i].top = std::min(lineBands[i].top, rTop);
                lineBands[i].bottom = std::max(lineBands[i].bottom, rBot);
                mergedIntoLine = true;
                break;
            }
        }
        if (!mergedIntoLine)
            lineBands.append({rTop, rBot});
    }

    std::sort(lineBands.begin(), lineBands.end(), [](const Band &a, const Band &b) {
        if (std::abs(a.top - b.top) > 0.5)
            return a.top < b.top;
        return a.bottom < b.bottom;
    });
    QVector<Band> mergedLines;
    mergedLines.reserve(lineBands.size());
    for (const Band &b : lineBands) {
        if (!mergedLines.isEmpty()) {
            Band &prev = mergedLines.last();
            const double prevH = prev.bottom - prev.top;
            const double curH = b.bottom - b.top;
            if (prevH <= 15.0 && curH >= 15.0 && b.top <= prev.bottom + 4.0) {
                prev.bottom = std::max(prev.bottom, b.bottom);
                continue;
            }
        }
        mergedLines.append(b);
    }

    QVector<Band> bands = std::move(mergedLines);
    bands.reserve(bands.size() + m_imageRects.size() + m_borderRects.size() * 2);
    for (const QRectF &ir : m_imageRects) {
        if (ir.height() > 0.5)
            bands.append({ir.top(), ir.bottom()});
    }
    const double maxAtomicBoxH = std::min(280.0, pageH * 0.48);
    for (const BorderBand &bb : m_borderRects) {
        const QRectF &br = bb.rect;
        if (br.height() <= maxAtomicBoxH) {
            bands.append({std::max(0.0, br.top() - 1.0), br.bottom() + 1.0});
        } else {
            if (bb.hasTop)
                bands.append({std::max(0.0, br.top() - 1.0), std::min(br.bottom() + 1.0, br.top() + 26.0)});
            if (bb.hasBottom)
                bands.append({std::max(0.0, br.bottom() - 2.0), br.bottom() + 1.0});
        }
    }

    if (bands.isEmpty()) {
        m_pages.append({0.0, std::max(pageH, m_docHeight)});
        return;
    }

    std::sort(bands.begin(), bands.end(), [](const Band &a, const Band &b) {
        if (std::abs(a.top - b.top) > 0.5)
            return a.top < b.top;
        return a.bottom < b.bottom;
    });

    QVector<double> forcedBreaks;
    if (m_doc && m_doc->root()) {
        std::function<void(const litehtml::element::ptr &)> collectBreaks = [&](const litehtml::element::ptr &el) {
            if (!el)
                return;
            const char *st = el->get_attr("style");
            if (st && *st) {
                const QString s = QString::fromUtf8(st).toLower();
                if (s.contains("page-break-before") && s.contains("always")) {
                    const double y = el->get_placement().y;
                    if (y > 4.0)
                        forcedBreaks.append(y);
                } else if (s.contains("break-before") && s.contains("page")) {
                    const double y = el->get_placement().y;
                    if (y > 4.0)
                        forcedBreaks.append(y);
                }
                if ((s.contains("page-break-after") && s.contains("always"))
                    || (s.contains("break-after") && s.contains("page"))) {
                    const auto pl = el->get_placement();
                    const double y = pl.y + pl.height;
                    if (y > 4.0)
                        forcedBreaks.append(y);
                }
            }
            for (const auto &ch : el->children())
                collectBreaks(ch);
        };
        collectBreaks(m_doc->root());
        for (const QString &sel : m_container->breakBeforeSelectors) {
            for (const auto &el : m_doc->root()->select_all(sel.toStdString())) {
                if (el) {
                    const double y = el->get_placement().y;
                    if (y > 4.0)
                        forcedBreaks.append(y);
                }
            }
        }
        for (const QString &sel : m_container->breakAfterSelectors) {
            for (const auto &el : m_doc->root()->select_all(sel.toStdString())) {
                if (el) {
                    const auto pl = el->get_placement();
                    const double y = pl.y + pl.height;
                    if (y > 4.0)
                        forcedBreaks.append(y);
                }
            }
        }
        std::sort(forcedBreaks.begin(), forcedBreaks.end());
    }

    int breakIdx = 0;
    double curStart = 0.0;
    double curEnd = 0.0;
    for (const Band &b : bands) {
        while (breakIdx < forcedBreaks.size() && forcedBreaks[breakIdx] <= curStart + 2.0)
            ++breakIdx;
        if (breakIdx < forcedBreaks.size() && b.top >= forcedBreaks[breakIdx] - 1.0 && curEnd > curStart + 0.5) {
            m_pages.append({curStart, curEnd});
            curStart = b.top;
            curEnd = b.top;
            ++breakIdx;
        }
        if (b.bottom <= curStart + pageH) {
            curEnd = std::max(curEnd, b.bottom);
        } else {
            if (curEnd > curStart + 0.5) {
                m_pages.append({curStart, curEnd});
                curStart = b.top;
            }
            if (b.bottom - curStart > pageH) {
                double y = curStart;
                while (y < b.bottom - 0.5) {
                    const double nextY = std::min(b.bottom, y + pageH);
                    m_pages.append({y, nextY});
                    y = nextY;
                }
                curStart = b.bottom;
                curEnd = b.bottom;
            } else {
                curEnd = b.bottom;
            }
        }
    }
    if (curEnd > curStart + 0.5 || m_pages.isEmpty())
        m_pages.append({curStart, std::max(curEnd, curStart + 1.0)});

    for (int i = 0; i < m_pages.size(); ++i) {
        if (i + 1 < m_pages.size()) {
            const double mid = (m_pages[i].yEnd + m_pages[i + 1].yStart) * 0.5;
            if (m_pages[i + 1].yStart > m_pages[i].yEnd) {
                m_pages[i].yEnd = std::min(m_pages[i].yEnd + 3.0, mid);
                m_pages[i + 1].yStart = std::max(m_pages[i + 1].yStart - 1.0, mid);
            } else {
                m_pages[i].yEnd = m_pages[i + 1].yStart;
            }
        } else {
            m_pages[i].yEnd += 3.0;
        }
    }
}

QImage ReaderView::captureFrame() {
    const double dpr = devicePixelRatioF();
    const int pw = std::max(1, static_cast<int>(std::round(width() * dpr)));
    const int ph = std::max(1, static_cast<int>(std::round(height() * dpr)));
    QImage img(pw, ph, QImage::Format_ARGB32_Premultiplied);
    img.setDevicePixelRatio(dpr);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);
    renderCurrentFrame(&p);
    return img;
}

void ReaderView::stopTransition() {
    if (m_transitionActive) {
        m_transitionAnim.stop();
        m_transitionActive = false;
        m_prevSnapshot = QImage();
        m_nextSnapshot = QImage();
    }
}

void ReaderView::startTransition(int direction, const std::function<void()> &mutate) {
    const QString mode = m_backend ? m_backend->pageTransition() : QStringLiteral("none");
    const bool paginated = !m_backend || m_backend->paginated();
    if (mode == QStringLiteral("none") || !paginated || width() < 32 || height() < 32) {
        mutate();
        reportRelocate();
        update();
        return;
    }

    stopTransition();
    m_prevSnapshot = captureFrame();
    const bool wasTwoPage = computeMetrics().twoPage;
    mutate();
    reportRelocate();
    m_nextSnapshot = captureFrame();

    m_transitionMode = mode;
    m_transitionDir = (m_book && m_book->isRtl()) ? -direction : direction;
    m_transitionTwoPage = wasTwoPage || computeMetrics().twoPage;
    m_transitionProgress = 0.0;
    m_transitionActive = true;

    if (mode == QStringLiteral("fade")) {
        m_transitionAnim.setDuration(180);
        m_transitionAnim.setEasingCurve(QEasingCurve::OutQuad);
    } else if (mode == QStringLiteral("swipe")) {
        m_transitionAnim.setDuration(220);
        m_transitionAnim.setEasingCurve(QEasingCurve::OutCubic);
    } else {
        m_transitionAnim.setDuration(340);
        m_transitionAnim.setEasingCurve(QEasingCurve::OutCubic);
    }
    m_transitionAnim.start();
    update();
}

void ReaderView::navigate(const QString &action) {
    if (!m_book)
        return;
    closeFootnote();
    clearSelection();

    const bool rtl = m_book->isRtl();
    QString norm = action;
    if (action == QStringLiteral("left"))
        norm = rtl ? QStringLiteral("next") : QStringLiteral("prev");
    else if (action == QStringLiteral("right"))
        norm = rtl ? QStringLiteral("prev") : QStringLiteral("next");

    if (norm == QStringLiteral("back")) {
        if (m_historyPos > 0) {
            --m_historyPos;
            const HistoryEntry &h = m_history[m_historyPos];
            if (h.cover && !m_coverImage.isNull()) {
                m_showingCover = true;
            } else {
                loadSection(h.section, h.charOffset, false);
            }
            reportRelocate();
            update();
        }
        return;
    }
    if (norm == QStringLiteral("forward")) {
        if (m_historyPos + 1 < m_history.size()) {
            ++m_historyPos;
            const HistoryEntry &h = m_history[m_historyPos];
            if (h.cover && !m_coverImage.isNull()) {
                m_showingCover = true;
            } else {
                loadSection(h.section, h.charOffset, false);
            }
            reportRelocate();
            update();
        }
        return;
    }

    const bool paginated = !m_backend || m_backend->paginated();
    if (m_showingCover) {
        if (norm == QStringLiteral("next")) {
            startTransition(1, [this]() {
                loadSection(m_book->firstLinearSection(), 0, false);
            });
        }
        return;
    }

    if (!paginated) {
        const LayoutMetrics m = computeMetrics();
        const double step = m.pageHeight * 0.85;
        if (norm == QStringLiteral("next")) {
            if (m_scrollY + m.pageHeight < m_docHeight - 2.0) {
                m_scrollY = std::min(m_docHeight - m.pageHeight, m_scrollY + step);
            } else {
                const int nextSec = m_book->nextLinearSection(m_sectionIndex);
                if (nextSec >= 0)
                    loadSection(nextSec, 0, false);
            }
        } else if (norm == QStringLiteral("prev")) {
            if (m_scrollY > 2.0) {
                m_scrollY = std::max(0.0, m_scrollY - step);
            } else {
                const int prevSec = m_book->prevLinearSection(m_sectionIndex);
                if (prevSec >= 0)
                    loadSection(prevSec, 0, true);
                else if (!m_coverImage.isNull())
                    m_showingCover = true;
            }
        }
        reportRelocate();
        update();
        return;
    }

    const LayoutMetrics m = computeMetrics();
    const bool isImgSec = m_sectionIndex >= 0 && m_sectionIndex < m_book->sections().size()
                          && m_book->sections()[m_sectionIndex].isImagePage;
    const int step = m.twoPage ? 2 : 1;
    if (norm == QStringLiteral("next")) {
        if (m_pageIndex + step < m_pages.size()) {
            startTransition(1, [this, step]() {
                m_pageIndex += step;
            });
        } else {
            const int baseSec = (isImgSec && m.twoPage && m_secondImageSection >= 0)
                ? m_secondImageSection : m_sectionIndex;
            const int nextSec = m_book->nextLinearSection(baseSec);
            if (nextSec >= 0) {
                startTransition(1, [this, nextSec]() {
                    loadSection(nextSec, 0, false);
                });
            }
        }
    } else if (norm == QStringLiteral("prev")) {
        if (m_pageIndex > 0) {
            startTransition(-1, [this, step]() {
                m_pageIndex = std::max(0, m_pageIndex - step);
            });
        } else {
            int prevSec = m_book->prevLinearSection(m_sectionIndex);
            if (isImgSec && m.twoPage && prevSec >= 0) {
                const int prevPrev = m_book->prevLinearSection(prevSec);
                if (prevPrev >= 0)
                    prevSec = prevPrev;
            }
            if (prevSec >= 0) {
                startTransition(-1, [this, prevSec]() {
                    loadSection(prevSec, 0, true);
                });
            } else if (!m_coverImage.isNull()) {
                startTransition(-1, [this]() {
                    m_showingCover = true;
                });
            }
        }
    }
}

void ReaderView::goToTarget(const QString &target) {
    if (!m_book || target.isEmpty())
        return;
    stopTransition();
    closeFootnote();
    clearSelection();

    if (target == QLatin1String(COVER_TOKEN)) {
        if (!m_coverImage.isNull()) {
            pushHistory();
            m_showingCover = true;
            pushHistory();
            reportRelocate();
            update();
        }
        return;
    }

    int sec = -1;
    int chStart = 0;
    int chEnd = 0;
    if (parseLocationToken(target, &sec, &chStart, &chEnd)) {
        if (sec >= 0 && sec < m_book->sections().size()) {
            pushHistory();
            const bool needLoad = (sec != m_sectionIndex || m_showingCover);
            if (needLoad)
                loadSection(sec, chStart, false);
            int resolvedStart = chStart;
            if (!m_activeSearchQuery.isEmpty() && !m_searchMatchesInSection.isEmpty() && chEnd > chStart) {
                const bool exactMatch = resolvedStart >= 0
                    && resolvedStart + m_activeSearchQuery.size() <= m_sectionPlainText.size()
                    && m_sectionPlainText.mid(resolvedStart, m_activeSearchQuery.size())
                           .compare(m_activeSearchQuery, Qt::CaseInsensitive) == 0;
                if (!exactMatch) {
                    const int rawLen = std::max(1, static_cast<int>(m_book->sectionPlainText(sec).size()));
                    const int approx = static_cast<int>(std::round(
                        static_cast<double>(chStart) * m_sectionPlainText.size() / rawLen));
                    int bestPos = m_searchMatchesInSection.first().first;
                    int bestDist = std::abs(bestPos - approx);
                    for (const auto &[ms, me] : m_searchMatchesInSection) {
                        const int d = std::abs(ms - approx);
                        if (d < bestDist) {
                            bestDist = d;
                            bestPos = ms;
                        }
                    }
                    resolvedStart = bestPos;
                }
            }
            const LayoutMetrics m = computeMetrics();
            m_pageIndex = pageForCharOffset(resolvedStart);
            if (m.twoPage && (m_pageIndex % 2) == 1)
                --m_pageIndex;
            m_scrollY = m_pageIndex < m_pages.size() ? m_pages[m_pageIndex].yStart : 0.0;
            pushHistory();
            reportRelocate();
            update();
        }
        return;
    }

    QString frag;
    sec = m_book->resolveHrefToSection(target, &frag);
    if (sec >= 0) {
        pushHistory();
        loadSection(sec, 0, false, frag);
        pushHistory();
        reportRelocate();
        update();
    }
}

void ReaderView::goToFraction(double fraction) {
    if (!m_book)
        return;
    stopTransition();
    closeFootnote();
    clearSelection();

    if (!m_coverImage.isNull() && fraction <= 0.0001) {
        m_showingCover = true;
        reportRelocate();
        update();
        return;
    }

    double localFrac = 0.0;
    const int sec = m_book->sectionForFraction(fraction, &localFrac);
    if (sec < 0)
        return;
    if (sec != m_sectionIndex || m_showingCover)
        loadSection(sec, 0, false);

    const LayoutMetrics m = computeMetrics();
    if (!m_pages.isEmpty()) {
        int pg = std::clamp(static_cast<int>(std::floor(localFrac * m_pages.size())),
                            0, static_cast<int>(m_pages.size()) - 1);
        if (m.twoPage && (pg % 2) == 1)
            --pg;
        m_pageIndex = pg;
    }
    m_scrollY = std::clamp(localFrac * std::max(0.0, m_docHeight - m.pageHeight),
                           0.0, std::max(0.0, m_docHeight - m.pageHeight));
    reportRelocate();
    update();
}

void ReaderView::runSearch(const QString &query) {
    m_activeSearchQuery = query.trimmed();
    m_searchMatchesInSection.clear();
    if (!m_book || !m_backend || m_activeSearchQuery.isEmpty()) {
        if (m_backend)
            m_backend->onSearchResultBatch(QStringLiteral("[]"), true);
        update();
        return;
    }

    const QString lowerQ = m_activeSearchQuery.toLower();
    QJsonArray results;
    for (int i = 0; i < m_book->sections().size() && results.size() < 200; ++i) {
        if (!m_book->sections()[i].linear || m_book->sections()[i].isImagePage)
            continue;
        const QString plain = (i == m_sectionIndex && !m_sectionPlainText.isEmpty())
            ? m_sectionPlainText
            : m_book->sectionPlainText(i);
        const QString lower = plain.toLower();
        const QString chapter = m_book->sectionTitleFor(i);
        qsizetype pos = 0;
        while ((pos = lower.indexOf(lowerQ, pos)) >= 0 && results.size() < 200) {
            const qsizetype exStart = std::max<qsizetype>(0, pos - 36);
            const qsizetype exEnd = std::min<qsizetype>(plain.size(), pos + lowerQ.size() + 64);
            QString excerpt = plain.mid(exStart, exEnd - exStart).simplified();
            if (exStart > 0)
                excerpt.prepend(QStringLiteral("…"));
            if (exEnd < plain.size())
                excerpt.append(QStringLiteral("…"));
            QJsonObject item;
            item.insert(QStringLiteral("cfi"), makeHighlightToken(i, static_cast<int>(pos), static_cast<int>(pos + lowerQ.size())));
            item.insert(QStringLiteral("label"), chapter);
            item.insert(QStringLiteral("excerpt"), excerpt);
            results.append(item);
            if (i == m_sectionIndex)
                m_searchMatchesInSection.append({static_cast<int>(pos), static_cast<int>(pos + lowerQ.size())});
            pos += lowerQ.size();
        }
    }

    m_backend->onSearchResultBatch(QString::fromUtf8(QJsonDocument(results).toJson(QJsonDocument::Compact)), true);
    update();
}

void ReaderView::clearSearch() {
    m_activeSearchQuery.clear();
    m_searchMatchesInSection.clear();
    update();
}

void ReaderView::syncHighlights() {
    m_highlights.clear();
    m_legacyHighlights.clear();
    if (!m_backend)
        return;
    for (const QVariant &entry : m_backend->highlights()) {
        const QVariantMap map = entry.toMap();
        const QString cfi = map.value(QStringLiteral("cfi")).toString();
        const QString color = map.value(QStringLiteral("color")).toString();
        const bool hasNote = !map.value(QStringLiteral("note")).toString().trimmed().isEmpty();
        const QString txt = map.value(QStringLiteral("text")).toString().simplified();
        const QString prefix = map.value(QStringLiteral("prefix")).toString().simplified();
        const QString suffix = map.value(QStringLiteral("suffix")).toString().simplified();
        int sec = -1;
        int start = 0;
        int end = 0;
        if (parseLocationToken(cfi, &sec, &start, &end) && end > start) {
            m_highlights.append({cfi, sec, start, end, color, hasNote, txt, prefix, suffix});
        } else if (!txt.isEmpty()) {
            m_legacyHighlights.append({
                cfi, txt, color, hasNote,
                map.value(QStringLiteral("progress"), -1.0).toDouble()
            });
        }
    }
    resolveLegacyHighlightsForCurrentSection();
}

void ReaderView::resolveLegacyHighlightsForCurrentSection() {
    if (m_sectionIndex < 0 || m_sectionPlainText.isEmpty())
        return;

    bool needNorm = !m_legacyHighlights.isEmpty();
    if (!needNorm) {
        for (const HighlightSpan &hl : m_highlights) {
            if (hl.section == m_sectionIndex && !hl.text.isEmpty()
                && extractRangeText(hl.charStart, hl.charEnd).compare(hl.text, Qt::CaseInsensitive) != 0) {
                needNorm = true;
                break;
            }
        }
    }
    if (!needNorm)
        return;

    QString normPlain;
    QVector<int> origIdx;
    normPlain.reserve(m_sectionPlainText.size());
    origIdx.reserve(m_sectionPlainText.size());
    bool prevSpace = false;
    for (int i = 0; i < m_sectionPlainText.size(); ++i) {
        const QChar ch = m_sectionPlainText[i];
        if (ch.isSpace()) {
            if (!prevSpace && !normPlain.isEmpty()) {
                normPlain.append(' ');
                origIdx.append(i);
                prevSpace = true;
            }
        } else {
            normPlain.append(ch.toLower());
            origIdx.append(i);
            prevSpace = false;
        }
    }

    auto findBestMatch = [&](const QString &text, const QString &prefix, const QString &suffix,
                             int hintStart, int *startOut, int *endOut) -> bool {
        const QString needle = text.simplified().toLower();
        if (needle.isEmpty())
            return false;
        const QString pfx = prefix.simplified().toLower();
        const QString sfx = suffix.simplified().toLower();
        qsizetype pos = 0;
        double bestScore = -1e18;
        int bestS = -1;
        int bestE = -1;
        while ((pos = normPlain.indexOf(needle, pos)) >= 0) {
            if (pos + needle.size() <= origIdx.size()) {
                double score = 0.0;
                if (!pfx.isEmpty()) {
                    const qsizetype pEnd = (pos > 0 && normPlain[pos - 1] == ' ') ? (pos - 1) : pos;
                    if (pEnd >= pfx.size() && QStringView(normPlain).mid(pEnd - pfx.size(), pfx.size()) == pfx)
                        score += 1000.0;
                }
                if (!sfx.isEmpty()) {
                    qsizetype sStart = pos + needle.size();
                    if (sStart < normPlain.size() && normPlain[sStart] == ' ')
                        ++sStart;
                    if (sStart + sfx.size() <= normPlain.size()
                        && QStringView(normPlain).mid(sStart, sfx.size()) == sfx)
                        score += 1000.0;
                }
                const int origS = origIdx[static_cast<int>(pos)];
                const int origE = origIdx[static_cast<int>(pos + needle.size() - 1)] + 1;
                if (hintStart >= 0)
                    score -= std::abs(origS - hintStart) * 0.0001;
                if (origE > origS && score > bestScore) {
                    bestScore = score;
                    bestS = origS;
                    bestE = origE;
                }
            }
            pos += 1;
        }
        if (bestS >= 0 && bestE > bestS) {
            *startOut = bestS;
            *endOut = bestE;
            return true;
        }
        return false;
    };

    for (HighlightSpan &hl : m_highlights) {
        if (hl.section != m_sectionIndex || hl.text.isEmpty())
            continue;
        if (extractRangeText(hl.charStart, hl.charEnd).compare(hl.text, Qt::CaseInsensitive) == 0)
            continue;
        int newS = 0;
        int newE = 0;
        if (findBestMatch(hl.text, hl.prefix, hl.suffix, hl.charStart, &newS, &newE)) {
            hl.charStart = newS;
            hl.charEnd = newE;
        }
    }

    for (const LegacyHighlight &lh : m_legacyHighlights) {
        bool already = false;
        for (const HighlightSpan &existing : m_highlights) {
            if (existing.cfi == lh.cfi && existing.section == m_sectionIndex) {
                already = true;
                break;
            }
        }
        if (already)
            continue;
        int start = 0;
        int end = 0;
        if (findBestMatch(lh.text, QString(), QString(), -1, &start, &end))
            m_highlights.append({lh.cfi, m_sectionIndex, start, end, lh.color, lh.hasNote, lh.text, QString(), QString()});
    }
}

void ReaderView::clearSelection() {
    const bool had = (m_selAnchor >= 0 && m_selActive >= 0 && m_selAnchor != m_selActive);
    m_dragging = false;
    m_selAnchor = -1;
    m_selActive = -1;
    if (had) {
        if (m_backend)
            m_backend->onSelectionCleared();
        update();
    }
}

void ReaderView::pushHistory() {
    HistoryEntry cur{m_showingCover, std::max(0, m_sectionIndex), currentTopCharOffset()};
    if (m_historyPos >= 0 && m_historyPos < m_history.size()) {
        const HistoryEntry &prev = m_history[m_historyPos];
        if (prev.cover == cur.cover && prev.section == cur.section && prev.charOffset == cur.charOffset)
            return;
        m_history.resize(m_historyPos + 1);
    }
    m_history.append(cur);
    m_historyPos = m_history.size() - 1;
}

int ReaderView::currentTopCharOffset() const {
    if (m_showingCover || m_runs.isEmpty())
        return 0;
    const bool paginated = !m_backend || m_backend->paginated();
    const double topY = paginated
        ? (m_pageIndex >= 0 && m_pageIndex < m_pages.size() ? m_pages[m_pageIndex].yStart : 0.0)
        : m_scrollY;
    for (const TextRun &r : m_runs) {
        if (r.rect.bottom() >= topY - 1.0)
            return r.charStart;
    }
    return 0;
}

int ReaderView::pageForCharOffset(int charOffset) const {
    if (m_pages.isEmpty())
        return 0;
    for (const TextRun &r : m_runs) {
        if (r.charEnd > charOffset)
            return pageForY(r.rect.top());
    }
    return 0;
}

int ReaderView::pageForY(double y) const {
    if (m_pages.isEmpty())
        return 0;
    for (int i = 0; i < m_pages.size(); ++i) {
        if (y < m_pages[i].yEnd - 0.5)
            return i;
    }
    return m_pages.size() - 1;
}

int ReaderView::estimatedPagesForSection(int secIdx, const LayoutMetrics &m) const {
    if (!m_book || secIdx < 0 || secIdx >= m_book->sections().size())
        return 1;
    const BookSection &sec = m_book->sections()[secIdx];
    if (!sec.linear)
        return 0;
    if (sec.isImagePage || sec.fixedLayout)
        return 1;
    const double fontSize = m_backend ? static_cast<double>(m_backend->fontSize()) : 19.0;
    const QString spacing = m_backend ? m_backend->lineSpacing() : QStringLiteral("normal");
    const double lh = spacing == QStringLiteral("tight") ? 1.35
                    : spacing == QStringLiteral("wide")  ? 1.9
                                                         : 1.6;
    const double charsPerLine = std::max(12.0, m.colWidth / (fontSize * 0.55));
    const double linesPerPage = std::max(4.0, m.pageHeight / (fontSize * lh));
    const double bytesPerPage = std::max(300.0, charsPerLine * linesPerPage * 1.02);
    return std::max(1, static_cast<int>(std::ceil(sec.estimatedSize / bytesPerPage)));
}

void ReaderView::reportRelocate() {
    if (!m_backend || !m_book)
        return;
    const bool canBack = m_historyPos > 0;
    const bool canFwd = m_historyPos >= 0 && m_historyPos + 1 < m_history.size();
    if (m_showingCover) {
        m_backend->onRelocate(QString::fromLatin1(COVER_TOKEN), 0.0, QString(),
                              QStringLiteral("0"), canBack, canFwd);
        return;
    }

    const int charOff = currentTopCharOffset();
    const QString token = makeLocationToken(m_sectionIndex, charOff);
    const LayoutMetrics m = computeMetrics();
    const bool paginated = m_backend->paginated();
    const int secPages = std::max(1, static_cast<int>(m_pages.size()));
    const bool isLastSection = m_book->nextLinearSection(m_sectionIndex) < 0;
    const bool isLastImageSpread = !m_secondImagePage.isNull()
        && m_secondImageSection >= 0
        && m_book->nextLinearSection(m_secondImageSection) < 0;
    double localFrac = 0.0;
    if (paginated && !m_pages.isEmpty()) {
        if (isLastSection) {
            const int lastStartIdx = m.twoPage ? ((secPages - 1) & ~1) : (secPages - 1);
            localFrac = lastStartIdx > 0
                ? std::clamp(static_cast<double>(m_pageIndex) / lastStartIdx, 0.0, 1.0)
                : 1.0;
        } else {
            localFrac = static_cast<double>(m_pageIndex) / secPages;
        }
    } else {
        const double maxScroll = m_docHeight - m.pageHeight;
        if (maxScroll <= 1.0)
            localFrac = isLastSection ? 1.0 : 0.0;
        else
            localFrac = std::clamp(m_scrollY / maxScroll, 0.0, 1.0);
    }
    const double totalFrac = isLastImageSpread
        ? 1.0
        : std::clamp(m_book->sectionStartFraction(m_sectionIndex)
                         + m_book->sectionWeight(m_sectionIndex) * localFrac,
                     0.0, 1.0);
    int linearCount = 0;
    int pagesBefore = 0;
    int totalPages = 0;
    for (int i = 0; i < m_book->sections().size(); ++i) {
        if (m_book->sections()[i].linear)
            ++linearCount;
        const int p = estimatedPagesForSection(i, m);
        if (i < m_sectionIndex)
            pagesBefore += p;
        totalPages += p;
    }
    const bool singleLinearReflow = (linearCount == 1)
        && m_sectionIndex >= 0 && m_sectionIndex < m_book->sections().size()
        && !m_book->sections()[m_sectionIndex].isImagePage
        && !m_book->sections()[m_sectionIndex].fixedLayout;
    if (singleLinearReflow) {
        pagesBefore = 0;
        totalPages = secPages;
    }
    const int pageInSec = paginated
        ? std::clamp(m_pageIndex, 0, secPages - 1)
        : std::clamp(static_cast<int>(std::floor(localFrac * secPages)), 0, secPages - 1);
    const bool showingPair = paginated && m.twoPage
        && ((pageInSec + 1 < secPages) || !m_secondImagePage.isNull());
    int curPage = 1;
    int curPageEnd = 1;
    const int safeTotal = std::max(1, totalPages);
    if (singleLinearReflow
        || (m_sectionIndex >= 0 && m_sectionIndex < m_book->sections().size()
            && (m_book->sections()[m_sectionIndex].isImagePage || m_book->sections()[m_sectionIndex].fixedLayout))) {
        curPage = std::clamp(pagesBefore + pageInSec + 1, 1, safeTotal);
        curPageEnd = showingPair ? std::min(safeTotal, curPage + 1) : curPage;
    } else {
        const int estSecPages = std::max(1, estimatedPagesForSection(m_sectionIndex, m));
        const bool atEndOfBook = isLastSection && (showingPair ? (pageInSec + 1 >= secPages - 1) : (pageInSec >= secPages - 1));
        if (atEndOfBook) {
            curPageEnd = safeTotal;
            curPage = (showingPair && safeTotal > 1) ? (safeTotal - 1) : safeTotal;
        } else {
            const int mapped = secPages > 1
                ? std::clamp(static_cast<int>(std::floor(static_cast<double>(pageInSec) * estSecPages / secPages)),
                             0, estSecPages - 1)
                : 0;
            curPage = std::clamp(pagesBefore + mapped + 1, 1, safeTotal);
            curPageEnd = showingPair ? std::min(safeTotal, curPage + 1) : curPage;
        }
    }
    QString label;
    if (totalPages > 0) {
        label = curPageEnd > curPage
            ? QStringLiteral("%1–%2 / %3").arg(curPage).arg(curPageEnd).arg(totalPages)
            : QStringLiteral("%1 / %2").arg(curPage).arg(totalPages);
    }
    m_backend->onRelocate(token, totalFrac, m_book->sectionTitleFor(m_sectionIndex),
                          label, canBack, canFwd);
}

QVector<QRectF> ReaderView::rectsForCharRange(int charStart, int charEnd) const {
    if (charEnd <= charStart)
        return {};
    QVector<QRectF> raw;
    for (const TextRun &r : m_runs) {
        if (r.charEnd <= charStart)
            continue;
        if (r.charStart >= charEnd)
            break;
        const int s = std::max(r.charStart, charStart) - r.charStart;
        const int e = std::min(r.charEnd, charEnd) - r.charStart;
        if (e <= s)
            continue;
        if (s == 0 && e == r.text.size()) {
            raw.append(r.rect);
        } else {
            const QFontMetricsF metrics(r.font);
            const double x0 = r.rect.left() + metrics.horizontalAdvance(r.text.left(s));
            const double x1 = r.rect.left() + metrics.horizontalAdvance(r.text.left(e));
            raw.append(QRectF(x0, r.rect.top(), std::max(1.0, x1 - x0), r.rect.height()));
        }
    }
    return mergeLineRects(raw);
}

bool ReaderView::fixedLayoutTransform(QPointF *offsetOut, double *scaleOut) const {
    if (!m_fixedSection || m_fixedSize.width() <= 0.0 || m_fixedSize.height() <= 0.0)
        return false;
    const double pad = 16.0;
    const double availW = std::max(1.0, width() - pad * 2.0);
    const double availH = std::max(1.0, height() - pad * 2.0);
    const double scale = std::min(availW / m_fixedSize.width(), availH / m_fixedSize.height());
    const double ox = (width() - m_fixedSize.width() * scale) * 0.5;
    const double oy = (height() - m_fixedSize.height() * scale) * 0.5;
    if (offsetOut)
        *offsetOut = QPointF(ox, oy);
    if (scaleOut)
        *scaleOut = scale;
    return true;
}

bool ReaderView::canvasToDoc(const QPointF &canvasPt, QPointF *docPtOut, int *slotOut) const {
    if (!m_doc || m_showingCover)
        return false;
    if (m_fixedSection) {
        QPointF off;
        double sc = 1.0;
        if (fixedLayoutTransform(&off, &sc) && sc > 1e-6) {
            if (docPtOut)
                *docPtOut = QPointF((canvasPt.x() - off.x()) / sc, (canvasPt.y() - off.y()) / sc);
            if (slotOut)
                *slotOut = 0;
            return true;
        }
    }
    const LayoutMetrics m = computeMetrics();
    const bool paginated = !m_backend || m_backend->paginated();
    if (!paginated) {
        if (docPtOut)
            *docPtOut = QPointF(canvasPt.x() - m.leftColX, canvasPt.y() - m.padY + m_scrollY);
        if (slotOut)
            *slotOut = 0;
        return true;
    }

    if (m.twoPage) {
        const double splitX = (m.leftColX + m.colWidth + m.rightColX) * 0.5;
        if (canvasPt.x() >= splitX && m_pageIndex + 1 < m_pages.size()) {
            const PageSlice &pg = m_pages[m_pageIndex + 1];
            if (docPtOut)
                *docPtOut = QPointF(canvasPt.x() - m.rightColX, canvasPt.y() - m.padY + pg.yStart);
            if (slotOut)
                *slotOut = 1;
            return true;
        }
    }
    if (m_pageIndex >= 0 && m_pageIndex < m_pages.size()) {
        const PageSlice &pg = m_pages[m_pageIndex];
        if (docPtOut)
            *docPtOut = QPointF(canvasPt.x() - m.leftColX, canvasPt.y() - m.padY + pg.yStart);
        if (slotOut)
            *slotOut = 0;
        return true;
    }
    return false;
}

QRectF ReaderView::docRectToCanvas(const QRectF &docRect, int slot) const {
    if (m_fixedSection) {
        QPointF off;
        double sc = 1.0;
        if (fixedLayoutTransform(&off, &sc))
            return QRectF(off.x() + docRect.x() * sc, off.y() + docRect.y() * sc,
                          docRect.width() * sc, docRect.height() * sc);
    }
    const LayoutMetrics m = computeMetrics();
    const bool paginated = !m_backend || m_backend->paginated();
    if (!paginated)
        return docRect.translated(m.leftColX, m.padY - m_scrollY);
    const int pgIdx = m_pageIndex + slot;
    if (pgIdx < 0 || pgIdx >= m_pages.size())
        return {};
    const double colX = (slot == 1 && m.twoPage) ? m.rightColX : m.leftColX;
    return docRect.translated(colX, m.padY - m_pages[pgIdx].yStart);
}

int ReaderView::charOffsetAtDocPoint(const QPointF &docPt) const {
    if (m_runs.isEmpty())
        return -1;
    const TextRun *best = nullptr;
    double bestDist = 1e18;
    for (const TextRun &r : m_runs) {
        const double dy = docPt.y() < r.rect.top() ? (r.rect.top() - docPt.y())
                        : docPt.y() > r.rect.bottom() ? (docPt.y() - r.rect.bottom())
                                                      : 0.0;
        const double dx = docPt.x() < r.rect.left() ? (r.rect.left() - docPt.x())
                        : docPt.x() > r.rect.right() ? (docPt.x() - r.rect.right())
                                                     : 0.0;
        const double d = dy * 1000.0 + dx;
        if (d < bestDist) {
            bestDist = d;
            best = &r;
        }
    }
    if (!best)
        return -1;
    if (docPt.x() <= best->rect.left())
        return best->charStart;
    if (docPt.x() >= best->rect.right())
        return best->charEnd;
    const QFontMetricsF metrics(best->font);
    const double relX = docPt.x() - best->rect.left();
    for (int i = 1; i <= best->text.size(); ++i) {
        const double w = metrics.horizontalAdvance(best->text.left(i));
        if (w >= relX) {
            const double prevW = metrics.horizontalAdvance(best->text.left(i - 1));
            return best->charStart + ((relX - prevW) < (w - relX) ? (i - 1) : i);
        }
    }
    return best->charEnd;
}

QRectF ReaderView::selectionCanvasBox(int charStart, int charEnd) const {
    const QVector<QRectF> docRects = rectsForCharRange(charStart, charEnd);
    if (docRects.isEmpty())
        return QRectF(width() * 0.5, height() * 0.3, 0, 0);
    const LayoutMetrics m = computeMetrics();
    const bool paginated = !m_backend || m_backend->paginated();

    QVector<QRectF> canvasRects;
    for (const QRectF &dr : docRects) {
        if (!paginated) {
            const QRectF cr = docRectToCanvas(dr, 0);
            if (cr.bottom() > 0 && cr.top() < height())
                canvasRects.append(cr);
            continue;
        }
        const int slotsCount = m.twoPage ? 2 : 1;
        for (int s = 0; s < slotsCount; ++s) {
            const int pgIdx = m_pageIndex + s;
            if (pgIdx >= m_pages.size())
                continue;
            const PageSlice &pg = m_pages[pgIdx];
            if (dr.bottom() > pg.yStart + 0.5 && dr.top() < pg.yEnd - 0.5)
                canvasRects.append(docRectToCanvas(dr, s));
        }
    }
    if (canvasRects.isEmpty())
        return docRectToCanvas(docRects.first(), 0);

    QRectF uni = canvasRects.first();
    for (const QRectF &r : canvasRects)
        uni = uni.united(r);
    if (uni.width() > width() * 0.55)
        return canvasRects.first();
    return uni;
}

QRectF ReaderView::canvasRectForText(const QString &needle) const {
    if (needle.isEmpty() || m_showingCover || m_sectionPlainText.isEmpty())
        return {};
    const qsizetype idx = m_sectionPlainText.indexOf(needle);
    if (idx < 0)
        return {};
    const QVector<QRectF> docRects = rectsForCharRange(static_cast<int>(idx), static_cast<int>(idx + needle.size()));
    if (docRects.isEmpty())
        return {};
    const LayoutMetrics m = computeMetrics();
    const bool paginated = !m_backend || m_backend->paginated();
    for (const QRectF &dr : docRects) {
        if (!paginated) {
            if (dr.bottom() > m_scrollY + 0.5 && dr.top() < m_scrollY + m.pageHeight - 0.5)
                return docRectToCanvas(dr, 0);
            continue;
        }
        const int slotsCount = m.twoPage ? 2 : 1;
        for (int s = 0; s < slotsCount; ++s) {
            const int pgIdx = m_pageIndex + s;
            if (pgIdx >= m_pages.size())
                continue;
            const PageSlice &pg = m_pages[pgIdx];
            if (dr.bottom() > pg.yStart + 0.5 && dr.top() < pg.yEnd - 0.5)
                return docRectToCanvas(dr, s);
        }
    }
    return {};
}

QRectF ReaderView::firstImageCanvasRect() const {
    if (m_showingCover)
        return {};
    if (!m_currentImagePage.isNull()) {
        const double pad = 16.0;
        const QRectF avail(pad, pad, std::max(1.0, width() - pad * 2.0), std::max(1.0, height() - pad * 2.0));
        QSizeF sz(m_currentImagePage.size());
        sz.scale(avail.size(), Qt::KeepAspectRatio);
        return QRectF(avail.center().x() - sz.width() * 0.5,
                      avail.center().y() - sz.height() * 0.5,
                      sz.width(), sz.height());
    }
    if (m_imageRects.isEmpty())
        return {};
    return docRectToCanvas(m_imageRects.first(), 0);
}

QString ReaderView::extractRangeText(int charStart, int charEnd) const {
    const int s = std::clamp(charStart, 0, static_cast<int>(m_sectionPlainText.size()));
    const int e = std::clamp(charEnd, s, static_cast<int>(m_sectionPlainText.size()));
    return m_sectionPlainText.mid(s, e - s).simplified();
}

QString ReaderView::hitTestHighlight(const QPointF &docPt, QRectF *boxOut) const {
    for (int i = m_highlights.size() - 1; i >= 0; --i) {
        const HighlightSpan &hl = m_highlights[i];
        if (hl.section != m_sectionIndex)
            continue;
        const QVector<QRectF> rects = rectsForCharRange(hl.charStart, hl.charEnd);
        for (const QRectF &r : rects) {
            if (r.contains(docPt)) {
                if (boxOut)
                    *boxOut = selectionCanvasBox(hl.charStart, hl.charEnd);
                return hl.cfi;
            }
        }
    }
    return {};
}

void ReaderView::handleAnchorActivated(const QString &url, bool isNoteRef) {
    if (!m_book || url.isEmpty())
        return;
    if (url.startsWith("http://") || url.startsWith("https://") || url.startsWith("mailto:")) {
        QDesktopServices::openUrl(QUrl(url));
        return;
    }

    const QString baseDir = (m_sectionIndex >= 0 && m_sectionIndex < m_book->sections().size())
        ? m_book->sections()[m_sectionIndex].baseDir : QString();
    QString targetPath;
    QString frag;
    if (url.startsWith('#')) {
        frag = url.mid(1);
        targetPath = m_book->sections()[m_sectionIndex].href;
    } else {
        frag = url.contains('#') ? url.section('#', 1) : QString();
        targetPath = Book::resolveRelativePath(baseDir, url.section('#', 0, 0));
    }

    if (isNoteRef && !frag.isEmpty()) {
        const QString fb2Note = m_book->footnoteHtml(frag);
        if (!fb2Note.isEmpty()) {
            m_footnoteText = Book::stripHtmlToPlainText(fb2Note);
            emit footnoteChanged();
            return;
        }
        if (m_doc && m_doc->root() && targetPath == m_book->sections()[m_sectionIndex].href) {
            auto el = m_doc->root()->select_one("#" + frag.toStdString());
            if (el) {
                litehtml::string txt;
                el->get_text(txt);
                const QString noteText = QString::fromStdString(txt).simplified();
                if (!noteText.isEmpty()) {
                    m_footnoteText = noteText;
                    emit footnoteChanged();
                    return;
                }
            }
        }
        const int targetSec = m_book->resolveHrefToSection(targetPath);
        if (targetSec >= 0) {
            const QString crossNote = m_book->extractFootnoteFromSection(targetSec, frag);
            if (!crossNote.isEmpty()) {
                m_footnoteText = crossNote;
                emit footnoteChanged();
                return;
            }
        }
    }

    const QString fullHref = frag.isEmpty() ? targetPath : (targetPath + "#" + frag);
    goToTarget(fullHref);
}

void ReaderView::mousePressEvent(QMouseEvent *event) {
    if (event->button() != Qt::LeftButton || !m_book)
        return;
    m_justDoubleClicked = false;
    closeFootnote();
    m_pressCanvasPos = event->position();
    clearSelection();

    QPointF docPt;
    if (!canvasToDoc(event->position(), &docPt, nullptr))
        return;

    const int off = charOffsetAtDocPoint(docPt);
    if (off >= 0) {
        m_dragging = true;
        m_selAnchor = off;
        m_selActive = off;
    }
    event->accept();
}

void ReaderView::mouseMoveEvent(QMouseEvent *event) {
    if (!m_doc || m_showingCover) {
        setCursor(Qt::ArrowCursor);
        return;
    }
    QPointF docPt;
    if (!canvasToDoc(event->position(), &docPt, nullptr)) {
        setCursor(Qt::ArrowCursor);
        return;
    }
    if (m_dragging) {
        const int off = charOffsetAtDocPoint(docPt);
        if (off >= 0 && off != m_selActive) {
            m_selActive = off;
            update();
        }
        event->accept();
        return;
    }
    litehtml::position::vector redraw;
    m_doc->on_mouse_over(static_cast<litehtml::pixel_t>(docPt.x()),
                         static_cast<litehtml::pixel_t>(docPt.y()),
                         static_cast<litehtml::pixel_t>(docPt.x()),
                         static_cast<litehtml::pixel_t>(docPt.y()), redraw);
    if (m_container->hoverLink || !hitTestHighlight(docPt, nullptr).isEmpty())
        setCursor(Qt::PointingHandCursor);
    else
        setCursor(Qt::IBeamCursor);
}

void ReaderView::mouseReleaseEvent(QMouseEvent *event) {
    if (event->button() != Qt::LeftButton)
        return;
    if (m_justDoubleClicked) {
        m_justDoubleClicked = false;
        m_dragging = false;
        event->accept();
        return;
    }
    const bool wasDragging = m_dragging;
    m_dragging = false;

    const double moved = QLineF(m_pressCanvasPos, event->position()).length();
    if (wasDragging && m_selAnchor >= 0 && m_selActive >= 0 && m_selAnchor != m_selActive && moved > 4.0) {
        const int s = std::min(m_selAnchor, m_selActive);
        const int e = std::max(m_selAnchor, m_selActive);
        const QString text = extractRangeText(s, e);
        if (!text.isEmpty() && m_backend && m_book) {
            const QRectF box = selectionCanvasBox(s, e);
            const double frac = m_backend->progress();
            const QString pfx = extractRangeText(std::max(0, s - 32), s);
            const QString sfx = extractRangeText(e, std::min<int>(m_sectionPlainText.size(), e + 32));
            m_backend->onTextSelected(makeHighlightToken(m_sectionIndex, s, e), text,
                                      m_book->sectionTitleFor(m_sectionIndex), frac,
                                      box.x(), box.y(), box.width(), box.height(), pfx, sfx);
            update();
            event->accept();
            return;
        }
    }

    clearSelection();
    QPointF docPt;
    if (!canvasToDoc(event->position(), &docPt, nullptr))
        return;

    if (m_doc) {
        m_container->clickedUrl.clear();
        m_container->clickedNoteRef = false;
        litehtml::position::vector redraw;
        m_doc->on_lbutton_down(static_cast<litehtml::pixel_t>(docPt.x()),
                               static_cast<litehtml::pixel_t>(docPt.y()),
                               static_cast<litehtml::pixel_t>(docPt.x()),
                               static_cast<litehtml::pixel_t>(docPt.y()), redraw);
        m_doc->on_lbutton_up(static_cast<litehtml::pixel_t>(docPt.x()),
                             static_cast<litehtml::pixel_t>(docPt.y()),
                             static_cast<litehtml::pixel_t>(docPt.x()),
                             static_cast<litehtml::pixel_t>(docPt.y()), redraw);
        if (!m_container->clickedUrl.isEmpty()) {
            handleAnchorActivated(m_container->clickedUrl, m_container->clickedNoteRef);
            event->accept();
            return;
        }
    }

    QRectF hlBox;
    const QString hitCfi = hitTestHighlight(docPt, &hlBox);
    if (!hitCfi.isEmpty() && m_backend)
        m_backend->onHighlightActivated(hitCfi, hlBox.x(), hlBox.y(), hlBox.width(), hlBox.height());

    event->accept();
}

void ReaderView::mouseDoubleClickEvent(QMouseEvent *event) {
    if (event->button() != Qt::LeftButton || !m_book || !m_doc)
        return;
    QPointF docPt;
    if (!canvasToDoc(event->position(), &docPt, nullptr))
        return;
    const int off = charOffsetAtDocPoint(docPt);
    if (off < 0 || off >= m_sectionPlainText.size())
        return;

    int s = off;
    int e = off;
    while (s > 0 && (m_sectionPlainText[s - 1].isLetterOrNumber() || m_sectionPlainText[s - 1] == '\''))
        --s;
    while (e < m_sectionPlainText.size() && (m_sectionPlainText[e].isLetterOrNumber() || m_sectionPlainText[e] == '\''))
        ++e;
    if (e <= s)
        return;

    m_justDoubleClicked = true;
    m_dragging = false;
    m_selAnchor = s;
    m_selActive = e;
    const QString text = extractRangeText(s, e);
    if (!text.isEmpty() && m_backend) {
        const QRectF box = selectionCanvasBox(s, e);
        const QString pfx = extractRangeText(std::max(0, s - 32), s);
        const QString sfx = extractRangeText(e, std::min<int>(m_sectionPlainText.size(), e + 32));
        m_backend->onTextSelected(makeHighlightToken(m_sectionIndex, s, e), text,
                                  m_book->sectionTitleFor(m_sectionIndex), m_backend->progress(),
                                  box.x(), box.y(), box.width(), box.height(), pfx, sfx);
    }
    update();
    event->accept();
}

void ReaderView::wheelEvent(QWheelEvent *event) {
    if (!m_book)
        return;
    const QPoint deg = event->angleDelta();
    const int delta = std::abs(deg.x()) > std::abs(deg.y()) ? deg.x() : deg.y();
    if (delta == 0)
        return;

    const bool paginated = !m_backend || m_backend->paginated();
    if (!paginated && !m_showingCover) {
        clearSelection();
        const LayoutMetrics m = computeMetrics();
        const double maxScroll = std::max(0.0, m_docHeight - m.pageHeight);
        m_scrollY = std::clamp(m_scrollY - delta * 0.6, 0.0, maxScroll);
        reportRelocate();
        update();
        event->accept();
        return;
    }

    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (now - m_lastWheelMs < 140) {
        event->accept();
        return;
    }
    m_lastWheelMs = now;
    if (delta < 0)
        navigate(QStringLiteral("next"));
    else
        navigate(QStringLiteral("prev"));
    event->accept();
}

void ReaderView::paintColumn(QPainter *painter, double colX, double padY,
                             double yStart, double yEnd, double colW) {
    if (!m_doc)
        return;
    const double sliceH = std::max(0.0, yEnd - yStart);
    if (sliceH <= 0.5)
        return;

    painter->save();
    painter->setClipRect(QRectF(colX - 16.0, padY, colW + 20.0, sliceH));
    painter->translate(colX, padY - yStart);

    const bool light = m_theme && m_theme->light();
    const double hlAlpha = light ? 0.34 : 0.28;

    if (!m_searchMatchesInSection.isEmpty()) {
        QColor accent = m_theme ? m_theme->accent() : QColor("#ffd60a");
        accent.setAlphaF(0.32);
        painter->setPen(Qt::NoPen);
        painter->setBrush(accent);
        for (const auto &[s, e] : m_searchMatchesInSection) {
            for (const QRectF &r : rectsForCharRange(s, e)) {
                if (r.bottom() >= yStart && r.top() <= yEnd)
                    painter->drawRoundedRect(r, 2.0, 2.0);
            }
        }
    }

    for (const HighlightSpan &hl : m_highlights) {
        if (hl.section != m_sectionIndex)
            continue;
        const QColor base = highlightQColor(hl.color);
        QColor fill = base;
        fill.setAlphaF(hlAlpha);
        QColor bar = base;
        bar.setAlphaF(0.92);
        painter->setPen(Qt::NoPen);
        for (const QRectF &r : rectsForCharRange(hl.charStart, hl.charEnd)) {
            if (r.bottom() < yStart || r.top() > yEnd)
                continue;
            painter->setBrush(fill);
            painter->drawRoundedRect(r, 2.0, 2.0);
            if (hl.hasNote) {
                painter->setBrush(bar);
                painter->drawRoundedRect(QRectF(r.left(), r.bottom() - 2.0, r.width(), 2.0), 1.0, 1.0);
            }
        }
    }

    if (m_selAnchor >= 0 && m_selActive >= 0 && m_selAnchor != m_selActive) {
        const int s = std::min(m_selAnchor, m_selActive);
        const int e = std::max(m_selAnchor, m_selActive);
        QColor sel = m_theme ? m_theme->accent() : QColor("#5b9bd5");
        sel.setAlphaF(0.28);
        painter->setPen(Qt::NoPen);
        painter->setBrush(sel);
        for (const QRectF &r : rectsForCharRange(s, e)) {
            if (r.bottom() >= yStart && r.top() <= yEnd)
                painter->drawRoundedRect(r, 2.0, 2.0);
        }
    }

    litehtml::position clip(0, static_cast<litehtml::pixel_t>(std::max(0.0, yStart - 2.0)),
                            static_cast<litehtml::pixel_t>(colW + 20.0),
                            static_cast<litehtml::pixel_t>(sliceH + 6.0));
    m_doc->draw(reinterpret_cast<litehtml::uint_ptr>(painter), 0, 0, &clip);
    painter->restore();
}

void ReaderView::renderCurrentFrame(QPainter *painter) {
    const QColor bg = m_theme ? m_theme->background() : QColor("#121212");
    m_container->themeBg = bg;
    m_container->themeFg = m_theme ? m_theme->foreground() : QColor("#e5e5e5");
    m_container->themeLight = m_theme && m_theme->light();
    painter->fillRect(rect(), bg);
    if (!m_book)
        return;

    if (m_showingCover && !m_coverImage.isNull()) {
        const double pad = 36.0;
        const QRectF avail(pad, pad, std::max(1.0, width() - pad * 2.0), std::max(1.0, height() - pad * 2.0));
        QSizeF sz(m_coverImage.size());
        sz.scale(avail.size(), Qt::KeepAspectRatio);
        const QRectF dst(avail.center().x() - sz.width() * 0.5,
                         avail.center().y() - sz.height() * 0.5,
                         sz.width(), sz.height());
        painter->save();
        painter->setRenderHint(QPainter::SmoothPixmapTransform, true);
        painter->setPen(Qt::NoPen);
        painter->setBrush(QColor(0, 0, 0, 72));
        painter->drawRoundedRect(dst.translated(0, 10).adjusted(-4, -2, 4, 6), 4.0, 4.0);
        painter->drawImage(dst, m_coverImage);
        painter->restore();
        return;
    }

    if (!m_currentImagePage.isNull()) {
        const LayoutMetrics im = computeMetrics();
        const double pad = 16.0;
        if (im.twoPage && !m_secondImagePage.isNull()) {
            const double seam = 6.0;
            const double halfW = std::max(1.0, (width() - pad * 2.0 - seam) * 0.5);
            const double availH = std::max(1.0, height() - pad * 2.0);
            const QImage &leftImg = m_book->isRtl() ? m_secondImagePage : m_currentImagePage;
            const QImage &rightImg = m_book->isRtl() ? m_currentImagePage : m_secondImagePage;
            QSizeF lsz(leftImg.size());
            lsz.scale(QSizeF(halfW, availH), Qt::KeepAspectRatio);
            QSizeF rsz(rightImg.size());
            rsz.scale(QSizeF(halfW, availH), Qt::KeepAspectRatio);
            const double midX = width() * 0.5;
            const QRectF ldst(midX - seam * 0.5 - lsz.width(), (height() - lsz.height()) * 0.5, lsz.width(), lsz.height());
            const QRectF rdst(midX + seam * 0.5, (height() - rsz.height()) * 0.5, rsz.width(), rsz.height());
            painter->save();
            painter->setRenderHint(QPainter::SmoothPixmapTransform, true);
            painter->drawImage(ldst, leftImg);
            painter->drawImage(rdst, rightImg);
            painter->restore();
            return;
        }
        const QRectF avail(pad, pad, std::max(1.0, width() - pad * 2.0), std::max(1.0, height() - pad * 2.0));
        QSizeF sz(m_currentImagePage.size());
        sz.scale(avail.size(), Qt::KeepAspectRatio);
        const QRectF dst(avail.center().x() - sz.width() * 0.5,
                         avail.center().y() - sz.height() * 0.5,
                         sz.width(), sz.height());
        painter->save();
        painter->setRenderHint(QPainter::SmoothPixmapTransform, true);
        painter->drawImage(dst, m_currentImagePage);
        painter->restore();
        return;
    }

    if (!m_doc)
        return;

    if (m_fixedSection) {
        QPointF off;
        double sc = 1.0;
        if (fixedLayoutTransform(&off, &sc)) {
            painter->save();
            painter->translate(off);
            painter->scale(sc, sc);
            paintColumn(painter, 0.0, 0.0, 0.0, std::max(m_fixedSize.height(), m_docHeight), m_fixedSize.width());
            painter->restore();
        }
        return;
    }

    const LayoutMetrics m = computeMetrics();
    const bool paginated = !m_backend || m_backend->paginated();
    if (!paginated) {
        paintColumn(painter, m.leftColX, m.padY, m_scrollY, m_scrollY + m.pageHeight, m.colWidth);
        return;
    }

    if (m_pageIndex >= 0 && m_pageIndex < m_pages.size()) {
        const PageSlice &leftPg = m_pages[m_pageIndex];
        paintColumn(painter, m.leftColX, m.padY, leftPg.yStart, leftPg.yEnd, m.colWidth);
    }
    if (m.twoPage && m_pageIndex + 1 < m_pages.size()) {
        const PageSlice &rightPg = m_pages[m_pageIndex + 1];
        paintColumn(painter, m.rightColX, m.padY, rightPg.yStart, rightPg.yEnd, m.colWidth);
    }
}

void ReaderView::paintEvent(QPaintEvent *) {
    QPainter p(this);
    QPainter *painter = &p;
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setRenderHint(QPainter::TextAntialiasing, true);

    if (!m_transitionActive || m_prevSnapshot.isNull() || m_nextSnapshot.isNull()) {
        renderCurrentFrame(painter);
        return;
    }

    const double t = std::clamp(m_transitionProgress, 0.0, 1.0);
    const QRectF r(rect());
    const double w = r.width();
    const double h = r.height();

    if (m_transitionMode == QStringLiteral("fade")) {
        painter->drawImage(r, m_prevSnapshot);
        painter->save();
        painter->setOpacity(t);
        painter->drawImage(r, m_nextSnapshot);
        painter->restore();
        return;
    }

    if (m_transitionMode == QStringLiteral("swipe")) {
        const double dx = m_transitionDir >= 0 ? (-t * w) : (t * w);
        const double nextX = m_transitionDir >= 0 ? (w + dx) : (-w + dx);
        painter->drawImage(QRectF(dx, 0, w, h), m_prevSnapshot);
        painter->drawImage(QRectF(nextX, 0, w, h), m_nextSnapshot);
        return;
    }

    painter->drawImage(r, m_prevSnapshot);

    const bool forward = m_transitionDir >= 0;
    const double slant = 0.12 * w;
    double topX = 0.0;
    double botX = 0.0;
    QPolygonF revealPoly;
    if (forward) {
        topX = (1.12 - 1.12 * t) * w;
        botX = topX - slant;
        revealPoly << QPointF(topX, 0) << QPointF(w + slant, 0)
                   << QPointF(w + slant, h) << QPointF(botX, h);
    } else {
        botX = (-0.12 + 1.12 * t) * w;
        topX = botX - slant;
        revealPoly << QPointF(-slant, 0) << QPointF(topX, 0)
                   << QPointF(botX, h) << QPointF(-slant, h);
    }

    painter->save();
    QPainterPath clipPath;
    clipPath.addPolygon(revealPoly);
    painter->setClipPath(clipPath);
    painter->drawImage(r, m_nextSnapshot);
    painter->restore();

    const bool light = m_theme && m_theme->light();
    if (m_transitionTwoPage) {
        const double spineAlpha = std::sin(t * M_PI);
        QLinearGradient sg(w * 0.5 - 20.0, 0, w * 0.5 + 20.0, 0);
        const int a = static_cast<int>((light ? 32 : 85) * spineAlpha);
        sg.setColorAt(0.0, QColor(0, 0, 0, 0));
        sg.setColorAt(0.5, QColor(0, 0, 0, a));
        sg.setColorAt(1.0, QColor(0, 0, 0, 0));
        painter->fillRect(QRectF(w * 0.5 - 20.0, 0, 40.0, h), sg);
    }

    const double seamMidX = (topX + botX) * 0.5;
    const double seamMidY = h * 0.5;
    const double angleDeg = std::atan2(topX - botX, std::max(1.0, h)) * 180.0 / M_PI;
    const double creaseFade = t < 0.12 ? (t / 0.12) : t > 0.88 ? ((1.0 - t) / 0.12) : 1.0;

    painter->save();
    painter->setOpacity(std::clamp(creaseFade, 0.0, 1.0));
    painter->translate(seamMidX, seamMidY);
    painter->rotate(angleDeg);
    const double bandW = 110.0;
    const double bandH = std::hypot(w, h) * 1.2;
    QLinearGradient cg(forward ? -bandW * 0.5 : bandW * 0.5, 0,
                       forward ? bandW * 0.5 : -bandW * 0.5, 0);
    const QColor backCol = light ? QColor("#f2f3f7") : QColor("#242222");
    const QColor crestCol = light ? QColor("#ffffff") : QColor("#3a3737");
    const QColor edgeCol = light ? QColor("#d5d8e2") : QColor("#4a4646");
    const QColor shadowCol = light ? QColor(0, 0, 0, 44) : QColor(0, 0, 0, 140);
    cg.setColorAt(0.0, Qt::transparent);
    cg.setColorAt(0.16, QColor(0, 0, 0, 48));
    cg.setColorAt(0.28, backCol);
    cg.setColorAt(0.42, crestCol);
    cg.setColorAt(0.50, edgeCol);
    cg.setColorAt(0.55, backCol);
    cg.setColorAt(0.60, shadowCol);
    cg.setColorAt(0.82, QColor(0, 0, 0, 36));
    cg.setColorAt(1.0, Qt::transparent);
    painter->fillRect(QRectF(-bandW * 0.5, -bandH * 0.5, bandW, bandH), cg);
    painter->restore();
}

bool ReaderView::parseLocationToken(const QString &token, int *sectionOut, int *startOut, int *endOut) {
    if (token.startsWith(QStringLiteral("omaread:loc:"))) {
        const QStringList parts = token.mid(12).split(':');
        if (parts.size() >= 2) {
            bool ok1 = false;
            bool ok2 = false;
            const int s = parts[0].toInt(&ok1);
            const int c = parts[1].toInt(&ok2);
            if (ok1 && ok2) {
                if (sectionOut) *sectionOut = s;
                if (startOut) *startOut = c;
                if (endOut) *endOut = c;
                return true;
            }
        }
    } else if (token.startsWith(QStringLiteral("omaread:hl:"))) {
        const QStringList parts = token.mid(11).split(':');
        if (parts.size() >= 3) {
            bool ok1 = false;
            bool ok2 = false;
            bool ok3 = false;
            const int s = parts[0].toInt(&ok1);
            const int a = parts[1].toInt(&ok2);
            const int b = parts[2].toInt(&ok3);
            if (ok1 && ok2 && ok3) {
                if (sectionOut) *sectionOut = s;
                if (startOut) *startOut = a;
                if (endOut) *endOut = b;
                return true;
            }
        }
    }
    return false;
}

QString ReaderView::makeLocationToken(int section, int charOffset) {
    return QStringLiteral("omaread:loc:%1:%2").arg(section).arg(std::max(0, charOffset));
}

QString ReaderView::makeHighlightToken(int section, int charStart, int charEnd) {
    return QStringLiteral("omaread:hl:%1:%2:%3").arg(section).arg(std::max(0, charStart)).arg(std::max(0, charEnd));
}
