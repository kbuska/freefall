#pragma once

#include <QString>

/// The app's log file: what the engine printed, how each request went and
/// what the speech model's setup said, to find out later why something failed.
/// It stays on this computer. No keys, no pictures, no recordings, and not
/// what the user said or typed.
namespace AppLog
{
/// $XDG_STATE_HOME/freefall/freefall-kde.log, by default in ~/.local/state.
QString path();
/// Adds `line` with the time and the part it is from. Never fails: without a
/// place to write, there is no log.
void write(const char *part, const QString &line);
}
