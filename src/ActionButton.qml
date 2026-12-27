import QtQuick
import QtQuick.Controls

// A quiet button: its caption, and the key that does the same.
AbstractButton {
    id: button
    // The one thing a sheet is for.
    property bool strong: false
    // Switched on, it changes what the hand does, and has to be seen.
    property bool mode: false
    // One of a row, which needs no box of its own till it is pointed at.
    property bool plain: false
    property string hint: ""
    property bool beside: false
    property int pad: 12

    focusPolicy: Qt.NoFocus
    Accessible.name: text
    hoverEnabled: true
    leftPadding: pad
    rightPadding: pad
    implicitHeight: 32
    implicitWidth: contentItem.implicitWidth + leftPadding + rightPadding
    opacity: enabled ? 1 : 0.4

    readonly property bool lit: strong || (mode && checked)
    background: Rectangle {
        radius: theme.radius
        color: button.lit ? theme.accent
            : Qt.alpha(theme.foreground, button.checked || button.down ? 0.16 : button.hovered ? 0.12 : button.plain ? 0 : 0.07)
        // Chosen, without shouting as loud as the button to press.
        border.width: button.checked && !button.lit ? 1 : 0
        border.color: Qt.alpha(theme.foreground, 0.45)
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
    Loader {
        // Pressed, it needs no more telling.
        property bool used: false
        Connections {
            target: button
            function onPressed() { hinting.used = true }
            function onHoveredChanged() { hinting.used = false }
        }
        id: hinting
        active: button.hovered && !used && button.hint !== ""
        sourceComponent: Tip {
            parent: button
            visible: true
            beside: button.beside
            text: button.hint
        }
    }
}
