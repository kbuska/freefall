import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import ai.freefall.kde.app

// A step that needs the user's yes. No answer within a minute is a no.
Kirigami.AbstractCard {
    id: card

    required property App app

    contentItem: ColumnLayout {
        spacing: Kirigami.Units.largeSpacing

        Kirigami.Heading {
            Layout.fillWidth: true
            level: 3
            wrapMode: Text.Wrap
            text: card.app.confirmTyping ? i18n("Let Freefall type this?") : i18n("Let Freefall do this?")
        }
        Controls.Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            textFormat: Text.PlainText
            maximumLineCount: 8
            elide: Text.ElideRight
            text: card.app.confirmText
        }
        Controls.Label {
            Layout.fillWidth: true
            visible: card.app.confirmTyping
            wrapMode: Text.Wrap
            text: i18n("Check that the focus isn't in a password field.")
            color: Kirigami.Theme.disabledTextColor
        }
        // Buttons wrap: three do not fit beside each other in a narrow window.
        Flow {
            Layout.fillWidth: true
            layoutDirection: Qt.RightToLeft
            spacing: Kirigami.Units.smallSpacing

            Controls.Button {
                text: card.app.confirmTyping ? i18n("Allow Once") : i18n("Allow")
                icon.name: "dialog-ok-apply"
                onClicked: card.app.answerConfirm(true)
            }
            Controls.Button {
                text: i18n("Allow Typing for This Request")
                visible: card.app.confirmTyping
                onClicked: card.app.answerConfirm(true, true)
            }
            Controls.Button {
                text: i18n("Don't Allow")
                onClicked: card.app.answerConfirm(false)
            }
        }
    }
}
