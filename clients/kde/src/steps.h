#pragma once

#include <QString>

/// One command line of the brain ("click 640 400") in words for the window.
/// A line this does not know is shown as it is.
QString describeStep(const QString &line);

/// The question of a `confirm` event: its command in words, with the reason.
QString describeQuestion(const QString &summary);

/// A model's answer as Markdown for a label: line breaks stay, and nothing in
/// it loads a picture or passes as HTML.
QString answerMarkdown(const QString &text);

/// Why a step was refused, from the client's error code.
QString describeStepError(const QString &error);
