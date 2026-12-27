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
    property int room: 84
    property var commit: function(text) { return true }
    // What the value belongs to. Typed for one, it isn't meant for the next.
    property string subject: ""
    signal done()
    // What stands there while it is being typed, and that it no longer is.
    signal typed(string text)
    signal quitted()
    readonly property bool typing: input.activeFocus
    readonly property int cursor: input.cursorPosition

    // Takes what was typed so far, to go on typing.
    function take() { return input.take() }
    function goOn(cursor) { input.forceActiveFocus(); input.cursorPosition = Math.min(cursor, input.length) }
    function edit() { input.forceActiveFocus(); input.selectAll() }

    columns: wide ? 1 : 2
    columnSpacing: 12
    rowSpacing: 4

    Label {
        visible: field.label !== ""
        Layout.alignment: Qt.AlignBaseline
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
        Layout.alignment: Qt.AlignBaseline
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

        // At rest it shows how the value begins, not how it ends.
        onTextChanged: if (!activeFocus) cursorPosition = 0
        Component.onCompleted: cursorPosition = 0

        // What was typed and refused, which stays to be put right.
        property string refused: ""
        property string meant: ""
        // The value may be the same again, rounded: bind to it anew.
        function restore() { refused = ""; text = Qt.binding(() => field.value) }
        // Outlives this, to tell of its end.
        readonly property var life: ({ over: false })
        Component.onDestruction: life.over = true
        function take() {
            const mine = life
            if (text !== field.value && field.editable && field.commit(text) === false) {
                refused = text
                return false
            }
            // The change may have made the fields anew, without this one.
            if (!mine.over && typeof restore === "function")
                restore()
            return true
        }
        function finish() {
            const done = field.done
            if (take())
                done()
        }
        onTextEdited: field.typed(text)
        // Left behind, it goes back to what it is.
        onActiveFocusChanged: {
            // Losing it on the way out, with its commit done, is nothing.
            if (typeof restore !== "function")
                return
            if (activeFocus) {
                meant = field.subject
                return
            }
            const typed = text, again = refused, quitted = field.quitted
            restore()
            cursorPosition = 0
            if (typed !== field.value && typed !== again && field.editable && meant === field.subject)
                field.commit(typed)
            quitted()
        }
        Keys.onReturnPressed: finish()
        Keys.onEnterPressed: finish()
        Keys.onEscapePressed: { restore(); field.done() }

        Rectangle {
            anchors.fill: parent
            z: -1
            radius: Math.min(4, theme.radius)
            color: Qt.alpha(theme.foreground, 0.05)
            border.width: 1
            border.color: input.refused !== "" && input.text === input.refused ? theme.colors.red || "#FF5555" : input.activeFocus ? theme.accent : Qt.alpha(theme.foreground, 0.12)
        }
    }
}
