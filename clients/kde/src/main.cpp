#include "app.h"

#include <KAboutData>
#include <KDBusService>
#include <KGlobalAccel>
#include <KIconTheme>
#include <KLocalizedQmlContext>
#include <KLocalizedString>
#include <KStatusNotifierItem>
#include <KWindowSystem>

#include <QAction>
#include <QApplication>
#include <QMenu>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>

using namespace Qt::StringLiterals;

namespace
{
QString path(const char *variable, const char *built)
{
    const QString set = qEnvironmentVariable(variable);
    return set.isEmpty() ? QString::fromUtf8(built) : set;
}

void show(QQuickWindow *window)
{
    window->show();
    window->raise();
    KWindowSystem::activateWindow(window);
}
}

int main(int argc, char **argv)
{
    KIconTheme::initTheme();
    QApplication qt(argc, argv);
    KLocalizedString::setApplicationDomain("freefall-kde");
    if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE")) {
        QQuickStyle::setStyle(u"org.kde.desktop"_s);
    }

    KAboutData about(u"freefall-kde"_s,
                     i18n("Freefall"),
                     QStringLiteral(FREEFALL_VERSION),
                     i18n("Ask for something on your screen, with any model"),
                     KAboutLicense::MIT);
    about.setOrganizationDomain(QByteArrayLiteral("freefall.run"));
    // The app id the portals and Plasma know: the .desktop file's name.
    about.setDesktopFileName(u"ai.freefall.app"_s);
    KAboutData::setApplicationData(about);
    QApplication::setWindowIcon(QIcon::fromTheme(u"ai.freefall.app"_s, QIcon::fromTheme(u"input-mouse"_s)));
    // Closing the window leaves Freefall in the tray.
    QApplication::setQuitOnLastWindowClosed(false);

    KDBusService service(KDBusService::Unique);

    App app(path("FREEFALL_BRAIN", FREEFALL_BRAIN), path("FREEFALL_CLIENT", FREEFALL_CLIENT), KSharedConfig::openConfig(u"freefall-kderc"_s));
    qmlRegisterUncreatableType<App>("ai.freefall.kde.app", 1, 0, "App", u"one per process"_s);
    qmlRegisterUncreatableType<Messages>("ai.freefall.kde.app", 1, 0, "Messages", u"from App"_s);

    QQmlApplicationEngine engine;
    engine.rootContext()->setContextObject(new KLocalizedQmlContext(&engine));
    engine.setInitialProperties({{u"app"_s, QVariant::fromValue(&app)}});
    engine.loadFromModule("ai.freefall.kde", "Main");
    if (engine.rootObjects().isEmpty()) {
        return 1;
    }
    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());

    QAction open(i18n("Open Freefall"));
    open.setObjectName(u"open"_s);
    QObject::connect(&open, &QAction::triggered, window, [window] {
        show(window);
    });
    QAction stop(QIcon::fromTheme(u"process-stop"_s), i18n("Stop"));
    stop.setObjectName(u"stop"_s);
    stop.setEnabled(false);
    QObject::connect(&stop, &QAction::triggered, &app, &App::stop);

    // Both can be changed in System Settings > Shortcuts. Meta+Esc is Plasma's
    // own (System Monitor), so the stop has Shift too.
    QAction stopKey(i18n("Stop Freefall"));
    stopKey.setObjectName(u"stop"_s);
    QObject::connect(&stopKey, &QAction::triggered, &app, &App::stop);
    KGlobalAccel::setGlobalShortcut(&open, QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_Space));
    KGlobalAccel::setGlobalShortcut(&stopKey, QKeySequence(Qt::META | Qt::SHIFT | Qt::Key_Escape));
    // What is really bound: another program may hold the keys, or the user
    // changed them. Without one, Freefall only plans.
    const auto readStopKey = [&app, &stopKey] {
        const auto keys = KGlobalAccel::self()->shortcut(&stopKey);
        app.setStopShortcut(keys.isEmpty() ? QString() : keys.constFirst().toString(QKeySequence::NativeText));
    };
    QObject::connect(KGlobalAccel::self(), &KGlobalAccel::globalShortcutChanged, &app, readStopKey);
    readStopKey();

    KStatusNotifierItem tray(u"freefall-kde"_s);
    tray.setTitle(i18n("Freefall"));
    tray.setIconByName(u"ai.freefall.app"_s);
    tray.setCategory(KStatusNotifierItem::ApplicationStatus);
    tray.setStatus(KStatusNotifierItem::Active);
    tray.setStandardActionsEnabled(false);
    QMenu menu;
    menu.addAction(&open);
    menu.addAction(&stop);
    menu.addSeparator();
    menu.addAction(QIcon::fromTheme(u"application-exit"_s), i18n("Quit"), &qt, &QApplication::quit);
    tray.setContextMenu(&menu);
    QObject::connect(&tray, &KStatusNotifierItem::activateRequested, window, [window] {
        if (window->isVisible() && window->isActive()) {
            window->hide();
        } else {
            show(window);
        }
    });
    const auto update = [&] {
        stop.setEnabled(app.busy());
        tray.setToolTip(u"ai.freefall.app"_s, i18n("Freefall"), app.busy() ? app.status() : i18n("Ready"));
    };
    QObject::connect(&app, &App::stateChanged, &tray, update);
    update();

    QObject::connect(&app, &App::showRequested, window, [window] {
        show(window);
    });
    QObject::connect(&app, &App::hideRequested, window, &QWindow::hide);
    QObject::connect(&service, &KDBusService::activateRequested, window, [window] {
        show(window);
    });
    const int code = QApplication::exec();
    tray.setContextMenu(nullptr);
    return code;
}
