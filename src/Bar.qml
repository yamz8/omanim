import QtQuick
import QtQuick.Controls

// A thin scroll bar. Where it only shows how far along one is, it stays out of
// the way of what it scrolls.
ScrollBar {
    id: bar
    padding: 3
    minimumSize: 0.06
    background: Item {}
    contentItem: Rectangle {
        implicitWidth: 4
        implicitHeight: 4
        radius: Math.min(2, theme.radius)
        color: Qt.alpha(theme.foreground, bar.pressed ? 0.5 : bar.hovered ? 0.4 : 0.22)
        visible: bar.size < 1
    }
}
