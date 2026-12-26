import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// A caption and a value to type. It asks `commit` to take what was typed,
// and shows the old value again when that says no.
GridLayout {
    id: field
    property string label: ""
    property string value: ""
    property bool wide: false
    property bool editable: true
    // What a screen reader calls it, when no caption says.
    property string spoken: label
    property int room: 96
    property var commit: function(text) { return true }
    signal done()

    function edit() { input.forceActiveFocus(); input.selectAll() }

    columns: wide ? 1 : 2
    columnSpacing: 12
    rowSpacing: 4

    Label {
        visible: field.label !== ""
        Layout.fillWidth: true
        text: field.label
        color: theme.secondary
        font.pixelSize: theme.textSize + 1
        elide: Text.ElideRight
    }
    TextInput {
        id: input
        objectName: "input"
        Accessible.name: field.spoken
        Layout.fillWidth: field.wide
        Layout.preferredWidth: field.room
        Layout.preferredHeight: 32
        leftPadding: 10
        rightPadding: 10
        clip: true
        readOnly: !field.editable
        text: field.value
        color: field.editable ? theme.foreground : theme.secondary
        selectionColor: Qt.alpha(theme.accent, 0.35)
        selectedTextColor: theme.foreground
        selectByMouse: true
        horizontalAlignment: TextInput.AlignLeft
        verticalAlignment: TextInput.AlignVCenter
        font.pixelSize: theme.textSize + 1
        font.family: field.wide ? "monospace" : "sans-serif"

        function finish() {
            if (text !== field.value && field.editable)
                field.commit(text)
            // The value may be the same again, rounded: bind to it anew.
            text = Qt.binding(() => field.value)
        }
        onEditingFinished: finish()
        Keys.onReturnPressed: { finish(); field.done() }
        Keys.onEnterPressed: { finish(); field.done() }
        Keys.onEscapePressed: { text = Qt.binding(() => field.value); field.done() }

        Rectangle {
            anchors.fill: parent
            z: -1
            radius: Math.min(4, theme.radius)
            color: Qt.alpha(theme.foreground, 0.05)
            border.width: 1
            border.color: input.activeFocus ? theme.accent : Qt.alpha(theme.foreground, 0.12)
        }
    }
}
