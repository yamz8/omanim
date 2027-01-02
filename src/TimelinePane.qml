import QtQuick
import QtQuick.Controls

// The steps in a row, as wide as they are long, under a ruler to scrub.
// Time runs left to right in every language, as in the exported film.
Item {
    id: pane
    // The mouse was pressed here; a step is about to be changed; a time was
    // picked.
    signal reached()
    signal touched()
    signal sought()
    // What the mouse holds, which can be let go of with nothing done.
    readonly property var gesture: grip.pressed && grip.step >= 0 ? grip : carry.pressed && carry.carried ? carry : null
    // What was being typed is for what was picked till now, and may put a step
    // before the one meant here.
    function reach(step) {
        backend.hold(step)
        reached()
        return step < 0 ? -1 : backend.held()
    }
    // While a step is dragged: how many places, and where it would go.
    property int dropping: 0
    property real dropAt: -1
    // There is room past the end, to make the last step longer.
    // How much of its own accord, and by Ctrl and the wheel, from all of the
    // film in view to a tenth of a second.
    readonly property real fitting: (width - 112) / Math.max(1, backend.duration)
    property real zoom: 1
    readonly property real scale_: Math.max(Math.min(140, fitting), Math.min(600, zoom * Math.max(72, Math.min(140, fitting))))
    // The film begins under the canvas's edge.
    readonly property int inset: 12
    LayoutMirroring.enabled: false
    LayoutMirroring.childrenInherit: true

    function title(animation) {
        if (!animation.target)
            return animation.what
        return animation.target + "  " + animation.what + (animation.along ? " " + animation.along : "")
    }

    function reveal() {
        // Pulled along under a drag, a step's edge would run away from the hand.
        if (grip.pressed || dropAt >= 0)
            return
        const x = inset + backend.time * scale_
        // While it plays, what comes next is in view.
        if (backend.playing && x > flick.contentX + flick.width - 24) {
            flick.contentX = Math.min(Math.max(0, flick.contentWidth - flick.width), x - 48)
            return
        }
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
        objectName: "strip"
        anchors.fill: parent
        contentWidth: Math.max(width, pane.inset + backend.duration * pane.scale_ + 32)
        contentHeight: height
        clip: true
        interactive: false
        ScrollBar.horizontal: Bar { policy: flick.contentWidth > flick.width ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff }

        WheelHandler {
            acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
            onWheel: event => {
                if (event.modifiers & Qt.ControlModifier) {
                    // About the time under the mouse.
                    const x = point.position.x, from = x - flick.contentX
                    const at = (x - pane.inset) / pane.scale_
                    const least = pane.fitting / Math.max(72, Math.min(140, pane.fitting))
                    pane.zoom = Math.max(Math.min(1, least), Math.min(8, pane.zoom * Math.pow(1.2, event.angleDelta.y / 120)))
                    flick.contentX = Math.max(0, Math.min(flick.contentWidth - flick.width, pane.inset + at * pane.scale_ - from))
                    return
                }
                const by = event.angleDelta.x || event.angleDelta.y
                flick.contentX = Math.max(0, Math.min(flick.contentWidth - flick.width, flick.contentX - by))
            }
        }

        // The ruler.
        Repeater {
            id: ruler
            // Only what is in view, however long the film is.
            readonly property int every: pane.scale_ > 28 ? 1 : pane.scale_ > 6 ? 5 : pane.scale_ > 1 ? 30 : 300
            readonly property int first: Math.max(0, Math.floor((flick.contentX - pane.inset) / pane.scale_ / every))
            model: Math.min(400, Math.floor(Math.min(backend.duration + 0.999, (flick.contentX + flick.width) / pane.scale_) / every) - first + 1)
            delegate: Item {
                required property int index
                readonly property int second: (ruler.first + index) * ruler.every
                x: pane.inset + second * pane.scale_
                Rectangle { y: 18; width: 1; height: 6; color: Qt.alpha(theme.foreground, 0.3) }
                Text {
                    x: 4
                    y: 6
                    text: second.toLocaleString(Qt.locale(translator.language), "f", 0)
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
            onPressed: mouse => { pane.reach(-1); scrub(mouse.x); pane.sought() }
            onPositionChanged: mouse => { scrub(mouse.x); pane.sought() }
        }

        Repeater {
            id: blocks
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
                height: Math.max(20, flick.height - y - 12)
                radius: Math.min(4, theme.radius)
                // Only the one picked has a color, so that it is found at once.
                color: code ? "transparent" : current ? Qt.alpha(theme.accent, 0.3) : Qt.alpha(theme.foreground, modelData.type === "wait" ? 0.04 : 0.11)

                // Code only Manim runs: a small mark on the seam between two
                // steps, which nobody takes for the playhead.
                Rectangle {
                    visible: block.code
                    anchors.horizontalCenter: parent.horizontalCenter
                    width: 1
                    height: parent.height
                    color: block.current ? theme.accent : theme.secondary
                }
                Rectangle {
                    visible: block.code
                    anchors.centerIn: parent
                    width: 7
                    height: 7
                    rotation: 45
                    color: block.current ? theme.accent : theme.background
                    border.width: 1.5
                    border.color: block.current ? theme.accent : theme.secondary
                }

                Column {
                    visible: !block.code
                    anchors.fill: parent
                    anchors.margins: 7
                    // Its name stays in view while some of the step is.
                    anchors.leftMargin: 7 + Math.max(0, Math.min(block.width - 48, flick.contentX - block.x))
                    clip: true
                    spacing: 2
                    Repeater {
                        // Which object it is comes first: that is what is left
                        // of it in a short step. Alone, it has a line to itself.
                        model: {
                            const all = block.modelData.type === "wait" ? [{ what: qsTr("Pause"), target: "" }] : block.modelData.animations
                            const fit = Math.max(1, Math.floor((block.height - 12) / (theme.textSize + 6)))
                            if (all.length > fit)
                                return all.slice(0, fit - 1).map(pane.title).concat("+" + (all.length - fit + 1))
                            return all.length === 1 && all[0].target
                                ? [all[0].target, pane.title(Object.assign({}, all[0], { target: "" })) + (all[0].along ? " " + all[0].along : "")]
                                : all.map(pane.title)
                        }
                        delegate: Text {
                            required property string modelData
                            required property int index
                            readonly property bool quiet: block.modelData.type === "wait" || (index === 1 && block.modelData.animations.length === 1)
                            width: parent.width
                            height: theme.textSize + 4
                            verticalAlignment: Text.AlignVCenter
                            text: modelData
                            horizontalAlignment: Text.AlignLeft
                            color: quiet ? theme.secondary : theme.foreground
                            font.pixelSize: theme.textSize
                            elide: Text.ElideRight
                        }
                    }
                }
                // Its right edge sets how long it is. The step is asked for by
                // number: every change makes new blocks, this one included.
                Rectangle {
                    visible: !block.code && block.current
                    anchors.right: parent.right
                    anchors.rightMargin: 3
                    anchors.verticalCenter: parent.verticalCenter
                    width: 3
                    height: parent.height * 0.4
                    radius: Math.min(1.5, theme.radius)
                    color: theme.accent
                }
            }
        }

        // Picks a step, or carries it elsewhere. As the grip, it outlives the
        // blocks, which every change makes anew.
        MouseArea {
            id: carry
            function drop() { step = -1; pane.dropAt = -1; pane.dropping = 0 }
            property int step: -1
            property bool code: false
            property real from: 0
            property real offset: 0
            property bool carried: false
            y: 28
            width: flick.contentWidth
            height: flick.height - 40
            z: 2
            preventStealing: true
            function block(x) {
                let found = null
                for (let i = 0; i < blocks.count; ++i) {
                    const each = blocks.itemAt(i)
                    // The marks of code lie over the others.
                    if (each && x >= each.x && x < each.x + each.width && (!found || each.code))
                        found = each
                }
                return found
            }
            onPressed: mouse => {
                const block = this.block(mouse.x)
                mouse.accepted = block !== null
                if (!block)
                    return
                const into = mouse.x - block.x
                code = block.code
                from = mouse.x
                carried = false
                step = pane.reach(block.modelData.step)
                offset = code ? 0 : into / pane.scale_
            }
            onPositionChanged: mouse => {
                if (code || step < 0 || (!carried && Math.abs(mouse.x - from) < 8))
                    return
                carried = true
                const at = (mouse.x - pane.inset) / pane.scale_
                const timed = backend.timeline.filter(each => each.type !== "code")
                const mine = timed.findIndex(each => each.step === step)
                const others = timed.filter(each => each.step !== step)
                const before = others.filter(each => each.begin + each.duration / 2 < at).length
                pane.dropping = before - mine
                pane.dropAt = pane.dropping === 0 ? -1 : before < others.length ? others[before].begin : backend.duration
            }
            onCanceled: { pane.dropAt = -1; pane.dropping = 0 }
            onReleased: {
                const places = pane.dropping
                pane.dropAt = -1
                pane.dropping = 0
                if (step < 0)
                    return
                if (!carried) {
                    const now = backend.timeline.find(each => each.step === step)
                    if (!now)
                        return
                    backend.time = Math.min(now.begin + offset, now.begin + now.duration)
                    pane.sought()
                    backend.selectedStep = step
                } else if (places !== 0) {
                    pane.touched()
                    backend.dropStep(step, places)
                }
            }
        }

        // One grip for whichever step is under it, as it outlives the blocks.
        MouseArea {
            id: grip
            objectName: "grip"
            property bool dropped: false
            function drop() {
                if (changed && !dropped)
                    backend.undo()
                dropped = true
            }
            property int step: -1
            property real begin: 0
            property bool changed: false
            y: 28
            width: flick.contentWidth
            height: flick.height - 40
            z: 3
            preventStealing: true
            hoverEnabled: true
            cursorShape: step >= 0 || at(mouseX) >= 0 ? Qt.SizeHorCursor : Qt.ArrowCursor
            function at(x) {
                // A mark for code sits on a seam, and is picked there rather than the edge.
                for (const each of backend.timeline)
                    if (each.type === "code" && Math.abs(pane.inset + each.begin * pane.scale_ - x) <= 5)
                        return -1
                for (const each of backend.timeline)
                    if (each.type !== "code" && Math.abs(pane.inset + (each.begin + each.duration) * pane.scale_ - 3 - x) < 5)
                        return each.step
                return -1
            }
            // All of what a step does, when its block has no room to say it.
            readonly property var under: containsMouse && !pressed ? block(mouseX) : null
            // Where the tip was, for it to fade where it stood.
            property real tipAt: 0
            onUnderChanged: if (under) tipAt = Math.max(0, pane.inset + under.begin * pane.scale_ - flick.contentX)
            readonly property bool cramped: under !== null && (under.animations.length > 1 || under.duration * pane.scale_ < 120)
            function block(x) {
                for (const each of backend.timeline)
                    if (each.type === "play" && x >= pane.inset + each.begin * pane.scale_ && x < pane.inset + (each.begin + each.duration) * pane.scale_)
                        return each
                return null
            }
            Tip {
                parent: pane
                visible: grip.cramped && !backend.playing && text !== ""
                timeout: 4000
                x: Math.min(pane.width - width, grip.tipAt)
                y: -height - 4
                text: grip.under ? grip.under.animations.map(pane.title).join("\n") : ""
            }
            onPressed: mouse => {
                step = at(mouse.x)
                mouse.accepted = step >= 0
                if (step < 0)
                    return
                step = pane.reach(step)
                if (step < 0)
                    return
                changed = dropped = false
                pane.touched()
                backend.selectedStep = step
                scale0 = pane.scale_
                for (const each of backend.timeline)
                    if (each.step === step)
                        begin = each.begin
            }
            property real scale0: 1
            onPositionChanged: mouse => {
                if (!pressed || step < 0 || dropped)
                    return
                const seconds = Math.max(0.1, Math.round(((mouse.x - pane.inset) / scale0 - begin) * 10) / 10)
                changed = backend.setStepDuration(step, seconds, changed) || changed
            }
            onReleased: step = -1
            onCanceled: step = -1
        }

        Rectangle {
            visible: pane.dropAt >= 0
            x: pane.inset + pane.dropAt * pane.scale_ - 2
            y: 26
            z: 5
            width: 4
            height: flick.height - 38
            color: theme.foreground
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
