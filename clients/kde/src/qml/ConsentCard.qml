import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import ai.freefall.kde.app

// Who gets the screen, asked before it is opened. The client keeps the answer
// and asks again when someone new is on the list.
Kirigami.AbstractCard {
    id: card

    required property App app

    readonly property bool local: app.recipients.length === 0

    contentItem: ColumnLayout {
        spacing: Kirigami.Units.largeSpacing

        Kirigami.Heading {
            Layout.fillWidth: true
            level: 3
            wrapMode: Text.Wrap
            text: card.local ? i18n("Let Freefall look at your screen?")
                : card.app.voice === App.VoiceOpenRouter ? i18n("Send your screen and your voice to %1?", card.app.recipients.join(", "))
                : i18n("Send your screen to %1?", card.app.recipients.join(", "))
        }
        Controls.Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: card.local
                ? i18n("While a request runs, the model on this computer gets pictures of your whole screen and what you type or say to it. Nothing leaves your computer.")
                : i18n("While a request runs, Freefall sends pictures of your whole screen and what you type or say to it. Close anything you don't want to share, such as a password manager.")
        }
        Controls.Label {
            Layout.fillWidth: true
            visible: !card.local && card.app.voice !== App.VoiceOff && text.length > 0
            wrapMode: Text.Wrap
            text: {
                const voice = card.app.voice === App.VoiceOpenRouter
                    ? i18n("When you talk, your voice goes out while you hold the key.") : "";
                const screen = card.app.prepareEarly
                    ? i18n("In a pause, so do a picture of your screen and your words, before you let go. What went out can't be taken back. Freefall clicks and types only after you let go.") : "";
                return (voice + " " + screen).trim();
            }
        }
        RowLayout {
            Layout.alignment: Qt.AlignRight
            spacing: Kirigami.Units.smallSpacing

            Controls.Button {
                text: i18n("Don't Send")
                visible: !card.local
                onClicked: card.app.answerConsent(false)
            }
            Controls.Button {
                text: i18n("Don't Allow")
                visible: card.local
                onClicked: card.app.answerConsent(false)
            }
            Controls.Button {
                text: card.local ? i18n("Allow") : i18n("Send")
                icon.name: "dialog-ok-apply"
                onClicked: card.app.answerConsent(true)
            }
        }
    }
}
