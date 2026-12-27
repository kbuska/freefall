#include "applog.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>

namespace
{
constexpr qint64 maxBytes = 1024 * 1024; // then it starts again; one older file is kept
constexpr qsizetype maxLine = 2000;
}

QString AppLog::path()
{
    // QStandardPaths has the state folder from Qt 6.7 on only.
    QString state = qEnvironmentVariable("XDG_STATE_HOME");
    if (!QDir::isAbsolutePath(state)) {
        state = QDir::homePath() + QStringLiteral("/.local/state");
    }
    return state + QStringLiteral("/freefall/freefall-kde.log");
}

void AppLog::write(const char *part, const QString &line)
{
    const QString name = path();
    QDir().mkpath(QFileInfo(name).path());
    if (QFileInfo(name).size() > maxBytes) {
        const QString older = name + QStringLiteral(".1");
        QFile::remove(older);
        QFile::rename(name, older);
    }
    QFile file(name);
    // The mode is for a new file: only this user reads it.
    if (!file.open(QIODevice::Append | QIODevice::Text, QFile::ReadOwner | QFile::WriteOwner)) {
        return;
    }
    const QString time = QDateTime::currentDateTime().toString(Qt::ISODateWithMs);
    file.write(QStringLiteral("%1 %2: %3\n").arg(time, QLatin1String(part), line.left(maxLine).replace(u'\n', u' ')).toUtf8());
}
