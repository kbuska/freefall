import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import ai.freefall.kde.app

// Under a plan: the switch was off, so nothing was done yet.
Flow {
    id: row

    required property App app

    spacing: Kirigami.Units.smallSpacing
    visible: app.canDoIt

    Controls.Button {
        icon.name: "media-playback-start"
        text: i18n("Do It")
        onClicked: row.app.doIt(false)
        Controls.ToolTip.text: i18n("Freefall clicks and types for this request only")
        Controls.ToolTip.visible: hovered
        Controls.ToolTip.delay: Kirigami.Units.toolTipDelay
    }
    Controls.Button {
        text: i18n("Do It and Turn On Clicking")
        onClicked: row.app.doIt(true)
        Controls.ToolTip.text: i18n("Turns on “Click and type for me” until you quit Freefall")
        Controls.ToolTip.visible: hovered
        Controls.ToolTip.delay: Kirigami.Units.toolTipDelay
    }
}
