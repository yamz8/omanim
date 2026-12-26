import QtQuick
import QtQuick.Controls

// A few words about what is under the mouse, in the theme's own look.
ToolTip {
    id: tip
    // Beside its parent, on the side one reads towards, rather than under it.
    property bool beside: false

    delay: 600
    margins: 6
    padding: 5
    leftPadding: 8
    rightPadding: 8
    x: !parent ? 0 : !beside ? (parent.width - width) / 2
        : Qt.application.layoutDirection === Qt.RightToLeft ? -width - 8 : parent.width + 8
    y: !parent ? 0 : beside ? (parent.height - height) / 2 : parent.height + 6
    background: Rectangle {
        color: theme.background
        border.color: Qt.alpha(theme.foreground, 0.25)
        radius: Math.min(4, theme.radius)
    }
    contentItem: Text {
        text: tip.text
        color: theme.foreground
        font.pixelSize: theme.textSize
        horizontalAlignment: Text.AlignLeft
    }
}
