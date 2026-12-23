#include <QApplication>
#include <QCommandLineParser>
#include <QIcon>
#include <QTimer>

#include "backend.h"
#include "mainwindow.h"
#include "portalfilepicker.h"
#include "theme.h"
#include "translator.h"

int main(int argc, char *argv[]) {
    qputenv("QT_QPA_PLATFORMTHEME", QByteArrayLiteral("generic"));
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("omaread"));
    app.setApplicationVersion(QStringLiteral("0.1.0"));
    app.setDesktopFileName(QStringLiteral("omaread"));
    app.setWindowIcon(QIcon::fromTheme(QStringLiteral("omaread"), QIcon(QStringLiteral(":/omaread.svg"))));

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Fast, keyboard-first e-book reader"));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument(QStringLiteral("book"), QStringLiteral("E-book file to open"), QStringLiteral("[book]"));
    parser.process(app);

    Translator translator;
    app.installTranslator(&translator);

    Theme theme;
    PortalFilePicker filePicker;
    Backend backend(&filePicker);

    MainWindow window(&backend, &theme, &translator);
    window.show();

    const QStringList args = parser.positionalArguments();
    if (!args.isEmpty())
        backend.openFile(args.first());

    if (const QString shot = qEnvironmentVariable("OMARCHY_LOOK_SCREENSHOT"); !shot.isEmpty()) {
        const QStringList size = qEnvironmentVariable("OMARCHY_LOOK_SIZE").split('x');
        if (size.size() == 2)
            window.resize(size[0].toInt(), size[1].toInt());
        const QStringList keys = qEnvironmentVariable("OMARCHY_LOOK_KEYS").split(' ', Qt::SkipEmptyParts);
        for (int i = 0; i < keys.size(); ++i) {
            QTimer::singleShot(150 + i * 150, &app, [&window, key = keys[i]] {
                window.triggerKeySequence(key);
            });
        }
        const int delay = qEnvironmentVariableIsSet("OMARCHY_LOOK_DELAY_MS")
                              ? qEnvironmentVariableIntValue("OMARCHY_LOOK_DELAY_MS")
                              : 250;
        QTimer::singleShot(150 + keys.size() * 150 + delay, &app, [&window, shot] {
            window.grab().save(shot);
            QCoreApplication::quit();
        });
    }

    return app.exec();
}
