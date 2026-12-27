#include "app.h"
#include "applog.h"
#include "drawingitem.h"
#include "stayopen.h"

#include <KAboutData>
#include <KDBusService>
#include <KGlobalAccel>
#include <KIconTheme>
#include <KLocalizedQmlContext>
#include <KLocalizedString>
#include <KStatusNotifierItem>
#include <KWindowSystem>
#include <LayerShellQt/Window>
#if __has_include(<KX11Extras>)
#include <KX11Extras>
#endif

#include <QAction>
#include <QApplication>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusReply>
#include <QMenu>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QScreen>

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

/// Above all windows at the bottom of the screen, and never in the way of a
/// key. The listening sign lets clicks through too; the answer has buttons.
void placeAbove(QQuickWindow *sign, const QString &scope, bool clickable)
{
    constexpr int margin = 80; // clear of a panel at the bottom
    sign->setFlags(Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::ToolTip | Qt::WindowDoesNotAcceptFocus);
    sign->setFlag(Qt::WindowTransparentForInput, !clickable);
    if (KWindowSystem::isPlatformWayland()) {
        auto *layer = LayerShellQt::Window::get(sign);
        layer->setScope(scope);
        layer->setLayer(LayerShellQt::Window::LayerOverlay);
        layer->setAnchors(LayerShellQt::Window::AnchorBottom);
        layer->setMargins({0, 0, 0, margin});
        layer->setExclusiveZone(-1); // measured from the screen's edge
        layer->setKeyboardInteractivity(LayerShellQt::Window::KeyboardInteractivityNone);
        return;
    }
    const auto place = [sign] {
        const QRect area = sign->screen()->geometry();
        sign->setPosition(area.center().x() - sign->width() / 2, area.bottom() - margin - sign->height());
    };
    QObject::connect(sign, &QWindow::widthChanged, sign, place);
    QObject::connect(sign, &QWindow::heightChanged, sign, place);
    place();
}
}

/// The drawings: over a whole monitor, and clicks and keys go through them.
void placeDrawings(QQuickWindow *overlay)
{
    overlay->setFlags(Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::ToolTip | Qt::WindowTransparentForInput | Qt::WindowDoesNotAcceptFocus);
    if (KWindowSystem::isPlatformWayland()) {
        using LayerShellQt::Window;
        auto *layer = Window::get(overlay);
        layer->setScope(u"freefall-drawings"_s);
        layer->setLayer(Window::LayerOverlay);
        layer->setAnchors(Window::Anchors(Window::AnchorTop | Window::AnchorBottom | Window::AnchorLeft | Window::AnchorRight));
        layer->setExclusiveZone(-1); // over the panels too
        layer->setKeyboardInteractivity(Window::KeyboardInteractivityNone);
    }
}

/// Whether windows can be see-through. Every Wayland desktop does that.
bool isComposited()
{
#if __has_include(<KX11Extras>)
    return !KWindowSystem::isPlatformX11() || KX11Extras::compositingActive();
#else
    return !KWindowSystem::isPlatformX11();
#endif
}

/// The monitor at `area` (`[x, y, w, h]`). Qt keeps the place of a monitor in
/// the desktop, also where it scales the size.
QScreen *screenAt(const QVariantList &area)
{
    const QList<QScreen *> screens = QGuiApplication::screens();
    const QPoint corner(area.value(0).toInt(), area.value(1).toInt());
    for (QScreen *screen : screens) {
        if (screen->geometry().topLeft() == corner) {
            return screen;
        }
    }
    return QGuiApplication::primaryScreen();
}

