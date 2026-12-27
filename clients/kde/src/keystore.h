#pragma once

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QTimer>

#include <functional>
#include <vector>

namespace KWallet
{
class Wallet;
}

/// Model keys in KWallet, in the folder "Freefall", one entry per variable
/// name (OPENROUTER_API_KEY). A key is never written anywhere else: without
/// a wallet it is kept in memory until the app quits.
class KeyStore : public QObject
{
    Q_OBJECT

public:
    using Read = std::function<void(const QString &key)>;
    /// `kept`: the key is in the wallet, not only in memory.
    using Written = std::function<void(bool kept)>;

    explicit KeyStore(QObject *parent = nullptr);
    ~KeyStore() override;

    /// Whether read() answers without the wallet.
    bool inMemory(const QString &name) const;
    /// The key, or an empty string. The wallet may ask the user to unlock it.
    void read(const QString &name, Read then);
    /// The same, but only when the wallet is open: it never asks the user.
    void readIfOpen(const QString &name, Read then);
    /// An empty `key` removes the entry.
    void write(const QString &name, const QString &key, Written then);

private:
    void withWallet(std::function<void(KWallet::Wallet *)> then);
    void open();
    void askIfCreated();
    void opened(bool ok);

    QPointer<KWallet::Wallet> m_wallet;
    bool m_opening = false;
    bool m_creating = false; ///< there was no wallet when it was asked to open
    QTimer m_retry;
    std::vector<std::function<void(KWallet::Wallet *)>> m_waiting;
    QHash<QString, QString> m_memory;
};
