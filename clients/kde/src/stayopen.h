#pragma once

#include <QObject>
#include <QTimer>

class QWindow;

/// Keeps a window open while Freefall works. Plasma (6.6 or newer) leaves it
/// out of the picture the model gets, another window gets the keyboard, and
/// while Freefall clicks, the clicks go through it. If any of that can't be
/// had, the window hides instead.
class StayOpen : public QObject
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "ai.freefall.StayOpen")

public:
    explicit StayOpen(QWindow *window);

    /// Out of the way of the request that starts.
    void aside(bool clicksGoThrough);
    /// A window like any other again, above the rest, and with the keyboard if
    /// `keyboard`.
    void back(bool keyboard = false);

public Q_SLOTS:
    /// KWin's answer to the script of request `id`.
    Q_SCRIPTABLE void asideDone(int id, bool ok, bool wasAbove);

Q_SIGNALS:
    void failed();

private:
    void ask();
    bool run(const QString &script);
    void giveUp(const QString &why);

    QWindow *m_window;
    QTimer m_late;
    int m_id = 0;
    int m_scripts = 0;
    bool m_wanted = false; ///< between aside() and back()
    bool m_clicksGoThrough = false;
    bool m_aside = false; ///< KWin did it
    bool m_wasAbove = false; ///< the user's own "Keep above others"
};
