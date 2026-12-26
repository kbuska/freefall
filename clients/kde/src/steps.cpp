#include "steps.h"

#include <KLocalizedString>
#include <QRegularExpression>

namespace
{
/// The text between the first and the last quote of `line`.
QString quoted(const QString &line)
{
    const auto from = line.indexOf(u'"');
    const auto to = line.lastIndexOf(u'"');
    return to > from ? line.mid(from + 1, to - from - 1) : QString();
}
}

QString describeStep(const QString &line)
{
    const QString text = line.trimmed();
    const QStringList word = text.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
    const QString verb = word.value(0);
    const QString x = word.value(1);
    const QString y = word.value(2);
    if (verb == QLatin1String("click") && word.size() >= 3) {
        if (word.contains(QStringLiteral("right"))) {
            return i18n("Right-click at %1, %2", x, y);
        }
        return i18n("Click at %1, %2", x, y);
    }
    if (verb == QLatin1String("double") && word.size() >= 3) {
        return i18n("Double-click at %1, %2", x, y);
    }
    if (verb == QLatin1String("move") && word.size() >= 3) {
        return i18n("Move the pointer to %1, %2", x, y);
    }
    if (verb == QLatin1String("drag") && word.size() >= 5) {
        return i18n("Drag from %1, %2 to %3, %4", x, y, word.at(3), word.at(4));
    }
    if (verb == QLatin1String("scroll") && word.size() >= 5) {
        const int dx = word.at(3).toInt();
        const int dy = word.at(4).toInt();
        if (dy != 0) {
            return dy > 0 ? i18n("Scroll down") : i18n("Scroll up");
        }
        return dx > 0 ? i18n("Scroll right") : i18n("Scroll left");
    }
    if (verb == QLatin1String("type") && !quoted(text).isEmpty()) {
        return i18n("Type “%1”", quoted(text));
    }
    if (verb == QLatin1String("press") && word.size() == 2 && !x.startsWith(u'#')) {
        return i18n("Press %1", x);
    }
    if (verb == QLatin1String("open") && !quoted(text).isEmpty()) {
        return i18n("Open %1", quoted(text));
    }
    return text;
}

QString describeStepError(const QString &error)
{
    if (error == QLatin1String("no_frame_mapping")) {
        return i18n("the screen changed before this step");
    }
    if (error.contains(QLatin1String("stopped by the user")) || error.contains(QLatin1String("interrupted by the user"))) {
        return i18n("you stopped it");
    }
    return error;
}
