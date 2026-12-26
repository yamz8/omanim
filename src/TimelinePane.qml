import QtQuick
import QtQuick.Controls

// The steps in a row, as wide as they are long, under a ruler to scrub.
// Time runs left to right in every language, as in the exported film.
Item {
    id: pane
    readonly property real scale_: Math.max(72, Math.min(140, (width - 48) / Math.max(1, backend.duration)))
    readonly property int inset: 16
    LayoutMirroring.enabled: false
    LayoutMirroring.childrenInherit: true

    function title(animation) {
        if (!animation.target)
            return animation.what
        return animation.target + "  " + animation.what + (animation.along ? " " + animation.along : "")
    }

    function reveal() {
        const x = inset + backend.time * scale_
        if (x < flick.contentX + 24)
            flick.contentX = Math.max(0, x - 24)
        else if (x > flick.contentX + flick.width - 24)
            flick.contentX = Math.min(Math.max(0, flick.contentWidth - flick.width), x - flick.width + 24)
    }
    Connections {
        target: backend
        function onStageChanged() { pane.reveal() }
    }

    Flickable {
        id: flick
        anchors.fill: parent
        contentWidth: Math.max(width, pane.inset + backend.duration * pane.scale_ + 32)
        contentHeight: height
        clip: true
        interactive: false
        ScrollBar.horizontal: ScrollBar { policy: flick.contentWidth > flick.width ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff }

        WheelHandler {
            acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
            onWheel: event => {
                const by = event.angleDelta.x || event.angleDelta.y
                flick.contentX = Math.max(0, Math.min(flick.contentWidth - flick.width, flick.contentX - by))
            }
        }

        // The ruler.
        Repeater {
            model: Math.ceil(backend.duration) + 1
            delegate: Item {
                required property int index
                x: pane.inset + index * pane.scale_
                Rectangle { y: 18; width: 1; height: 6; color: Qt.alpha(theme.foreground, 0.3) }
                Text {
                    x: 4
                    y: 6
                    text: index.toLocaleString(Qt.locale(translator.language), "f", 0)
                    color: theme.secondary
                    font.pixelSize: theme.textSize - 1
                }
            }
        }
        MouseArea {
            width: flick.contentWidth
            height: 26
            preventStealing: true
            function scrub(x) { backend.time = (x - pane.inset) / pane.scale_ }
            onPressed: mouse => scrub(mouse.x)
            onPositionChanged: mouse => scrub(mouse.x)
        }

        Repeater {
            objectName: "steps"
            model: backend.timeline
            delegate: Rectangle {
                id: block
                required property var modelData
                readonly property bool current: modelData.step === backend.selectedStep
                readonly property bool code: modelData.type === "code"
                objectName: "step-" + modelData.step
                x: pane.inset + modelData.begin * pane.scale_ + (code ? -5 : 1)
                y: 28
                z: code ? 2 : 1
                width: code ? 10 : Math.max(6, modelData.duration * pane.scale_ - 2)
                height: Math.max(20, flick.height - y - 14)
                radius: Math.min(4, theme.radius)
                color: code ? theme.colors.yellow : modelData.type === "wait" ? Qt.alpha(theme.foreground, 0.08) : Qt.alpha(theme.accent, 0.28)
                border.width: current ? 2 : 0
                border.color: theme.accent

                Column {
                    visible: !block.code
                    anchors.fill: parent
                    anchors.margins: 6
                    clip: true
                    spacing: 1
                    Repeater {
                        model: block.modelData.type === "wait" ? [{ what: qsTr("Pause"), target: "" }] : block.modelData.animations
                        delegate: Text {
                            required property var modelData
                            width: parent.width
                            // Which object it is comes first: that is what is
                            // left of it in a short step.
                            text: pane.title(modelData)
                            color: theme.foreground
                            font.pixelSize: theme.textSize
                            elide: Text.ElideRight
                        }
                    }
                }
                MouseArea {
                    anchors.fill: parent
                    onClicked: mouse => {
                        backend.selectedStep = block.modelData.step
                        backend.time = (block.x + mouse.x - pane.inset) / pane.scale_
                    }
                }
                // Its right edge sets how long it is. The step is asked for by
                // number: every change makes new blocks, this one included.
                Rectangle {
                    visible: !block.code && block.current
                    anchors.right: parent.right
                    width: 4
                    height: parent.height
                    color: theme.accent
                }
            }
        }

        // One grip for whichever step is under it, as it outlives the blocks.
        MouseArea {
            id: grip
            objectName: "grip"
            property int step: -1
            property real begin: 0
            property bool changed: false
            y: 28
            width: flick.contentWidth
            height: flick.height - 42
            z: 3
            preventStealing: true
            hoverEnabled: true
            cursorShape: step >= 0 || at(mouseX) >= 0 ? Qt.SizeHorCursor : Qt.ArrowCursor
            function at(x) {
                for (const each of backend.timeline)
                    if (each.type !== "code" && Math.abs(pane.inset + (each.begin + each.duration) * pane.scale_ - 3 - x) < 5)
                        return each.step
                return -1
            }
            // All of what a step does, when its block has no room to say it.
            readonly property var under: containsMouse && !pressed ? block(mouseX) : null
            function block(x) {
                for (const each of backend.timeline)
                    if (each.type === "play" && x >= pane.inset + each.begin * pane.scale_ && x < pane.inset + (each.begin + each.duration) * pane.scale_)
                        return each
                return null
            }
            ToolTip {
                visible: grip.under !== null
                delay: 600
                x: grip.under ? pane.inset + grip.under.begin * pane.scale_ : 0
                y: -height - 4
                text: grip.under ? grip.under.animations.map(pane.title).join("\n") : ""
            }
            onPressed: mouse => {
                step = at(mouse.x)
                mouse.accepted = step >= 0
                if (step < 0)
                    return
                changed = false
                backend.selectedStep = step
                scale0 = pane.scale_
                for (const each of backend.timeline)
                    if (each.step === step)
                        begin = each.begin
            }
            property real scale0: 1
            onPositionChanged: mouse => {
                if (!pressed || step < 0)
                    return
                const seconds = Math.max(0.1, Math.round(((mouse.x - pane.inset) / scale0 - begin) * 10) / 10)
                backend.setStepDuration(step, seconds, changed)
                changed = true
            }
            onReleased: step = -1
            onCanceled: step = -1
        }

        Rectangle {
            objectName: "playhead"
            x: pane.inset + backend.time * pane.scale_ - 1
            z: 4
            width: 2
            height: flick.height - 12
            color: theme.accent
        }
    }
}
