import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import ai.freefall.kde.app

// The answer to a request spoken with the shortcut, above every window. It
// never takes the keyboard (main.cpp), and goes away by itself unless the
// pointer is on it.
Window {
    id: overlay

    required property App app

    title: i18n("Freefall's answer")
    color: "transparent"
    width: Kirigami.Units.gridUnit * 28
    height: card.implicitHeight
    visible: app.answer.length > 0

    Timer {
        // Time to notice it, and to read it at an easy pace.
        interval: Math.min(60000, 5000 + overlay.app.answer.length * 70)
        running: overlay.visible && !hover.hovered
        onTriggered: overlay.app.closeAnswer()
    }

    Kirigami.ShadowedRectangle {
        id: card

        anchors.fill: parent
        implicitHeight: content.implicitHeight + Kirigami.Units.largeSpacing * 2
        Kirigami.Theme.colorSet: Kirigami.Theme.Window
        Kirigami.Theme.inherit: false
        color: Kirigami.Theme.backgroundColor
        radius: Kirigami.Units.cornerRadius * 2
        border.width: 1
        border.color: overlay.app.answerFailed ? Kirigami.Theme.negativeTextColor : Kirigami.Theme.highlightColor

        HoverHandler {
            id: hover
        }

        ColumnLayout {
            id: content

            anchors.fill: parent
            anchors.margins: Kirigami.Units.largeSpacing
            spacing: Kirigami.Units.smallSpacing

            RowLayout {
                Layout.fillWidth: true
                spacing: Kirigami.Units.smallSpacing

                Kirigami.Icon {
                    Layout.preferredWidth: Kirigami.Units.iconSizes.small
                    Layout.preferredHeight: Kirigami.Units.iconSizes.small
                    source: overlay.app.answerFailed ? "dialog-warning" : "ai.freefall.app"
                }
                Controls.Label {
                    Layout.fillWidth: true
                    text: overlay.app.answerTo.length > 0 ? overlay.app.answerTo : i18n("Freefall")
                    textFormat: Text.PlainText
                    elide: Text.ElideRight
                    color: Kirigami.Theme.disabledTextColor
                }
                Controls.ToolButton {
                    icon.name: "window"
                    text: i18n("Open Freefall")
                    display: Controls.AbstractButton.IconOnly
                    onClicked: overlay.app.closeAnswer(true)
                    Controls.ToolTip.text: text
                    Controls.ToolTip.visible: hovered
                    Controls.ToolTip.delay: Kirigami.Units.toolTipDelay
                }
                Controls.ToolButton {
                    icon.name: "window-close"
                    text: i18n("Close")
                    display: Controls.AbstractButton.IconOnly
                    onClicked: overlay.app.closeAnswer()
                }
            }
            Controls.ScrollView {
                id: scroll

                Layout.fillWidth: true
                Layout.preferredHeight: Math.min(answer.implicitHeight, Kirigami.Units.gridUnit * 16)
                contentWidth: availableWidth

                Controls.Label {
                    id: answer

                    width: scroll.availableWidth
                    text: overlay.app.answerIsMarkdown ? overlay.app.markdown(overlay.app.answer) : overlay.app.answer
                    textFormat: overlay.app.answerIsMarkdown ? Text.MarkdownText : Text.PlainText
                    wrapMode: Text.Wrap
                    font.pointSize: Kirigami.Theme.defaultFont.pointSize * 1.1
                }
            }
            DoItRow {
                Layout.fillWidth: true
                app: overlay.app
            }
            RowLayout {
                visible: overlay.app.waiting
                spacing: Kirigami.Units.smallSpacing

                Kirigami.Icon {
                    Layout.preferredWidth: Kirigami.Units.iconSizes.small
                    Layout.preferredHeight: Kirigami.Units.iconSizes.small
                    source: "audio-input-microphone-symbolic"
                    isMask: true
                    color: Kirigami.Theme.negativeTextColor
                }
                Controls.Label {
                    Layout.fillWidth: true
                    text: overlay.app.signText
                    elide: Text.ElideRight
                    font.bold: true
                }
            }
        }
    }
}
