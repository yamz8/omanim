import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material

// The scene's code. Parts follow Omaproof's editor and, through it, Plain's
// (MIT, David Heinemeier Hansson).
Item {
    id: pane
    readonly property alias code: area
    property int firstLine: 1
    signal done()

    // Where what is picked is made. It is in view, unless one is typing.
    readonly property int marked: backend.properties.line || 0
    onMarkedChanged: if (visible && !area.activeFocus) look()
    function look() {
        if (marked < 1)
            return
        const at = rectOf(marked, 0).y
        if (at - 12 < flick.contentY || at + 3 * metrics.height > flick.contentY + flick.height)
            flick.contentY = Math.max(0, Math.min(flick.contentHeight - flick.height, at - flick.height / 3))
    }
    // The cursor goes there, too, when typing begins.
    function meet() {
        if (marked > 0 && backend.lineOf(area.cursorPosition) !== marked)
            area.cursorPosition = backend.positionOfLine(marked)
    }

    function showLine(line) {
        area.cursorPosition = backend.positionOfLine(line)
        area.forceActiveFocus()
    }
    // These ask the text's layout, which tells no binding when it changes:
    // what a binding should follow is passed as `follow`.
    function rectOf(line, follow) { return area.positionToRectangle(Math.min(backend.positionOfLine(line), area.length)) }
    function lines(follow) { return backend.lineCount() }

    // Code reads left to right in every language.
    LayoutMirroring.enabled: false
    LayoutMirroring.childrenInherit: true

    Component.onCompleted: backend.attach(area.textDocument)
    // It opens at the start of the lines, wherever one was typing in them.
    onVisibleChanged: if (visible) Qt.callLater(() => { flick.contentX = 0; pane.look() })

    FontMetrics { id: metrics; font: area.font }

    Item {
        id: gutter
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        anchors.bottomMargin: flick.anchors.bottomMargin
        width: String(pane.lines(area.length)).length * metrics.averageCharacterWidth + 26
        clip: true
        Repeater {
            model: Math.ceil(flick.height / Math.max(1, metrics.height)) + 2
            delegate: Text {
                required property int index
                readonly property int line: pane.firstLine + index
                visible: line <= pane.lines(area.length)
                y: visible ? pane.rectOf(line, [area.contentHeight, area.length]).y - flick.contentY : 0
                anchors.right: parent.right
                anchors.rightMargin: 10
                text: line
                font: area.font
                color: line === backend.problemLine ? theme.colors.red : theme.secondary
            }
        }
    }

    // The line that makes what is picked.
    Item {
        anchors.fill: flick
        clip: true
        Rectangle {
            visible: pane.marked > 0
            width: parent.width
            y: visible ? pane.rectOf(pane.marked, [area.contentHeight, area.length]).y - flick.contentY : 0
            height: metrics.height
            color: Qt.alpha(theme.foreground, 0.08)
        }
    }

    Flickable {
        id: flick
        anchors.fill: parent
        anchors.leftMargin: gutter.width
        // The bars have a place of their own beside the code, not over it.
        anchors.rightMargin: 10
        anchors.bottomMargin: 10
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        // A mouse selects; the wheel and the bars scroll.
        acceptedButtons: Qt.NoButton
        contentWidth: area.width
        contentHeight: area.height
        onContentYChanged: pane.firstLine = backend.lineOf(area.positionAt(0, contentY))
        ScrollBar.vertical: Bar { parent: pane; anchors.right: parent.right; height: flick.height }
        ScrollBar.horizontal: Bar { parent: pane; x: flick.x; anchors.bottom: parent.bottom; width: flick.width }

        function reveal() {
            const box = area.cursorRectangle
            const right = box.x + box.width + area.rightPadding, bottom = box.y + box.height + area.bottomPadding
            if (right <= width)
                contentX = 0
            else if (box.x - area.leftPadding < contentX)
                contentX = box.x - area.leftPadding
            else if (right > contentX + width)
                contentX = right - width
            if (box.y - area.topPadding < contentY)
                contentY = Math.max(0, box.y - area.topPadding)
            else if (bottom > contentY + height)
                contentY = bottom - height
        }

        TextArea {
            id: area
            objectName: "editor"
            width: Math.max(flick.width, implicitWidth)
            height: Math.max(flick.height, implicitHeight)
            textFormat: TextEdit.PlainText
            wrapMode: TextEdit.NoWrap
            horizontalAlignment: TextEdit.AlignLeft
            persistentSelection: true
            selectByMouse: true
            font.family: "monospace"
            font.pixelSize: theme.textSize + 1
            color: theme.foreground
            selectionColor: Qt.alpha(theme.accent, 0.35)
            selectedTextColor: theme.foreground
            leftPadding: 4
            rightPadding: 24
            topPadding: 12
            bottomPadding: 4
            background: Item {}
            onCursorRectangleChanged: if (activeFocus) flick.reveal()

            Keys.onPressed: event => {
                if (area.inputMethodComposing || event.modifiers & (Qt.ControlModifier | Qt.AltModifier | Qt.MetaModifier))
                    return
                let position = -1
                if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter)
                    position = backend.newline(area.selectionStart, area.selectionEnd)
                else if (event.key === Qt.Key_Tab)
                    position = backend.indent(area.selectionStart, area.selectionEnd, false)
                else if (event.key === Qt.Key_Backtab)
                    backend.indent(area.selectionStart, area.selectionEnd, true)
                else if (event.key === Qt.Key_Escape)
                    pane.done()
                else
                    return
                event.accepted = true
                if (position >= 0)
                    area.cursorPosition = position
            }
        }
    }
}
