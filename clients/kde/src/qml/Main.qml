import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import ai.freefall.kde.app

Kirigami.ApplicationWindow {
    id: root

    required property App app

    title: i18n("Freefall")
    width: Kirigami.Units.gridUnit * 24
    height: Kirigami.Units.gridUnit * 34
    minimumWidth: Kirigami.Units.gridUnit * 18
    minimumHeight: Kirigami.Units.gridUnit * 20

    function openSettings() {
        if (pageStack.layers.depth === 1) {
            pageStack.layers.push(Qt.resolvedUrl("SettingsPage.qml"), { app: root.app });
        }
    }

    Connections {
        target: root.app
        function onSettingsNeeded() {
            root.openSettings();
        }
        function onStateChanged() {
            // The consent buttons had the focus and are gone now.
            if (!root.app.askingConsent && !root.app.confirming && root.active && root.pageStack.layers.depth === 1) {
                field.forceActiveFocus();
            }
        }
    }

    pageStack.initialPage: Kirigami.ScrollablePage {
        id: page

        title: i18n("Freefall")

        actions: [
            Kirigami.Action {
                text: root.app.modelLabel
                icon.name: "configure"
                tooltip: i18n("Settings: model and key")
                shortcut: StandardKey.Preferences
                enabled: !root.app.busy
                onTriggered: root.openSettings()
            },
            Kirigami.Action {
                text: i18n("Keep open")
                icon.name: "window-pin"
                tooltip: i18n("Keep this window open while Freefall works. The model does not see it.")
                visible: root.app.canStayOpen
                checkable: true
                checked: root.app.stayOpen
                onToggled: root.app.stayOpen = checked
            },
            Kirigami.Action {
                text: i18n("Clear")
                icon.name: "edit-clear-history"
                displayHint: Kirigami.DisplayHint.AlwaysHide
                enabled: !root.app.busy && root.app.messages.count > 0
                onTriggered: root.app.messages.clear()
            }
        ]

        ListView {
            id: list

            model: root.app.messages
            spacing: Kirigami.Units.smallSpacing
            topMargin: Kirigami.Units.largeSpacing
            bottomMargin: Kirigami.Units.largeSpacing
            onCountChanged: Qt.callLater(positionViewAtEnd)
            delegate: MessageDelegate {
                app: root.app
            }

            Kirigami.PlaceholderMessage {
                anchors.centerIn: parent
                width: parent.width - Kirigami.Units.gridUnit * 4
                visible: list.count === 0
                icon.name: "ai.freefall.app"
                text: i18n("What do you want to do?")
                explanation: (root.app.acting
                    ? i18n("Freefall looks at your screen, then clicks and types for you.")
                    : i18n("Freefall looks at your screen and shows you what to do. It doesn't click or type."))
                    + (root.app.stayOpen ? "" : " " + i18n("Its window hides meanwhile."))
            }
        }

        footer: ColumnLayout {
            spacing: 0

            ConsentCard {
                Layout.fillWidth: true
                Layout.margins: Kirigami.Units.largeSpacing
                visible: root.app.askingConsent
                app: root.app
            }

            ConfirmCard {
                Layout.fillWidth: true
                Layout.margins: Kirigami.Units.largeSpacing
                visible: root.app.confirming
                app: root.app
            }

            RowLayout {
                Layout.fillWidth: true
                Layout.leftMargin: Kirigami.Units.largeSpacing
                Layout.rightMargin: Kirigami.Units.largeSpacing
                Layout.topMargin: Kirigami.Units.smallSpacing
                visible: root.app.busy && !root.app.askingConsent && !root.app.confirming
                spacing: Kirigami.Units.smallSpacing

                Controls.BusyIndicator {
                    Layout.preferredWidth: Kirigami.Units.iconSizes.small
                    Layout.preferredHeight: Kirigami.Units.iconSizes.small
                    running: visible
                }
                Controls.Label {
                    Layout.fillWidth: true
                    text: root.app.status
                    elide: Text.ElideRight
                    color: Kirigami.Theme.disabledTextColor
                }
            }

            DoItRow {
                Layout.fillWidth: true
                Layout.margins: Kirigami.Units.largeSpacing
                app: root.app
            }

            RowLayout {
                Layout.fillWidth: true
                Layout.leftMargin: Kirigami.Units.largeSpacing
                Layout.rightMargin: Kirigami.Units.largeSpacing
                Layout.topMargin: Kirigami.Units.smallSpacing
                visible: root.app.provider !== App.Demo && !root.app.askingConsent && !root.app.confirming
                spacing: Kirigami.Units.smallSpacing

                Controls.Switch {
                    id: act

                    text: i18n("Click and type for me")
                    enabled: root.app.canAct && !root.app.busy
                    checked: root.app.acting
                    onToggled: root.app.acting = checked
                }
                Controls.Label {
                    Layout.fillWidth: true
                    visible: root.app.acting || !root.app.canAct
                    horizontalAlignment: Text.AlignRight
                    wrapMode: Text.Wrap
                    text: root.app.canAct
                        ? i18n("Stop: %1", root.app.stopShortcut)
                        : i18n("Needs a key for “Stop Freefall” in System Settings > Shortcuts")
                    color: Kirigami.Theme.disabledTextColor
                }
            }

            RowLayout {
                Layout.fillWidth: true
                Layout.margins: Kirigami.Units.largeSpacing
                spacing: Kirigami.Units.smallSpacing

                Controls.TextField {
                    id: field

                    Layout.fillWidth: true
                    focus: true
                    placeholderText: i18n("Ask for something on your screen")
                    Accessible.name: placeholderText
                    onAccepted: send.clicked()
                }
                Controls.Button {
                    id: talk

                    visible: !root.app.busy || root.app.listening
                    icon.name: "audio-input-microphone"
                    text: root.app.handsFree ? i18n("Stop listening") : i18n("Hold to talk")
                    display: Controls.AbstractButton.IconOnly
                    highlighted: root.app.listening || root.app.handsFree
                    // The field gets the focus back when the window does;
                    // Space on this button works like the mouse.
                    onPressed: root.app.startTalking(true)
                    onReleased: root.app.stopTalking()
                    onCanceled: root.app.stopTalking()
                    Controls.ToolTip.text: root.app.talkShortcut.length > 0
                        ? i18nc("%1 is a key combination", "Hold and talk, or hold %1 anywhere. A short tap keeps listening.", root.app.talkShortcut)
                        : text
                    Controls.ToolTip.visible: hovered && !pressed
                    Controls.ToolTip.delay: Kirigami.Units.toolTipDelay
                }
                Controls.Button {
                    id: send

                    visible: !root.app.busy
                    enabled: field.text.trim().length > 0
                    icon.name: "document-send"
                    text: i18n("Ask")
                    onClicked: {
                        if (enabled && !root.app.busy) {
                            root.app.send(field.text);
                            field.clear();
                        }
                    }
                }
                Controls.Button {
                    visible: root.app.busy && !root.app.listening
                    icon.name: "process-stop"
                    text: i18n("Stop")
                    onClicked: root.app.stop()
                }
            }
        }
    }

    onActiveChanged: {
        if (active && pageStack.layers.depth === 1) {
            field.forceActiveFocus();
        }
    }
}
