#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include "backend.h"
#include "bookschemehandler.h"
#include "filepicker.h"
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

QQuickItem *item(QQuickItem *from, const QString &name) {
    for (auto *child : from->childItems()) {
        if (child->objectName() == name)
            return child;
        if (auto *found = item(child, name))
            return found;
    }
    return nullptr;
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

QStringList findCStyleComments(const QString &code, bool allowTemplateAndRegex) {
    QStringList violations;
    static const QSet<QString> regexPrevWords = {
        "return", "case", "throw", "typeof", "void", "delete",
        "in", "of", "new", "else", "do", "yield", "await"
    };
    const QString regexPrevChars = QStringLiteral("([{:;,=!?&|+-*~%^<>");
    QChar prevSig;
    QString prevWord;
    int line = 1;
    qsizetype i = 0;
    const qsizetype n = code.size();

    while (i < n) {
        const QChar c = code[i];
        if (c == '\n') {
            ++line;
            ++i;
            continue;
        }
        if (!allowTemplateAndRegex && c == 'R' && i + 1 < n && code[i + 1] == '"') {
            qsizetype j = i + 2;
            while (j < n && code[j] != '(')
                ++j;
            if (j < n) {
                const QString endSeq = ")" + code.mid(i + 2, j - (i + 2)) + "\"";
                const qsizetype k = code.indexOf(endSeq, j + 1);
                if (k >= 0) {
                    const qsizetype end = k + endSeq.size();
                    line += code.mid(i, end - i).count('\n');
                    i = end;
                    prevSig = '"';
                    prevWord.clear();
                    continue;
                }
            }
        }
        if (allowTemplateAndRegex && c == '`') {
            ++i;
            while (i < n) {
                if (code[i] == '\\') {
                    if (i + 1 < n && code[i + 1] == '\n')
                        ++line;
                    i += 2;
                } else if (code[i] == '`') {
                    ++i;
                    break;
                } else {
                    if (code[i] == '\n')
                        ++line;
                    ++i;
                }
            }
            prevSig = '`';
            prevWord.clear();
            continue;
        }
        if (c == '"' || c == '\'') {
            const QChar q = c;
            ++i;
            while (i < n) {
                if (code[i] == '\\') {
                    if (i + 1 < n && code[i + 1] == '\n')
                        ++line;
                    i += 2;
                } else if (code[i] == q) {
                    ++i;
                    break;
                } else {
                    if (code[i] == '\n')
                        ++line;
                    ++i;
                }
            }
            prevSig = q;
            prevWord.clear();
            continue;
        }
        if (c == '/' && i + 1 < n && (code[i + 1] == '/' || code[i + 1] == '*')) {
            violations << QString::number(line);
            if (code[i + 1] == '/') {
                const qsizetype nl = code.indexOf('\n', i);
                i = nl < 0 ? n : nl;
            } else {
                const qsizetype end = code.indexOf("*/", i + 2);
                const qsizetype next = end < 0 ? n : end + 2;
                line += code.mid(i, next - i).count('\n');
                i = next;
            }
            continue;
        }
        if (allowTemplateAndRegex && c == '/'
            && (prevSig.isNull() || regexPrevChars.contains(prevSig) || regexPrevWords.contains(prevWord))) {
            ++i;
            bool inClass = false;
            while (i < n && code[i] != '\n') {
                if (code[i] == '\\') {
                    i += 2;
                    continue;
                }
                if (code[i] == '[')
                    inClass = true;
                else if (code[i] == ']')
                    inClass = false;
                else if (code[i] == '/' && !inClass) {
                    ++i;
                    while (i < n && code[i].isLetter())
                        ++i;
                    break;
                }
                ++i;
            }
            prevSig = '/';
            prevWord.clear();
            continue;
        }
        if (c.isLetterOrNumber() || c == '_' || c == '$') {
            const qsizetype start = i;
            while (i < n && (code[i].isLetterOrNumber() || code[i] == '_' || code[i] == '$'))
                ++i;
            prevWord = code.mid(start, i - start);
            prevSig = prevWord.back();
            continue;
        }
        if (!c.isSpace()) {
            prevSig = c;
            prevWord.clear();
        }
        ++i;
    }
    return violations;
}

QStringList findHtmlComments(const QString &code) {
    QStringList violations;
    static const QRegularExpression htmlComment("<!--");
    for (auto it = htmlComment.globalMatch(code); it.hasNext();) {
        const qsizetype pos = it.next().capturedStart();
        violations << QString::number(code.left(pos).count('\n') + 1);
    }
    static const QRegularExpression styleBlock("<style>([\\s\\S]*?)</style>");
    for (auto it = styleBlock.globalMatch(code); it.hasNext();) {
        const auto m = it.next();
        const int baseLine = code.left(m.capturedStart(1)).count('\n');
        const QString css = m.captured(1);
        qsizetype pos = 0;
        while ((pos = css.indexOf("/*", pos)) >= 0) {
            violations << QString::number(baseLine + css.left(pos).count('\n') + 1);
            pos += 2;
        }
    }
    return violations;
}

QStringList findHashComments(const QString &code, bool allowShebang) {
    QStringList violations;
    const QStringList rows = code.split('\n');
    for (int idx = 0; idx < rows.size(); ++idx) {
        const QString &row = rows[idx];
        if (allowShebang && idx == 0 && row.startsWith("#!"))
            continue;
        bool inSq = false;
        bool inDq = false;
        for (qsizetype i = 0; i < row.size(); ++i) {
            const QChar ch = row[i];
            if (ch == '\\' && (inSq || inDq)) {
                ++i;
                continue;
            }
            if (ch == '\'' && !inDq) {
                inSq = !inSq;
            } else if (ch == '"' && !inSq) {
                inDq = !inDq;
            } else if (ch == '#' && !inSq && !inDq && (i == 0 || row[i - 1].isSpace())) {
                violations << QString::number(idx + 1);
                break;
            }
        }
    }
    return violations;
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
    void initTestCase() { QQuickStyle::setStyle("Material"); }

    void schemeHandlerRegistersAndUnregistersBooks() {
        BookSchemeHandler handler;
        const QString url = handler.registerBook("/tmp/My Book.epub");
        QVERIFY(url.startsWith("omaread://app/book/"));
        QVERIFY(url.endsWith("/My%20Book.epub"));

        const QStringList parts = QUrl(url).path().split('/', Qt::SkipEmptyParts);
        QVERIFY(parts.size() >= 2);
        const QString token = parts[1];
        QCOMPARE(handler.resolveBookPath(token), QString("/tmp/My Book.epub"));

        handler.unregisterBook(token);
        QVERIFY(handler.resolveBookPath(token).isEmpty());
    }

    void backendRejectsMissingAndUnsupportedFiles() {
        QTemporaryDir dir;
        Backend backend(nullptr, nullptr, dir.filePath("state.json"));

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

        BookSchemeHandler schemeHandler;
        FakeFilePicker picker;
        picker.nextUrl = QUrl::fromLocalFile(bookPath);

        {
            Backend backend(&schemeHandler, &picker, statePath);
            backend.pickBook();
            QCOMPARE(picker.openCalls, 1);
            QVERIFY(backend.hasBook());
            QCOMPARE(backend.bookPath(), bookPath);
            QVERIFY(backend.bookUrl().startsWith("omaread://app/book/"));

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

        Backend restored(&schemeHandler, nullptr, statePath);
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
            Backend backend(nullptr, nullptr, statePath);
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

        Backend restored(nullptr, nullptr, statePath);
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

    void backendOpensDroppedUrlsAndUriLists() {
        QTemporaryDir dir;
        const QString bookPath = dir.filePath("My Novel.epub");
        const QString notePath = dir.filePath("readme.txt");
        QVERIFY(write(bookPath, "PK\x03\x04dummy"));
        QVERIFY(write(notePath, "hello"));

        Backend backend(nullptr, nullptr, dir.filePath("state.json"));
        backend.setStubReader(true);

        QVERIFY(backend.openDroppedData({QUrl::fromLocalFile(notePath), QUrl::fromLocalFile(bookPath)}, {}, {}));
        QCOMPARE(backend.bookPath(), bookPath);

        Backend fromUriList(nullptr, nullptr, dir.filePath("state2.json"));
        fromUriList.setStubReader(true);
        const QString uriList = QStringLiteral("# comment\r\n") + QUrl::fromLocalFile(bookPath).toString() + "\r\n";
        QVERIFY(fromUriList.openDroppedData({}, uriList, {}));
        QCOMPARE(fromUriList.bookPath(), bookPath);

        Backend fromPlain(nullptr, nullptr, dir.filePath("state3.json"));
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
        const QString sources = QFileInfo(QFINDTESTDATA("../src/Main.qml")).absolutePath();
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
        Backend backend(nullptr, &picker, dir.filePath("state.json"));
        backend.setStubReader(true);

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto *openBtn = item(window->contentItem(), "openButton");
        QVERIFY(openBtn);
        QCOMPARE(openBtn->property("contentItem").value<QQuickItem *>()->property("color").value<QColor>(),
                 theme.accentForeground());

        QTest::keyClick(window, Qt::Key_O);
        QVERIFY(!backend.hasBook());
        QTest::keyClick(window, Qt::Key_O, Qt::ControlModifier);
        QVERIFY(backend.hasBook());
        QVERIFY(item(window->contentItem(), "dropArea") != nullptr);
        backend.onBookLoaded("Moby-Dick", "Herman Melville",
                             R"([{"label":"Loomings","href":"ch1.xhtml","depth":0}])");
        backend.onRelocate("epubcfi(/6/2!/4/2)", 0.15, "Loomings", "3 / 20", false, false);

        auto *stubTitle = item(window->contentItem(), "stubBookTitle");
        QVERIFY(stubTitle);
        QCOMPARE(stubTitle->property("text").toString(), QString("Moby-Dick"));

        QSignalSpy navSpy(&backend, &Backend::readerNavigate);
        QTest::keyClick(window, Qt::Key_Space);
        QCOMPARE(navSpy.count(), 1);
        QCOMPARE(navSpy.first().first().toString(), QString("next"));

        auto *sidebar = item(window->contentItem(), "sidebar");
        QVERIFY(sidebar);
        QVERIFY(!sidebar->isVisible());
        QTest::keyClick(window, Qt::Key_T);
        QTRY_VERIFY(sidebar->isVisible());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!sidebar->isVisible());

        auto *typePopup = window->findChild<QObject *>("typographyPopup");
        QVERIFY(typePopup);
        QTest::keyClick(window, Qt::Key_A);
        QTRY_VERIFY(typePopup->property("opened").toBool());
        auto *popupContent = typePopup->property("contentItem").value<QQuickItem *>();
        QVERIFY(popupContent);
        auto *dyslexicBtn = item(popupContent, "fontButton_dyslexic");
        QVERIFY(dyslexicBtn);
        QMetaObject::invokeMethod(dyslexicBtn, "clicked");
        QCOMPARE(backend.fontFamily(), QString("dyslexic"));
        auto *serifBtn = item(popupContent, "fontButton_serif");
        QVERIFY(serifBtn);
        QMetaObject::invokeMethod(serifBtn, "clicked");
        QCOMPARE(backend.fontFamily(), QString("serif"));
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!typePopup->property("visible").toBool());

        const int beforeSize = backend.fontSize();
        QTest::keyClick(window, Qt::Key_Equal);
        QCOMPARE(backend.fontSize(), beforeSize + 2);
        QTest::keyClick(window, Qt::Key_Minus);
        QCOMPARE(backend.fontSize(), beforeSize);

        auto *ribbon = item(window->contentItem(), "pageBookmarkRibbon");
        QVERIFY(ribbon);
        QVERIFY(!ribbon->isVisible());
        QTest::keyClick(window, Qt::Key_B);
        QVERIFY(backend.bookmarked());
        QTRY_VERIFY(ribbon->isVisible());
        const qreal twoPageX = ribbon->x();
        QCOMPARE(backend.pageColumns(), 2);
        QTest::keyClick(window, Qt::Key_C);
        QCOMPARE(backend.pageColumns(), 1);
        QVERIFY(ribbon->x() > twoPageX + 100);
        QTest::keyClick(window, Qt::Key_C);
        QCOMPARE(backend.pageColumns(), 2);
        QTest::keyClick(window, Qt::Key_B);
        QTRY_VERIFY(!ribbon->isVisible());

        QTest::keyClick(window, Qt::Key_N);
        QTRY_VERIFY(sidebar->isVisible());
        QCOMPARE(window->property("sidebarTab").toInt(), 2);
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!sidebar->isVisible());

        auto *selectionPopover = item(window->contentItem(), "selectionPopover");
        QVERIFY(selectionPopover);
        QVERIFY(!selectionPopover->isVisible());
        backend.onTextSelected("epubcfi(/6/2!/4/2,/1:0,/1:15)", "Call me Ishmael.",
                               "Loomings", 0.15, 220, 260, 140, 22);
        QTRY_VERIFY(selectionPopover->isVisible());

        auto *noteBtn = item(selectionPopover, "selectionNoteButton");
        QVERIFY(noteBtn);
        QMetaObject::invokeMethod(noteBtn, "clicked");
        QCOMPARE(backend.highlights().size(), 1);

        auto *notePopover = window->findChild<QObject *>("notePopover");
        QVERIFY(notePopover);
        QTRY_VERIFY(notePopover->property("opened").toBool());
        auto *noteContent = notePopover->property("contentItem").value<QQuickItem *>();
        QVERIFY(noteContent);
        auto *noteField = item(noteContent, "noteField");
        QVERIFY(noteField);
        noteField->setProperty("text", QString("Iconic opening line"));
        auto *blueSwatch = item(noteContent, "editSwatch_blue");
        QVERIFY(blueSwatch);
        QMetaObject::invokeMethod(blueSwatch, "clicked");
        auto *saveBtn = item(noteContent, "saveNoteButton");
        QVERIFY(saveBtn);
        QMetaObject::invokeMethod(saveBtn, "clicked");
        QTRY_VERIFY(!notePopover->property("visible").toBool());

        const QVariantMap savedHl = backend.highlightByCfi("epubcfi(/6/2!/4/2,/1:0,/1:15)");
        QCOMPARE(savedHl.value("color").toString(), QString("blue"));
        QCOMPARE(savedHl.value("note").toString(), QString("Iconic opening line"));

        backend.addHighlight("epubcfi(/6/2!/4/4,/1:0,/1:18)", "The sea was calm.",
                             "green", "Weather motif", "The Carpet-Bag", 0.30);
        auto *hlSearch = item(window->contentItem(), "highlightSearchField");
        auto *hlList = item(window->contentItem(), "highlightList");
        QVERIFY(hlSearch);
        QVERIFY(hlList);
        QCOMPARE(hlList->property("count").toInt(), 2);
        hlSearch->setProperty("text", QString("iconic opening"));
        QCOMPARE(hlList->property("count").toInt(), 1);
        hlSearch->setProperty("text", QString("carpet-bag"));
        QCOMPARE(hlList->property("count").toInt(), 1);
        hlSearch->setProperty("text", QString("nonexistent"));
        QCOMPARE(hlList->property("count").toInt(), 0);
        hlSearch->setProperty("text", QString(""));
        QCOMPARE(hlList->property("count").toInt(), 2);
        backend.removeHighlight("epubcfi(/6/2!/4/4,/1:0,/1:18)");

        backend.onHighlightActivated("epubcfi(/6/2!/4/2,/1:0,/1:15)", 220, 260, 140, 22);
        QTRY_VERIFY(notePopover->property("opened").toBool());
        auto *deleteBtn = item(noteContent, "deleteHighlightButton");
        QVERIFY(deleteBtn);
        QMetaObject::invokeMethod(deleteBtn, "clicked");
        QTRY_VERIFY(!notePopover->property("visible").toBool());
        QCOMPARE(backend.highlights().size(), 0);

        auto *help = window->findChild<QObject *>("help");
        QVERIFY(help);
        QTest::keyClick(window, '?');
        QTRY_VERIFY(help->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());
        QVERIFY(backend.hasBook());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void noCommentsInCodebase() {
        const QDir root(QFileInfo(QFINDTESTDATA("../CMakeLists.txt")).absolutePath());
        QStringList targets = {
            "CMakeLists.txt",
            "bin/build",
            "bin/test",
            ".github/workflows/test.yml",
            "src/web/omaread-bridge.js",
            "src/web/reader.html",
            "tests/omaread_tests.cpp",
        };
        for (const QFileInfo &info : QDir(root.filePath("src")).entryInfoList({"*.cpp", "*.h", "*.qml"}, QDir::Files))
            targets << "src/" + info.fileName();

        QStringList problems;
        for (const QString &rel : targets) {
            QFile file(root.filePath(rel));
            QVERIFY2(file.open(QIODevice::ReadOnly), qPrintable("Cannot read " + rel));
            const QString code = QString::fromUtf8(file.readAll());
            QStringList found;
            if (rel.endsWith(".cpp") || rel.endsWith(".h"))
                found = findCStyleComments(code, false);
            else if (rel.endsWith(".qml") || rel.endsWith(".js"))
                found = findCStyleComments(code, true);
            else if (rel.endsWith(".html"))
                found = findHtmlComments(code);
            else
                found = findHashComments(code, rel.startsWith("bin/"));
            for (const QString &lineNum : found)
                problems << rel + ":" + lineNum;
        }
        QVERIFY2(problems.isEmpty(), qPrintable("Comments are forbidden in codebase:\n" + problems.join('\n')));
    }
};

QTEST_MAIN(OmareadTests)
#include "omaread_tests.moc"
