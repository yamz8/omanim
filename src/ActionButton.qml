import QtQuick
import QtQuick.Controls

// A quiet button: its caption, and the key that does the same.
AbstractButton {
    id: button
    property bool strong: false
    property string hint: ""

    focusPolicy: Qt.NoFocus
    Accessible.name: text
    hoverEnabled: true
    leftPadding: 12
    rightPadding: 12
    implicitHeight: 32
    implicitWidth: contentItem.implicitWidth + leftPadding + rightPadding
    opacity: enabled ? 1 : 0.4

    ToolTip.visible: hovered && hint !== ""
    ToolTip.text: hint
    ToolTip.delay: 600

    readonly property bool lit: strong || checked
    background: Rectangle {
        radius: theme.radius
        color: button.lit ? theme.accent : button.hovered ? Qt.alpha(theme.foreground, 0.14) : Qt.alpha(theme.foreground, 0.07)
    }
    contentItem: Text {
        text: button.text
        font.pixelSize: theme.textSize + 1
        color: button.lit ? theme.accentForeground : theme.foreground
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
        // Some languages need more room than a narrow button has.
        fontSizeMode: Text.HorizontalFit
        minimumPixelSize: 8
    }
}
