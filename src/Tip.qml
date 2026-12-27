import QtQuick
import QtQuick.Controls
import QtQuick.Window

// A few words about what is under the mouse, in the theme's own look.
ToolTip {
    id: tip
    // Beside its parent, on the side one reads towards, rather than under it.
    property bool beside: false

    // Its words stay while it fades, when there are no more to say.
    property string words
    onTextChanged: if (text !== "") words = text
    Component.onCompleted: words = text

    // Long ones go on under themselves, inside the window.
    width: Math.min(implicitWidth, (parent && parent.Window.window ? parent.Window.window.width : 480) - 2 * margins)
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
        text: tip.words
        color: theme.foreground
        font.pixelSize: theme.textSize
        horizontalAlignment: Text.AlignLeft
        wrapMode: Text.Wrap
    }
}
