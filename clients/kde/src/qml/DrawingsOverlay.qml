import QtQuick
import org.kde.kirigami as Kirigami
import ai.freefall.kde.app

// What the model draws to show the user something, over the screen it looked
// at. It takes no clicks and no keys (main.cpp).
Window {
    id: overlay

    required property App app

    title: i18n("Freefall's drawings")
    color: "transparent"
    visible: app.drawings.count > 0

    Repeater {
        model: overlay.app.drawings

        DrawingItem {
            id: item

            required drawing
            area: Qt.size(overlay.width, overlay.height)

            NumberAnimation on opacity {
                from: 0
                to: 1
                duration: Kirigami.Units.shortDuration
            }
            NumberAnimation on progress {
                from: 0
                to: 1
                duration: Kirigami.Units.veryLongDuration
                easing.type: Easing.InOutQuad
            }
        }
    }
}
