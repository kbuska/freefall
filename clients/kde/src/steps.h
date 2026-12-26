#pragma once

#include <QString>

/// One command line of the brain ("click 640 400") in words for the window.
/// A line this does not know is shown as it is.
QString describeStep(const QString &line);

/// Why a step was refused, from the client's error code.
QString describeStepError(const QString &error);
