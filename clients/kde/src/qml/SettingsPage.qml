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
                visible: page.app.provider === App.OpenRouter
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
