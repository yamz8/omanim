import QtQuick
import QtQuick.Controls

// One of several, picked from a list that opens under it. It looks like the
// fields around it.
ComboBox {
    id: choice
    // The list is gone again, and the keys are for others.
    signal done()
    implicitHeight: 32
    focusPolicy: Qt.NoFocus
    hoverEnabled: true
    // The arrow is on the other side in languages read the other way.
    leftPadding: mirrored ? 28 : 10
    rightPadding: mirrored ? 10 : 28
    topPadding: 0
    bottomPadding: 0

    background: Rectangle {
        radius: Math.min(4, theme.radius)
        color: Qt.alpha(theme.foreground, choice.hovered ? 0.1 : 0.05)
        border.color: Qt.alpha(theme.foreground, 0.12)
    }
    contentItem: Text {
        text: choice.displayText
        font.pixelSize: theme.textSize + 1
        color: theme.foreground
        horizontalAlignment: Text.AlignLeft
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }
    indicator: Rectangle {
        LayoutMirroring.enabled: false
        LayoutMirroring.childrenInherit: true
        x: choice.mirrored ? 11 : choice.width - width - 11
        y: (choice.height - height) / 2 - 2
        width: 6
        height: 6
        rotation: 45
        color: "transparent"
        // Two sides of a small square make the arrow.
        Rectangle { anchors.right: parent.right; width: 1.5; height: parent.height; color: theme.secondary }
        Rectangle { anchors.bottom: parent.bottom; height: 1.5; width: parent.width; color: theme.secondary }
    }
    delegate: ItemDelegate {
        id: option
        required property var modelData
        required property int index
        width: ListView.view ? ListView.view.width : 0
        height: 28
        highlighted: choice.highlightedIndex === index
        background: Rectangle { color: Qt.alpha(theme.foreground, option.highlighted ? 0.1 : 0) }
        contentItem: Text {
            text: option.modelData
            font.pixelSize: theme.textSize + 1
            color: option.index === choice.currentIndex ? theme.accent : theme.foreground
            horizontalAlignment: Text.AlignLeft
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
        }
    }
    popup: Popup {
        y: choice.height + 2
        width: choice.width
        padding: 1
        // The arrows, Return and Escape are for the list while it is open.
        onOpened: choice.forceActiveFocus()
        // Unless a click elsewhere gave them to something else already.
        onClosed: if (choice.activeFocus) choice.done()
        margins: 8
        implicitHeight: Math.min(contentItem.implicitHeight + 2, 340)
        background: Rectangle {
            color: theme.background
            border.color: Qt.alpha(theme.foreground, 0.25)
            radius: Math.min(4, theme.radius)
        }
        contentItem: ListView {
            implicitHeight: contentHeight
            clip: true
            model: choice.popup.visible ? choice.delegateModel : null
            currentIndex: choice.highlightedIndex
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: Bar {}
        }
    }
}
