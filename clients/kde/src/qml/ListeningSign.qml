import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import ai.freefall.kde.app

// Above every window for as long as the microphone is open. It takes no
// clicks and no keys (main.cpp).
Window {
    id: sign

    required property App app

    title: i18n("Freefall is listening")
    color: "transparent"
    width: card.implicitWidth
    height: card.implicitHeight
    // In the same place as an answer, which says it too then.
    visible: app.signText.length > 0 && !(app.waiting && app.answer.length > 0)

    Kirigami.ShadowedRectangle {
        id: card

        anchors.fill: parent
        implicitWidth: Math.max(Kirigami.Units.gridUnit * 16, content.implicitWidth + Kirigami.Units.gridUnit * 2)
        implicitHeight: content.implicitHeight + Kirigami.Units.gridUnit
        Kirigami.Theme.colorSet: Kirigami.Theme.Window
        Kirigami.Theme.inherit: false
        color: Kirigami.Theme.backgroundColor
        radius: height / 2
        border.width: 2
        border.color: sign.app.hearing ? Kirigami.Theme.negativeTextColor : Kirigami.Theme.disabledTextColor

        RowLayout {
            id: content

            anchors.centerIn: parent
            spacing: Kirigami.Units.largeSpacing

            Kirigami.Icon {
                Layout.preferredWidth: Kirigami.Units.iconSizes.medium
                Layout.preferredHeight: Kirigami.Units.iconSizes.medium
                source: sign.app.listening ? "audio-input-microphone-symbolic" : "system-run-symbolic"
                isMask: true
                color: sign.app.hearing ? Kirigami.Theme.negativeTextColor : Kirigami.Theme.disabledTextColor
            }
            ColumnLayout {
                spacing: Kirigami.Units.smallSpacing

                Controls.Label {
                    text: sign.app.signText
                    font.bold: true
                }
                // Before the user has said anything, so a plan is no surprise.
                Controls.Label {
                    visible: sign.app.listening
                    text: sign.app.modeText
                    font: Kirigami.Theme.smallFont
                    color: Kirigami.Theme.disabledTextColor
                }
                // The end of what was said so far: the newest words matter.
                Controls.Label {
                    Layout.fillWidth: true
                    Layout.maximumWidth: Kirigami.Units.gridUnit * 28
                    visible: text.length > 0
                    text: sign.app.words
                    textFormat: Text.PlainText
                    elide: Text.ElideLeft
                    maximumLineCount: 1
                }
                // Moves with the voice, so a muted microphone shows.
                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: Kirigami.Units.smallSpacing
                    visible: sign.app.hearing
                    radius: height / 2
                    color: Kirigami.ColorUtils.tintWithAlpha(Kirigami.Theme.backgroundColor, Kirigami.Theme.textColor, 0.2)

                    Rectangle {
                        width: parent.width * sign.app.level
                        height: parent.height
                        radius: parent.radius
                        color: Kirigami.Theme.negativeTextColor
                        Behavior on width {
                            NumberAnimation {
                                duration: Kirigami.Units.shortDuration
                            }
                        }
                    }
                }
            }
        }
    }
}
