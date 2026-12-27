import QtQuick
import QtQuick.Controls

// Something to do, as a line of a list: what it is, and its key at the end.
AbstractButton {
    id: row
    property string key: ""
    property string hint: ""

    focusPolicy: Qt.NoFocus
    Accessible.name: text
    hoverEnabled: true
    leftPadding: 8
    rightPadding: 8
    implicitHeight: Math.max(28, theme.textSize + 16)
    implicitWidth: caption.implicitWidth + letter.implicitWidth + 28

    background: Rectangle {
        radius: Math.min(4, theme.radius)
        color: Qt.alpha(theme.foreground, row.down ? 0.14 : row.hovered ? 0.08 : 0)
    }
    contentItem: Item {
        Text {
            id: caption
            anchors.left: parent.left
            anchors.right: letter.left
            anchors.rightMargin: 12
            anchors.verticalCenter: parent.verticalCenter
            text: row.text
            font.pixelSize: theme.textSize + 1
            color: row.checked ? theme.accent : theme.foreground
            horizontalAlignment: Text.AlignLeft
            elide: Text.ElideRight
        }
        Text {
            id: letter
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            text: row.key
            font.pixelSize: theme.textSize
            color: theme.secondary
        }
    }
    Loader {
        // What it says in full, where the line has no room for it.
        active: row.hovered && (row.hint !== "" || caption.truncated)
        sourceComponent: Tip {
            parent: row
            visible: true
            text: caption.truncated && row.hint !== "" ? row.text + "\n" + row.hint : row.hint || row.text
        }
    }
}
