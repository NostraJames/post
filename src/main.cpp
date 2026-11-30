// post — Gmail, read and written from the keyboard, in the Omarchy theme.

#include <QFontDatabase>
#include <QGuiApplication>
#include <QIcon>
#include <QKeySequence>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>

#include "backend.h"
#include "keyring.h"
#include "portalfilepicker.h"
#include "theme.h"
#include "translator.h"

int main(int argc, char *argv[]) {
    QGuiApplication app(argc, argv);
    app.setApplicationName("post");
    app.setApplicationVersion("0.1.0");

    // Matches the window to post.desktop, so the compositor (Wayland app_id)
    // and the launcher pick up the installed icon. The compiled-in copy covers
    // a run from build/, and needs qt6-svg's icon engine.
    app.setDesktopFileName("post");
    app.setWindowIcon(QIcon::fromTheme("post", QIcon(":/post.svg")));

    QQuickStyle::setStyle("Material");
    // Omarchy's desktop is set in its monospace font, and so is Post.
    QGuiApplication::setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));

    // Installed before anything is translated, and every qsTr() binding is
    // re-evaluated when the Omarchy language changes.
    Translator translator;
    app.installTranslator(&translator);

    Theme theme;
    SecretToolKeyring keyring;
    PortalFilePicker picker;
    Backend backend(&keyring, &picker, &theme);

    // `post mailto:ada@example.com?subject=Hi` opens straight to a new message,
    // which is how a browser hands Post a mail link.
    QVariantMap mailto;
    for (const QString &argument : app.arguments().mid(1)) {
        const QUrl url(argument);
        if (url.scheme() != "mailto")
            continue;
        const QUrlQuery query(url);
        mailto = {{"to", url.path(QUrl::FullyDecoded)},
                  {"cc", query.queryItemValue("cc", QUrl::FullyDecoded)},
                  {"bcc", query.queryItemValue("bcc", QUrl::FullyDecoded)},
                  {"subject", query.queryItemValue("subject", QUrl::FullyDecoded)},
                  {"body", query.queryItemValue("body", QUrl::FullyDecoded)}};
    }

    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("mailto", mailto);
    QObject::connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
    QObject::connect(&translator, &Translator::changed, &backend, &Backend::retranslate);
    engine.rootContext()->setContextProperty("translator", &translator);
    engine.rootContext()->setContextProperty("theme", &theme);
    engine.rootContext()->setContextProperty("backend", &backend);
    engine.load(QUrl("qrc:/Main.qml"));
    if (engine.rootObjects().isEmpty())
        return 1;
    // The window is up before anything touches the network or the keyring.
    // `omarchy agent look` shows the window as a first run sees it.
    if (app.arguments().contains("--demo"))
        backend.loadDemo();
    else if (qEnvironmentVariableIsEmpty("OMARCHY_LOOK_SCREENSHOT"))
        backend.start();

    // `omarchy agent look app` runs the app offscreen with these set, to see
    // the window without a display: size it to OMARCHY_LOOK_SIZE when given,
    // press the keys in OMARCHY_LOOK_KEYS through the window's Shortcuts,
    // save it once it has settled, and quit.
    if (const QString shot = qEnvironmentVariable("OMARCHY_LOOK_SCREENSHOT"); !shot.isEmpty()) {
        const QStringList size = qEnvironmentVariable("OMARCHY_LOOK_SIZE").split('x');
        if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst()); window && size.size() == 2)
            window->resize(size[0].toInt(), size[1].toInt());
        const QStringList keys = qEnvironmentVariable("OMARCHY_LOOK_KEYS").split(' ', Qt::SkipEmptyParts);
        for (int i = 0; i < keys.size(); ++i) {
            QTimer::singleShot(800 + i * 300, &app, [&engine, key = QKeySequence(keys[i])] {
                for (QObject *shortcut : engine.rootObjects().constFirst()->findChildren<QObject *>()) {
                    if (qstrcmp(shortcut->metaObject()->className(), "QQuickShortcut") == 0
                        && shortcut->property("enabled").toBool()
                        && QKeySequence(shortcut->property("sequence").toString()) == key) {
                        QMetaObject::invokeMethod(shortcut, "activated");
                        break;
                    }
                }
            });
        }
        const int delay = qEnvironmentVariableIsSet("OMARCHY_LOOK_DELAY_MS") ? qEnvironmentVariableIntValue("OMARCHY_LOOK_DELAY_MS") : 1500;
        QTimer::singleShot(800 + keys.size() * 300 + delay, &app, [&engine, shot] {
            if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst()))
                window->grabWindow().save(shot);
            QCoreApplication::quit();
        });
    }

    return app.exec();
}
