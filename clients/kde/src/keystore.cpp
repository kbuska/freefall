#include "keystore.h"

#include <KWallet>

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>

namespace
{
const QString folder = QStringLiteral("Freefall");
}

KeyStore::KeyStore(QObject *parent)
    : QObject(parent)
{
    // KWallet does not answer an open that made it create the wallet first:
    // the wallet is there, and asking again gets the answer.
    m_retry.setInterval(2000);
    m_retry.setSingleShot(true);
    connect(&m_retry, &QTimer::timeout, this, &KeyStore::askIfCreated);
}

KeyStore::~KeyStore()
{
    delete m_wallet;
}

void KeyStore::withWallet(std::function<void(KWallet::Wallet *)> then)
{
    if (m_wallet && m_wallet->isOpen()) {
        then(m_wallet);
        return;
    }
    m_waiting.push_back(std::move(then));
    if (m_opening) {
        return;
    }
    open();
}

void KeyStore::open()
{
    m_opening = true;
    m_creating = !KWallet::Wallet::walletList().contains(KWallet::Wallet::LocalWallet());
    delete m_wallet;
    m_wallet = KWallet::Wallet::openWallet(KWallet::Wallet::LocalWallet(), 0, KWallet::Wallet::Asynchronous);
    if (!m_wallet) {
        opened(false); // KWallet is turned off
        return;
    }
    connect(m_wallet, &KWallet::Wallet::walletOpened, this, &KeyStore::opened);
    if (m_creating) {
        m_retry.start();
    }
}

void KeyStore::askIfCreated()
{
    // KWallet answers nothing while its setup window is up, so a blocking
    // KWallet::walletList() here would freeze Freefall until the user is done.
    const auto ask = QDBusMessage::createMethodCall(QStringLiteral("org.kde.kwalletd6"),
                                                    QStringLiteral("/modules/kwalletd6"),
                                                    QStringLiteral("org.kde.KWallet"),
                                                    QStringLiteral("wallets"));
    auto *watcher = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(ask), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher] {
        watcher->deleteLater();
        if (!m_opening || !m_creating) {
            return; // answered while we were asking
        }
        const QDBusPendingReply<QStringList> wallets = *watcher;
        if (!wallets.isError() && wallets.value().contains(KWallet::Wallet::LocalWallet())) {
            open();
        } else {
            m_retry.start();
        }
    });
}

void KeyStore::opened(bool ok)
{
    m_opening = false;
    m_retry.stop();
    if (ok) {
        ok = (m_wallet->hasFolder(folder) || m_wallet->createFolder(folder)) && m_wallet->setFolder(folder);
    }
    if (!ok && m_wallet) {
        m_wallet->deleteLater();
        m_wallet = nullptr;
    }
    const auto waiting = std::exchange(m_waiting, {});
    for (const auto &then : waiting) {
        then(ok ? m_wallet.data() : nullptr);
    }
}

bool KeyStore::inMemory(const QString &name) const
{
    return m_memory.contains(name);
}

void KeyStore::read(const QString &name, Read then)
{
    if (const QString key = m_memory.value(name); !key.isEmpty()) {
        then(key);
        return;
    }
    withWallet([this, name, then = std::move(then)](KWallet::Wallet *wallet) {
        QString key;
        if (wallet && wallet->hasEntry(name) && wallet->readPassword(name, key) == 0 && !key.isEmpty()) {
            m_memory.insert(name, key);
        }
        then(key);
    });
}

void KeyStore::readIfOpen(const QString &name, Read then)
{
    if (m_memory.contains(name)) {
        then(m_memory.value(name));
        return;
    }
    auto ask = QDBusMessage::createMethodCall(QStringLiteral("org.kde.kwalletd6"),
                                              QStringLiteral("/modules/kwalletd6"),
                                              QStringLiteral("org.kde.KWallet"),
                                              QStringLiteral("isOpen"));
    ask << KWallet::Wallet::LocalWallet();
    ask.setAutoStartService(false); // not running: nothing is open
    auto *watcher = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(ask), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher, name, then = std::move(then)] {
        watcher->deleteLater();
        const QDBusPendingReply<bool> open = *watcher;
        if (!open.isError() && open.value()) {
            read(name, then);
        } else {
            then({});
        }
    });
}

void KeyStore::write(const QString &name, const QString &key, Written then)
{
    if (key.isEmpty()) {
        m_memory.remove(name);
    } else {
        m_memory.insert(name, key);
    }
    withWallet([name, key, then = std::move(then)](KWallet::Wallet *wallet) {
        if (!wallet) {
            then(false);
        } else if (key.isEmpty()) {
            then(!wallet->hasEntry(name) || wallet->removeEntry(name) == 0);
        } else {
            then(wallet->writePassword(name, key) == 0 && wallet->sync() == 0);
        }
    });
}
