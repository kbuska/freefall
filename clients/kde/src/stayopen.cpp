#include "stayopen.h"

#include "applog.h"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTemporaryFile>
#include <QWindow>

#include <memory>

using namespace Qt::StringLiterals;

namespace
{
constexpr int lateMs = 250; // App waits 400 ms for the window to be gone
const QString objectPath = u"/StayOpen"_s;
const QString kwin = u"org.kde.KWin"_s;

/// A JavaScript literal.
QString quoted(const QString &text)
{
    const QString list = QString::fromUtf8(QJsonDocument(QJsonArray{text}).toJson(QJsonDocument::Compact));
    return list.sliced(1, list.size() - 2);
}

QString findWindow(const QWindow *window)
{
    return u"const own = workspace.stackingOrder.find(w => w.pid === %1 && w.caption === %2);\n"_s.arg(QCoreApplication::applicationPid()).arg(quoted(window->title()));
}
}

StayOpen::StayOpen(QWindow *window)
    : QObject(window)
    , m_window(window)
{
    QDBusConnection::sessionBus().registerObject(objectPath, this, QDBusConnection::ExportScriptableSlots);
    m_late.setSingleShot(true);
    m_late.setInterval(lateMs);
    connect(&m_late, &QTimer::timeout, this, [this] {
        giveUp(u"no answer from KWin"_s);
    });
    // Opened again meanwhile: to KWin, that is a new window.
    connect(window, &QWindow::visibleChanged, this, [this](bool visible) {
        if (visible && m_wanted) {
            ask();
        }
    });
}

void StayOpen::aside(bool clicksGoThrough)
{
    if (m_wanted && clicksGoThrough == m_clicksGoThrough) {
        return; // App asks at several moments of a request
    }
    m_wanted = true;
    m_clicksGoThrough = clicksGoThrough;
    if (m_window->isVisible()) {
        ask();
    }
}

void StayOpen::ask()
{
    m_window->setFlag(Qt::WindowTransparentForInput, m_clicksGoThrough);
    ++m_id;
    // The keyboard goes to the window the user would get if this one hid.
    const QString script = findWindow(m_window) + uR"(
let ok = false, above = false;
if (own) {
    above = own.keepAbove;
    own.excludeFromCapture = true;
    ok = own.excludeFromCapture === true;
    if (ok && %1) own.keepAbove = true;
    if (ok && own.active) {
        const here = w => !w.minimized && !w.deleted && (w.desktops.length === 0 || w.desktops.includes(workspace.currentDesktop));
        const others = workspace.stackingOrder.filter(w => w.pid !== own.pid && here(w)).reverse();
        const next = others.find(w => w.normalWindow || w.dialog) || others.find(w => w.desktopWindow);
        if (next) workspace.activeWindow = next;
        ok = !own.active;
    }
    workspace.raiseWindow(own); // the other one may cover it now
}
callDBus(%2, %3, "ai.freefall.StayOpen", "asideDone", %4, ok, above);
)"_s.arg(m_clicksGoThrough ? u"true"_s : u"false"_s, quoted(QDBusConnection::sessionBus().baseService()), quoted(objectPath), QString::number(m_id));
    if (run(script)) {
        m_late.start();
    } else {
        giveUp(u"no script file"_s);
    }
}

void StayOpen::asideDone(int id, bool ok, bool wasAbove)
{
    if (id != m_id || !m_late.isActive()) {
        return; // late, or already back
    }
    m_late.stop();
    if (!m_aside) {
        m_wasAbove = wasAbove;
        m_aside = true;
    }
    if (!ok) {
        giveUp(u"KWin can't leave it out of the picture"_s);
    }
}

void StayOpen::back(bool keyboard)
{
    if (!std::exchange(m_wanted, false)) {
        return;
    }
    m_window->setFlag(Qt::WindowTransparentForInput, false);
    const bool asked = m_late.isActive();
    m_late.stop();
    if (std::exchange(m_aside, false) || asked) {
        // Screenshots of the user's own must show it. Only KWin can raise it
        // again, because Wayland windows can't do that themselves.
        run(findWindow(m_window) + uR"(
if (own) {
    own.excludeFromCapture = false;
    own.keepAbove = %1;
    workspace.raiseWindow(own);
    if (%2) workspace.activeWindow = own;
}
)"_s.arg(m_wasAbove ? u"true"_s : u"false"_s, keyboard ? u"true"_s : u"false"_s));
    }
}

void StayOpen::giveUp(const QString &why)
{
    AppLog::write("window", u"hidden: "_s + why);
    m_window->hide();
    back();
    Q_EMIT failed();
}

bool StayOpen::run(const QString &script)
{
    auto file = std::make_shared<QTemporaryFile>(QDir::tempPath() + u"/freefall-XXXXXX.js"_s);
    if (!file->open() || file->write(script.toUtf8()) < 0 || !file->flush()) {
        return false;
    }
    const QString name = u"freefall-stay-open-%1-%2"_s.arg(QCoreApplication::applicationPid()).arg(++m_scripts);
    const auto call = [](const QString &path, const QString &interface, const QString &method, const QVariantList &arguments = {}) {
        QDBusMessage message = QDBusMessage::createMethodCall(kwin, path, interface, method);
        message.setArguments(arguments);
        return QDBusConnection::sessionBus().asyncCall(message);
    };
    const QString scripting = u"org.kde.kwin.Scripting"_s;
    auto *loaded = new QDBusPendingCallWatcher(call(u"/Scripting"_s, scripting, u"loadScript"_s, {file->fileName(), name}), this);
    connect(loaded, &QDBusPendingCallWatcher::finished, this, [this, call, loaded, scripting, name, file] {
        loaded->deleteLater();
        const QDBusPendingReply<int> id = *loaded;
        if (!id.isValid() || id.value() < 0) {
            return;
        }
        auto *ran = new QDBusPendingCallWatcher(call(u"/Scripting/Script%1"_s.arg(id.value()), u"org.kde.kwin.Script"_s, u"run"_s), this);
        connect(ran, &QDBusPendingCallWatcher::finished, this, [call, ran, scripting, name, file] { // KWin has read the file
            ran->deleteLater();
            call(u"/Scripting"_s, scripting, u"unloadScript"_s, {name});
        });
    });
    return true;
}