/// Where the monitor with the mouse is, or nothing with only one monitor. KWin
/// knows; a Wayland window sees the mouse only over itself.
std::optional<QPoint> screenInUse()
{
    const QList<QScreen *> screens = QGuiApplication::screens();
    if (screens.size() < 2 || !KWindowSystem::isPlatformWayland()) {
        return std::nullopt;
    }
    constexpr int answerMs = 300; // it normally takes less than one
    const auto call = QDBusMessage::createMethodCall(u"org.kde.KWin"_s, u"/KWin"_s, u"org.kde.KWin"_s, u"activeOutputName"_s);
    const QDBusReply<QString> name = QDBusConnection::sessionBus().call(call, QDBus::Block, answerMs);
    for (QScreen *screen : screens) {
        if (name.isValid() && screen->name() == name.value()) {
            return screen->geometry().topLeft();
        }
    }
    return QGuiApplication::primaryScreen()->geometry().topLeft();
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
    qmlRegisterType<DrawingItem>("ai.freefall.kde.app", 1, 0, "DrawingItem");
    qmlRegisterUncreatableType<Drawings>("ai.freefall.kde.app", 1, 0, "Drawings", u"from App"_s);
    qmlRegisterUncreatableType<Messages>("ai.freefall.kde.app", 1, 0, "Messages", u"from App"_s);

    QQmlApplicationEngine engine;
    engine.rootContext()->setContextObject(new KLocalizedQmlContext(&engine));
    engine.setInitialProperties({{u"app"_s, QVariant::fromValue(&app)}});
    engine.loadFromModule("ai.freefall.kde", "Main");
    engine.loadFromModule("ai.freefall.kde", "ListeningSign");
    engine.loadFromModule("ai.freefall.kde", "AnswerOverlay");
    engine.loadFromModule("ai.freefall.kde", "DrawingsOverlay");
    if (engine.rootObjects().size() != 4) {
        return 1;
    }
    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());
    placeAbove(qobject_cast<QQuickWindow *>(engine.rootObjects().at(1)), u"freefall-listening"_s, false);
    placeAbove(qobject_cast<QQuickWindow *>(engine.rootObjects().at(2)), u"freefall-answer"_s, true);
    auto *drawings = qobject_cast<QQuickWindow *>(engine.rootObjects().at(3));
    placeDrawings(drawings);
    app.setCanDraw(isComposited());
    app.setScreenPicker(screenInUse);
    QObject::connect(&app, &App::drawingOn, drawings, [drawings](const QVariantList &area) {
        QScreen *screen = screenAt(area);
        drawings->setScreen(screen);
        const QRect seen(area.value(0).toInt(), area.value(1).toInt(), area.value(2).toInt(), area.value(3).toInt());
        // On X11 a picture can be of all monitors together.
        const bool all = KWindowSystem::isPlatformX11() && seen.width() > screen->geometry().width();
        drawings->setGeometry(all ? seen : screen->geometry());
    });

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
    QAction talkKey(i18n("Talk to Freefall (hold)"));
    talkKey.setObjectName(u"talk"_s);
    QObject::connect(KGlobalAccel::self(), &KGlobalAccel::globalShortcutActiveChanged, &app, [&app, &talkKey](QAction *action, bool active) {
        if (action == &talkKey) {
            active ? app.startTalking() : app.stopTalking();
        }
    });
    KGlobalAccel::setGlobalShortcut(&talkKey, QKeySequence(Qt::META | Qt::SHIFT | Qt::Key_Space));
    // What is really bound: another program may hold the keys, or the user
    // changed them. Without a stop key, Freefall only plans.
    const auto readKeys = [&app, &stopKey, &talkKey] {
        const auto bound = [](QAction *action) {
            const auto keys = KGlobalAccel::self()->shortcut(action);
            return keys.isEmpty() ? QString() : keys.constFirst().toString(QKeySequence::NativeText);
        };
        app.setStopShortcut(bound(&stopKey));
        app.setTalkShortcut(bound(&talkKey));
    };
    QObject::connect(KGlobalAccel::self(), &KGlobalAccel::globalShortcutChanged, &app, readKeys);
    readKeys();

    KStatusNotifierItem tray(u"freefall-kde"_s);
    tray.setTitle(i18n("Freefall"));
    tray.setIconByName(u"ai.freefall.app"_s);
    tray.setCategory(KStatusNotifierItem::ApplicationStatus);
    tray.setStatus(KStatusNotifierItem::Active);
    tray.setStandardActionsEnabled(false);
    auto *menu = new QMenu; // the tray deletes it
    menu->addAction(&open);
    menu->addAction(&stop);
    QAction act(i18n("Click and Type for Me"));
    act.setObjectName(u"act"_s);
    act.setCheckable(true);
    QObject::connect(&act, &QAction::toggled, &app, &App::setActing);
    menu->addAction(&act);
    menu->addSeparator();
    menu->addAction(QIcon::fromTheme(u"application-exit"_s), i18n("Quit"), &qt, &QApplication::quit);
    tray.setContextMenu(menu);
    QObject::connect(&tray, &KStatusNotifierItem::activateRequested, window, [window] {
        if (window->isVisible() && window->isActive()) {
            window->hide();
        } else {
            show(window);
        }
    });
    const auto update = [&] {
        stop.setEnabled(app.busy());
        act.setEnabled(app.canAct() && !app.busy());
        act.setChecked(app.acting());
        tray.setToolTip(u"ai.freefall.app"_s, i18n("Freefall"), app.busy() ? app.status() : app.modeText());
    };
    QObject::connect(&app, &App::stateChanged, &tray, update);
    QObject::connect(&app, &App::actingChanged, &tray, update);
    update();

    auto *stayOpen = new StayOpen(window);
    QObject::connect(stayOpen, &StayOpen::failed, &app, &App::couldNotStayOpen);
    QObject::connect(&app, &App::showRequested, window, [window, stayOpen] {
        stayOpen->back(true);
        show(window);
    });
    QObject::connect(&app, &App::hideRequested, window, [&app, window, stayOpen] {
        app.stayOpen() ? stayOpen->aside(app.acts()) : window->hide();
    });
    QObject::connect(&app, &App::stateChanged, stayOpen, [&app, stayOpen] {
        if (!app.busy()) {
            stayOpen->back();
        }
    });
    QObject::connect(&service, &KDBusService::activateRequested, window, [window] {
        show(window);
    });
    AppLog::write("app", QStringLiteral("start"));
    const int code = QApplication::exec();
    AppLog::write("app", QStringLiteral("quit"));
    return code;
}
