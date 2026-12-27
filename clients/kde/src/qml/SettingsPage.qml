import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import ai.freefall.kde.app

Kirigami.ScrollablePage {
    id: page

    required property App app

    title: i18n("Settings")

    Component.onCompleted: app.loadModels()

    header: ColumnLayout {
        spacing: Kirigami.Units.largeSpacing

        ColumnLayout {
            Layout.fillWidth: true
            Layout.margins: Kirigami.Units.largeSpacing
            spacing: Kirigami.Units.smallSpacing

            Kirigami.Heading {
                level: 4
                text: i18n("Where the model runs")
            }
            Controls.RadioButton {
                text: i18n("OpenRouter (your key)")
                checked: page.app.provider === App.OpenRouter
                onClicked: page.app.provider = App.OpenRouter
            }
            Controls.RadioButton {
                text: i18n("This computer (Ollama, LM Studio or vLLM)")
                checked: page.app.provider === App.Local
                onClicked: page.app.provider = App.Local
            }
            Controls.RadioButton {
                text: i18n("Demo (no model, simulated screen)")
                checked: page.app.provider === App.Demo
                onClicked: page.app.provider = App.Demo
            }

            ColumnLayout {
                Layout.fillWidth: true
                Layout.topMargin: Kirigami.Units.largeSpacing
                visible: page.app.severalScreens()
                spacing: Kirigami.Units.smallSpacing

                Kirigami.Heading {
                    level: 4
                    text: i18n("Monitors")
                }
                Controls.Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: Kirigami.Theme.disabledTextColor
                    text: again.asked ? i18n("The next request asks which monitors to share.") : i18n("Freefall looks at the monitor your mouse is on, if you share it.")
                }
                Controls.Button {
                    id: again

                    property bool asked: false

                    text: i18n("Choose monitors again")
                    enabled: !asked
                    onClicked: {
                        page.app.pickScreensAgain();
                        asked = true;
                    }
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                Layout.topMargin: Kirigami.Units.largeSpacing
                spacing: Kirigami.Units.smallSpacing

                visible: page.app.provider === App.Local

                Kirigami.Heading {
                    level: 4
                    text: i18n("Holo, a model made for clicking (runs in Ollama)")
                }
                RowLayout {
                    Layout.fillWidth: true

                    Controls.ComboBox {
                        Layout.fillWidth: true
                        Accessible.name: i18n("Holo size")
                        enabled: !page.app.screenModel.downloading
                        textRole: "text"
                        valueRole: "value"
                        model: [
                            { text: i18n("Holo 3.1 4B, faster (3.4 GB)"), value: "ollama:holo3.1-freefall:4b" },
                            { text: i18n("Holo 3.1 9B, more accurate (6.3 GB)"), value: "ollama:holo3.1-freefall:9b" }
                        ]
                        currentIndex: page.app.screenModelSpec.endsWith(":9b") ? 1 : 0
                        onActivated: page.app.screenModelSpec = currentValue
                    }
                    Controls.Button {
                        visible: !page.app.screenModel.ready && !page.app.screenModel.downloading
                        icon.name: "download"
                        text: i18n("Download")
                        onClicked: page.app.screenModel.download()
                    }
                    Controls.Button {
                        visible: page.app.screenModel.downloading
                        text: i18n("Cancel")
                        onClicked: page.app.screenModel.cancel()
                    }
                    Controls.Button {
                        visible: page.app.screenModel.ready && page.app.model !== page.app.screenModelSpec
                        text: i18n("Use")
                        onClicked: page.app.chooseModel(page.app.screenModelSpec)
                    }
                    Controls.Button {
                        visible: page.app.screenModel.ready
                        text: i18n("Remove")
                        onClicked: page.app.screenModel.remove()
                    }
                }
                Controls.ProgressBar {
                    Layout.fillWidth: true
                    visible: page.app.screenModel.downloading
                    value: page.app.screenModel.progress
                }
                Controls.Label {
                    Layout.fillWidth: true
                    visible: text.length > 0
                    wrapMode: Text.Wrap
                    text: page.app.screenModel.problem
                    color: Kirigami.Theme.negativeTextColor
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                Layout.topMargin: Kirigami.Units.largeSpacing
                spacing: Kirigami.Units.smallSpacing

                Kirigami.Heading {
                    level: 4
                    text: i18n("Voice")
                }
                Controls.ComboBox {
                    id: voice

                    Layout.fillWidth: true
                    Accessible.name: i18n("Voice")
                    textRole: "text"
                    valueRole: "value"
                    model: [
                        { text: i18n("Off"), value: App.VoiceOff },
                        { text: i18n("OpenRouter, while you talk"), value: App.VoiceOpenRouter },
                        { text: i18n("Whisper on this computer"), value: App.VoiceLocal }
                    ]
                    Component.onCompleted: currentIndex = indexOfValue(page.app.voice)
                    onActivated: page.app.voice = currentValue
                }
                Controls.Label {
                    Layout.fillWidth: true
                    visible: page.app.voice !== App.VoiceOff
                    wrapMode: Text.Wrap
                    color: Kirigami.Theme.disabledTextColor
                    text: {
                        const how = page.app.talkShortcut.length > 0
                            ? i18nc("%1 is a key combination", "Hold %1 or the microphone button, talk, then let go.", page.app.talkShortcut)
                            : i18n("Hold the microphone button, talk, then let go.");
                        const where = page.app.voice === App.VoiceOpenRouter
                            ? i18n("Your voice goes to OpenRouter while you talk: to Voxtral for live words, or to Whisper when that is not available.")
                            : i18n("Recordings stay on this computer.");
                        return how + " " + where;
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    visible: page.app.voice === App.VoiceLocal

                    Controls.ComboBox {
                        Layout.fillWidth: true
                        Accessible.name: i18n("Speech model")
                        enabled: !page.app.speechModel.downloading
                        textRole: "text"
                        valueRole: "value"
                        model: [
                            { text: i18n("Small, faster (250 MB)"), value: "whisper:small" },
                            { text: i18n("Large v3 turbo, more accurate (1.1 GB)"), value: "whisper:turbo" }
                        ]
                        Component.onCompleted: currentIndex = indexOfValue(page.app.voiceModel)
                        onActivated: page.app.voiceModel = currentValue
                    }
                    Controls.Button {
                        visible: !page.app.speechModel.ready && !page.app.speechModel.downloading
                        icon.name: "download"
                        text: i18n("Download")
                        onClicked: page.app.speechModel.download()
                    }
                    Controls.Button {
                        visible: page.app.speechModel.downloading
                        text: i18n("Cancel")
                        onClicked: page.app.speechModel.cancel()
                    }
                    Controls.Button {
                        visible: page.app.speechModel.ready
                        text: i18n("Remove")
                        onClicked: page.app.speechModel.remove()
                    }
                }
                Controls.Label {
                    visible: language.visible
                    text: i18n("You speak")
                }
                Controls.ComboBox {
                    id: language

                    Layout.fillWidth: true
                    visible: page.app.voice !== App.VoiceOff
                    Accessible.name: i18n("The language you speak")
                    textRole: "text"
                    valueRole: "value"
                    model: page.app.languages
                    Component.onCompleted: currentIndex = indexOfValue(page.app.language)
                    onActivated: page.app.language = currentValue
                }
                Controls.CheckBox {
                    id: prepareEarly

                    Layout.fillWidth: true
                    visible: page.app.voice !== App.VoiceOff && page.app.provider !== App.Demo
                    text: i18n("Prepare the first step while I talk")
                    checked: page.app.prepareEarly
                    onToggled: page.app.prepareEarly = checked
                }
                Controls.Label {
                    Layout.fillWidth: true
                    visible: prepareEarly.visible
                    wrapMode: Text.Wrap
                    color: Kirigami.Theme.disabledTextColor
                    text: i18n("When you pause, the model already gets your screen and your words. Freefall does nothing with its answer until you let go, and drops it if you go on talking. A request can then use up to two more model calls.")
                }
                Controls.ProgressBar {
                    Layout.fillWidth: true
                    visible: page.app.voice === App.VoiceLocal && page.app.speechModel.downloading
                    value: page.app.speechModel.progress
                }
                Controls.Label {
                    Layout.fillWidth: true
                    visible: page.app.voice === App.VoiceLocal && text.length > 0
                    wrapMode: Text.Wrap
                    text: page.app.speechModel.problem
                    color: Kirigami.Theme.negativeTextColor
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                Layout.topMargin: Kirigami.Units.largeSpacing
                visible: page.app.provider === App.OpenRouter || page.app.voice === App.VoiceOpenRouter
                spacing: Kirigami.Units.smallSpacing

                Kirigami.Heading {
                    level: 4
                    text: i18n("OpenRouter key")
                }
                RowLayout {
                    Layout.fillWidth: true

                    Kirigami.PasswordField {
                        id: key

                        Layout.fillWidth: true
                        placeholderText: page.app.keySaved ? i18n("Saved in KWallet. Paste a new one to replace it.") : i18n("Paste your key")
                        Accessible.name: i18n("OpenRouter key")
                        onAccepted: save.clicked()
                    }
                    Controls.Button {
                        id: save

                        text: i18n("Save")
                        enabled: key.text.trim().length > 0
                        onClicked: {
                            page.app.saveKey(key.text);
                            key.clear();
                        }
                    }
                    Controls.Button {
                        text: i18n("Remove")
                        visible: page.app.keySaved
                        onClicked: page.app.removeKey()
                    }
                }
                Controls.Label {
                    Layout.fillWidth: true
                    visible: text.length > 0
                    wrapMode: Text.Wrap
                    text: page.app.keyMessage
                    color: Kirigami.Theme.disabledTextColor
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                Layout.topMargin: Kirigami.Units.largeSpacing
                visible: page.app.provider !== App.Demo
                spacing: Kirigami.Units.smallSpacing

                Kirigami.Heading {
                    level: 4
                    text: i18n("Model")
                }
                Controls.Label {
                    Layout.fillWidth: true
                    elide: Text.ElideMiddle
                    text: page.app.model.length > 0 ? i18n("In use: %1", page.app.model) : i18n("None chosen yet")
                }
                RowLayout {
                    Layout.fillWidth: true

                    Kirigami.SearchField {
                        Layout.fillWidth: true
                        placeholderText: i18n("Search models")
                        onTextChanged: page.app.models.filter = text
                    }
                    Controls.Button {
                        icon.name: "view-refresh"
                        text: i18n("Refresh")
                        display: Controls.AbstractButton.IconOnly
                        enabled: !page.app.models.loading
                        onClicked: page.app.loadModels()
                        Controls.ToolTip.text: text
                        Controls.ToolTip.visible: hovered
                        Controls.ToolTip.delay: Kirigami.Units.toolTipDelay
                    }
                }
            }
        }
    }

    ListView {
        id: list

        model: page.app.models
        reuseItems: true

        delegate: Controls.ItemDelegate {
            id: item

            required property string spec
            required property string name
            required property string detail

            width: ListView.view.width
            highlighted: spec === page.app.model
            Accessible.name: name
            onClicked: page.app.chooseModel(spec)

            contentItem: RowLayout {
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 0

                    Controls.Label {
                        Layout.fillWidth: true
                        text: item.name
                        elide: Text.ElideRight
                        textFormat: Text.PlainText
                    }
                    Controls.Label {
                        Layout.fillWidth: true
                        text: item.detail
                        elide: Text.ElideRight
                        textFormat: Text.PlainText
                        font: Kirigami.Theme.smallFont
                        opacity: 0.7
                    }
                }
                Kirigami.Icon {
                    Layout.preferredWidth: Kirigami.Units.iconSizes.small
                    Layout.preferredHeight: Kirigami.Units.iconSizes.small
                    visible: item.highlighted
                    source: "checkmark"
                }
            }
        }

        Controls.BusyIndicator {
            anchors.centerIn: parent
            running: page.app.models.loading
            visible: running
        }
        Kirigami.PlaceholderMessage {
            anchors.centerIn: parent
            width: parent.width - Kirigami.Units.gridUnit * 4
            visible: !page.app.models.loading && list.count === 0
            text: page.app.provider === App.Demo ? i18n("The demo plays a fixed script on a simulated screen. Your own screen is not used.")
                : page.app.models.problem.length > 0 ? page.app.models.problem
                : i18n("No model matches")
        }
    }
}
