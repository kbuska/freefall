import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import ai.freefall.kde.app

Item {
    id: row

    required property App app
    required property int kind
    required property string text
    required property string detail

    readonly property bool isRequest: kind === Messages.Request
    readonly property bool isStep: kind === Messages.Step || kind === Messages.FailedStep
    readonly property bool isError: kind === Messages.Error || kind === Messages.FailedStep

    width: ListView.view.width
    implicitHeight: bubble.implicitHeight

    Accessible.role: Accessible.ListItem
    Accessible.name: detail && isError ? i18nc("a step, and why it failed", "%1: %2", text, detail) : text

    Rectangle {
        id: bubble

        readonly property real most: row.width - Kirigami.Units.largeSpacing * 2 - (row.isRequest ? Kirigami.Units.gridUnit * 3 : 0)

        anchors.right: row.isRequest ? parent.right : undefined
        anchors.left: row.isRequest ? undefined : parent.left
        anchors.leftMargin: Kirigami.Units.largeSpacing
        anchors.rightMargin: Kirigami.Units.largeSpacing
        width: Math.min(most, content.implicitWidth + Kirigami.Units.largeSpacing * 2)
        implicitHeight: content.implicitHeight + (row.isRequest ? Kirigami.Units.largeSpacing * 2 : Kirigami.Units.smallSpacing)
        radius: Kirigami.Units.cornerRadius
        color: row.isRequest ? Kirigami.ColorUtils.tintWithAlpha(Kirigami.Theme.backgroundColor, Kirigami.Theme.highlightColor, 0.2) : "transparent"

        RowLayout {
            id: content

            anchors.fill: parent
            anchors.leftMargin: row.isRequest ? Kirigami.Units.largeSpacing : 0
            anchors.rightMargin: anchors.leftMargin
            spacing: Kirigami.Units.smallSpacing

            Kirigami.Icon {
                Layout.preferredWidth: Kirigami.Units.iconSizes.small
                Layout.preferredHeight: Kirigami.Units.iconSizes.small
                Layout.alignment: Qt.AlignTop
                Layout.topMargin: Math.round(Kirigami.Units.smallSpacing / 2)
                visible: row.isStep || row.isError
                source: row.isError ? "dialog-warning" : "input-mouse"
            }
            Controls.Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                textFormat: row.kind === Messages.Reply ? Text.MarkdownText : Text.PlainText
                text: row.kind === Messages.Reply ? row.app.markdown(row.text)
                    : row.kind === Messages.FailedStep ? i18nc("a step, and why it failed", "%1: %2", row.text, row.detail) : row.text
                color: row.kind === Messages.Error ? Kirigami.Theme.negativeTextColor
                    : row.kind === Messages.Note ? Kirigami.Theme.disabledTextColor
                    : Kirigami.Theme.textColor
            }
        }

        HoverHandler {
            id: hover
        }
        Controls.ToolTip.text: row.detail
        Controls.ToolTip.visible: hover.hovered && row.detail.length > 0 && row.detail !== row.text && !row.isError
        Controls.ToolTip.delay: Kirigami.Units.toolTipDelay
    }
}
