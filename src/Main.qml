import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import Omanim

ApplicationWindow {
    id: win
    width: 1200
    height: 780
    minimumWidth: 480
    minimumHeight: 520
    visible: true
    title: (backend.dirty ? "• " : "") + backend.fileName + " — Omanim"
    color: theme.background

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    property bool showCode: false
    property bool showFilm: false

    // Lines part the window into the bar on top, the tools, the canvas, the panel
    // and the steps. What stands along an edge of it keeps `edge` from it, and
    // the canvas keeps `gap` from the lines, the same on every side.
    readonly property int edge: 16
    readonly property int gap: 12
    readonly property int barHeight: 53
    // The steps have room for three of their lines, or two in a low window.
    readonly property int timelineHeight: 40 + 14 + (height < 620 ? 2 : 3) * (theme.textSize + 6)
    readonly property real roomDown: height - barHeight - timelineHeight
    // The shapes stand in as many columns as they need to stay readable.
    readonly property int shelves: Math.max(1, Math.min(3, Math.ceil(tools.length / Math.max(1, Math.floor((roomDown - 4) / 26)))))
    readonly property real shelfWidth: 4 + 44 * shelves
    // What the canvas could have, were there no panel beside it.
    readonly property real roomAcross: width - shelfWidth - 2 * gap
    readonly property int panelLeast: 268
    // A narrow window's bar has long words to hold, too.
    readonly property int headPad: width < 560 ? 6 : 12
    readonly property real panelHeight: showCode ? 220 : 190
    // The panel stands beside the canvas, or under it where that leaves the
    // canvas a good deal larger, as in half of a screen.
    readonly property bool stacked: Math.min(roomAcross, (roomDown - 2 * gap - panelHeight) * 16 / 9)
        > 1.15 * Math.min(roomAcross - (showCode ? codeUsual : panelLeast), (roomDown - 2 * gap) * 16 / 9)
    readonly property real codeUsual: Math.max(360, Math.min(620, width * 0.4))
    // The line between the canvas and the code can be dragged.
    property real codeShare: 0
    readonly property real codeWidth: Math.round(Math.max(Math.min(320, width * 0.5), Math.min(width - shelfWidth - 280,
        codeShare > 0 ? codeShare * width : codeUsual)))
    // Across, what the canvas can't fill, being as wide as it is high, goes to
    // the panel rather than lie bare on both sides.
    readonly property real panelWidth: showCode ? codeWidth
        : Math.round(Math.max(panelLeast, Math.min(400, roomAcross - (roomDown - 2 * gap) * 16 / 9)))

    // Single keys belong to a text field while it has the keyboard, and to a
    // dialog while one is open.
    readonly property bool typing: activeFocusItem !== null && activeFocusItem.cursorPosition !== undefined
    readonly property bool asking: help.opened || leave.opened || conflict.opened || exporter.opened || setup.opened || failure.opened
    // Nor does a key do anything to what the mouse is dragging, but let go.
    property var held: null
    readonly property var gesture: held || strip.gesture
    readonly property bool keys: !typing && !asking && gesture === null

    readonly property var tools: [
        { key: "1", kind: "Circle", name: qsTr("Circle") },
        { key: "2", kind: "Square", name: qsTr("Square") },
        { key: "3", kind: "Rectangle", name: qsTr("Rectangle") },
        { key: "4", kind: "Triangle", name: qsTr("Triangle") },
        { key: "5", kind: "Star", name: qsTr("Star") },
        { key: "6", kind: "Line", name: qsTr("Line") },
        { key: "7", kind: "Arrow", name: qsTr("Arrow") },
        { key: "8", kind: "Dot", name: qsTr("Dot") },
        { key: "9", kind: "Axes", name: qsTr("Axes") },
        { key: "0", kind: "NumberPlane", name: qsTr("Number plane") },
        { key: "G", kind: "plot", name: qsTr("Graph") },
        { key: "T", kind: "Text", name: qsTr("Text") },
        { key: "M", kind: "MathTypst", name: qsTr("Equation") }
    ]

    // What is typed in a field counts before anything else is done.
    function commit() {
        if (!code.code.activeFocus)
            home()
    }
    function add(kind) {
        commit()
        closeFilm()
        if (kind === "plot") {
            backend.addGraph()
            if (!showCode)
                Qt.callLater(inspector.editText)
            return
        }
        // Under the mouse when it is over the canvas and there is room, else
        // where there is.
        if (pointer.hovered) {
            backend.addNear(kind, stage.toScene(pointer.point.position))
        } else {
            backend.addInSpace(kind)
        }
        if ((kind === "Text" || kind === "MathTypst") && !showCode)
            Qt.callLater(inspector.editText)
    }
    function write() {
        if (!showCode) {
            inspector.editText()
            return
        }
        code.meet()
        code.code.forceActiveFocus()
    }
    function home() { stage.forceActiveFocus() }
    // A rejected value stays in the field for correction or Escape.
    function settled() {
        return code.code.activeFocus || inspector.settle()
    }
    // Shown to be read, the keys go on doing what they do, and the same one
    // hides it again. Return or a click begins typing there.
    function toggleCode(typing) {
        showCode = !showCode
        if (showCode && typing) {
            code.meet()
            code.code.forceActiveFocus()
        }
        else
            home()
    }
    function closeFilm() {
        if (!showFilm)
            return
        // Stopped, it is at its start, where the playhead shouldn't follow.
        showFilm = false
        film.item.stop()
    }
    // Going to a time takes the film there, too.
    function go(action) {
        action()
        if (showFilm)
            film.item.seek(backend.time)
    }
    function preview() {
        commit()
        if (!backend.manim.installed) {
            setup.open()
        } else if (waiting !== "") {
            show(waiting)
        } else if (!backend.manim.running) {
            busy = false
            backend.preview()
        }
    }
    // A film that came while one was at work on something else.
    property bool busy: false
    property string waiting: ""
    function show(path) {
        waiting = ""
        if (backend.playing)
            backend.togglePlaying()
        film.active = true
        film.item.start("file://" + encodeURI(path).replace(/#/g, "%23").replace(/\?/g, "%3F"))
        showFilm = true
    }
    function wantsExport() {
        commit()
        if (!backend.manim.installed)
            setup.open()
        else
            exporter.open()
    }

    // The inspector can have an edit even when the source still matches disk.
    property var afterwards: null
    property bool quitting: false
    function canLeave(action) {
        if (!settled())
            return false
        if (!backend.dirty)
            return true
        afterwards = action
        leave.open()
        return false
    }
    function leaveFor(action) {
        if (canLeave(action))
            action()
    }
    function goOn() {
        const action = afterwards
        afterwards = null
        if (action)
            action()
    }
    function quit() { quitting = true; win.close() }
    onClosing: close => {
        if (!quitting && !canLeave(quit))
            close.accepted = false
    }

    Connections {
        target: backend
        function onSaid(message) { toast.show(message) }
        // What it said no to is put right, and the film is of an older scene.
        function onSceneChanged() { toast.opacity = 0; win.busy = true; win.closeFilm() }
        function onOpened() { win.waiting = ""; backend.showWork() }
        function onSaved() { win.goOn() }
        function onSaveDismissed() { win.afterwards = null }
        function onBeforeReload() { win.settled() }
        function onFileChanged() {
            if (backend.conflict)
                conflict.open()
            else if (conflict.visible)
                conflict.close()
        }
    }
    Connections {
        target: backend.manim
        function onPreviewReady(path) {
            if (win.busy || win.typing || win.gesture)
                win.waiting = path
            else
                win.show(path)
        }
        function onFailed() { failure.open() }
        // Each run clears away the film of the last.
        function onChanged() {
            if (backend.manim.running)
                win.waiting = ""
            if (backend.manim.installed && setup.opened)
                setup.close()
        }
    }

    // A plain launch starts at the same point as New.
    Component.onCompleted: backend.showWork()

    FrameAnimation {
        running: backend.playing
        onTriggered: backend.advance(Math.min(frameTime, 0.1))
    }

    Instantiator {
        model: win.tools
        delegate: Shortcut {
            required property var modelData
            sequence: modelData.key
            enabled: win.keys
            onActivated: win.add(modelData.kind)
        }
    }
    Shortcut { sequence: "?"; enabled: win.keys || help.opened; onActivated: help.opened ? help.close() : help.open() }
    Shortcut { sequences: ["F1", "Ctrl+?"]; onActivated: help.opened ? help.close() : help.open() }
    Shortcut { sequence: "Q"; enabled: win.keys; onActivated: win.close() }
    Shortcut { sequence: "Ctrl+Q"; enabled: !win.asking; onActivated: win.close() }
    Shortcut { sequence: "Space"; enabled: win.keys; onActivated: win.showFilm ? film.item.toggle() : backend.togglePlaying() }
    Shortcut { sequence: "A"; enabled: win.keys; onActivated: backend.animating = !backend.animating }
    Shortcut { sequence: "W"; enabled: win.keys; onActivated: backend.addWait() }
    Shortcut { sequence: "C"; enabled: win.keys; onActivated: win.toggleCode(false) }
    Shortcut { sequence: "Ctrl+E"; enabled: !win.asking; onActivated: win.toggleCode(true) }
    Shortcut { sequence: "R"; enabled: win.keys; onActivated: win.preview() }
    Shortcut { sequence: "Ctrl+R"; enabled: !win.asking; onActivated: win.preview() }
    Shortcut { sequence: "Ctrl+Shift+E"; enabled: !win.asking; onActivated: win.wantsExport() }
    Shortcut { sequence: "Tab"; enabled: win.keys; onActivated: backend.selectNext(1) }
    Shortcut { sequence: "Shift+Tab"; enabled: win.keys; onActivated: backend.selectNext(-1) }
    Shortcut { sequence: "Ctrl+A"; enabled: win.keys; onActivated: backend.selectAll() }
    Shortcut { sequence: "Return"; enabled: win.keys; onActivated: win.write() }
    Shortcut { sequences: ["Delete", "Backspace"]; enabled: win.keys; onActivated: backend.removeSelected() }
    Shortcut { sequences: ["+", "="]; enabled: win.keys; onActivated: backend.resize(1.1) }
    Shortcut { sequence: "-"; enabled: win.keys; onActivated: backend.resize(1 / 1.1) }
    Shortcut { sequence: ","; enabled: win.keys; onActivated: backend.turn(15) }
    Shortcut { sequence: "."; enabled: win.keys; onActivated: backend.turn(-15) }
    Shortcut { sequence: "["; enabled: win.keys; onActivated: backend.moveStep(-1) }
    Shortcut { sequence: "]"; enabled: win.keys; onActivated: backend.moveStep(1) }
    Shortcut { sequence: "J"; enabled: win.keys; onActivated: backend.joinPrevious() }
    Shortcut { sequence: "Home"; enabled: win.keys; onActivated: win.go(() => backend.time = 0) }
    Shortcut { sequence: "End"; enabled: win.keys; onActivated: { if (win.showFilm) film.item.pause(); win.go(() => backend.time = backend.duration) } }
    Shortcut { sequence: "PgUp"; enabled: win.keys; onActivated: win.go(() => backend.jump(-1)) }
    Shortcut { sequence: "PgDown"; enabled: win.keys; onActivated: win.go(() => backend.jump(1)) }
    // With an object selected the arrows move it; otherwise they step in time.
    Shortcut { sequence: "Left"; enabled: win.keys; onActivated: backend.selected ? backend.nudge(-0.1, 0) : win.go(() => backend.jump(-1)) }
    Shortcut { sequence: "Right"; enabled: win.keys; onActivated: backend.selected ? backend.nudge(0.1, 0) : win.go(() => backend.jump(1)) }
    Shortcut { sequence: "Up"; enabled: win.keys && backend.selected !== ""; onActivated: backend.nudge(0, 0.1) }
    Shortcut { sequence: "Down"; enabled: win.keys && backend.selected !== ""; onActivated: backend.nudge(0, -0.1) }
    // A whole unit at a time.
    Shortcut { sequence: "Shift+Left"; enabled: win.keys && backend.selected !== ""; onActivated: backend.nudge(-1, 0) }
    Shortcut { sequence: "Shift+Right"; enabled: win.keys && backend.selected !== ""; onActivated: backend.nudge(1, 0) }
    Shortcut { sequence: "Shift+Up"; enabled: win.keys && backend.selected !== ""; onActivated: backend.nudge(0, 1) }
    Shortcut { sequence: "Shift+Down"; enabled: win.keys && backend.selected !== ""; onActivated: backend.nudge(0, -1) }
    Shortcut { sequence: "F"; enabled: win.keys; onActivated: backend.follow() }
    Shortcut { sequence: "L"; enabled: win.keys; onActivated: backend.attach() }
    Shortcut { sequence: "K"; enabled: win.keys; onActivated: backend.tie() }
    Shortcut { sequence: "I"; enabled: win.keys; onActivated: backend.turnInto() }
    Shortcut { sequence: "X"; enabled: win.keys; onActivated: backend.takeAway() }
    Shortcut { sequence: "N"; enabled: win.keys; onActivated: backend.startMove() }
    Shortcut { sequence: "Ctrl+D"; enabled: win.keys; onActivated: backend.duplicate() }
    Shortcut {
        sequence: "Escape"
        enabled: win.keys || (win.gesture !== null && !win.asking)
        onActivated: {
            if (win.gesture)
                win.gesture.drop()
            else if (win.showFilm)
                win.closeFilm()
            else if (backend.manim.running)
                backend.manim.cancel()
            else
                backend.selected = ""
        }
    }
    Shortcut { sequences: [StandardKey.Undo]; enabled: !win.asking; onActivated: win.gesture ? win.gesture.drop() : backend.undo() }
    Shortcut { sequences: ["Ctrl+Shift+Z", "Ctrl+Y"]; enabled: !win.asking && win.gesture === null; onActivated: backend.redo() }
    Shortcut { sequence: "Ctrl+S"; enabled: !win.asking; onActivated: if (win.settled()) backend.save() }
    Shortcut { sequence: "Ctrl+Shift+S"; enabled: !win.asking; onActivated: if (win.settled()) backend.saveAs() }
    Shortcut { sequence: "Ctrl+O"; enabled: !win.asking; onActivated: win.leaveFor(backend.openDialog) }
    Shortcut { sequence: "Ctrl+N"; enabled: !win.asking; onActivated: win.leaveFor(backend.newFile) }

    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true

        ColumnLayout {
            anchors.fill: parent
            spacing: 0

            // The file, and what to do with it.
            RowLayout {
                Layout.fillWidth: true
                Layout.preferredHeight: win.barHeight - 1
                Layout.maximumHeight: win.barHeight - 1
                Layout.leftMargin: win.edge
                Layout.rightMargin: win.edge
                spacing: 4

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 0
                    Label {
                        objectName: "fileName"
                        Layout.alignment: Qt.AlignBaseline
                        Layout.fillWidth: true
                        Layout.minimumWidth: Math.min(48, implicitWidth)
                        Layout.maximumWidth: Math.ceil(implicitWidth)
                        text: backend.fileName
                        font.pixelSize: theme.textSize + 2
                        font.bold: true
                        elide: Text.ElideRight
                        horizontalAlignment: Text.AlignLeft
                    }
                    // Unsaved: its place is kept, so that nothing moves for it.
                    Label {
                        Layout.alignment: Qt.AlignBaseline
                        Layout.preferredWidth: 16
                        horizontalAlignment: Text.AlignHCenter
                        text: "•"
                        opacity: backend.dirty ? 1 : 0
                        font.pixelSize: theme.textSize + 2
                        font.bold: true
                    }
                    // Where the playhead is, and how long it all takes.
                    Label {
                        visible: win.width > 640 * theme.textSize / 12
                        Layout.alignment: Qt.AlignBaseline
                        text: qsTr("%1 of %2 s").arg(backend.time.toLocaleString(Qt.locale(translator.language), "f", 1))
                                              .arg(backend.duration.toLocaleString(Qt.locale(translator.language), "f", 1))
                        font.pixelSize: theme.textSize
                        color: theme.secondary
                    }
                    Item { Layout.fillWidth: true }
                }
                Choice {
                    objectName: "scenes"
                    onDone: win.home()
                    visible: backend.sceneNames.length > 1
                    // It gives way before the words beside it do.
                    Layout.fillWidth: true
                    Layout.minimumWidth: 64
                    Layout.preferredWidth: win.width < 560 ? 64 : 180
                    Layout.maximumWidth: 180
                    model: backend.sceneNames
                    currentIndex: backend.sceneNames.indexOf(backend.sceneName)
                    onActivated: at => {
                        backend.sceneName = backend.sceneNames[at]
                        // Broken code keeps the scene there is.
                        currentIndex = Qt.binding(() => backend.sceneNames.indexOf(backend.sceneName))
                    }
                }
                ActionButton {
                    objectName: "animate"
                    pad: win.headPad
                    // Where the words are longer still, they get smaller.
                    Layout.fillWidth: win.width < 560
                    Layout.minimumWidth: 40
                    Layout.maximumWidth: implicitWidth
                    text: qsTr("Animate")
                    hint: qsTr("Changes become movement (A)")
                    plain: true
                    mode: true
                    checked: backend.animating
                    onClicked: { win.commit(); backend.animating = !backend.animating }
                }
                ActionButton { objectName: "codeButton"; pad: win.headPad; Layout.fillWidth: win.width < 560; Layout.minimumWidth: 40; Layout.maximumWidth: implicitWidth; text: qsTr("Code"); hint: "C"; plain: true; checked: win.showCode; onClicked: win.toggleCode(false) }
                ActionButton {
                    id: previewButton
                    objectName: "previewButton"
                    pad: win.headPad
                    // Where the words are longer still, they get smaller.
                    Layout.fillWidth: win.width < 560
                    Layout.minimumWidth: 40
                    Layout.maximumWidth: implicitWidth
                    plain: true
                    // As wide with either word, so that nothing beside it moves.
                    TextMetrics { id: either; font: previewButton.contentItem.font; text: qsTr("Preview") }
                    TextMetrics { id: or_; font: either.font; text: qsTr("Stop") }
                    implicitWidth: Math.ceil(Math.max(either.advanceWidth, or_.advanceWidth)) + 2 * pad + 2
                    text: backend.manim.running ? qsTr("Stop") : qsTr("Preview")
                    hint: qsTr("Render with Manim (R)")
                    onClicked: backend.manim.running ? backend.manim.cancel() : win.preview()
                }
                ActionButton { pad: win.headPad; Layout.fillWidth: win.width < 560; Layout.minimumWidth: 40; Layout.maximumWidth: implicitWidth; text: qsTr("Export"); hint: "Ctrl+Shift+E"; Layout.leftMargin: 4; enabled: !backend.manim.running; onClicked: win.wantsExport() }
            }

            Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Qt.alpha(theme.foreground, 0.12) }

            GridLayout {
                id: middle
                Layout.fillWidth: true
                Layout.fillHeight: true
                columnSpacing: 0
                rowSpacing: 0

                // The shapes.
                Item {
                    id: shelf
                    Layout.row: 0
                    Layout.column: 0
                    Layout.rowSpan: win.stacked ? 2 : 1
                    Layout.preferredWidth: win.shelfWidth
                    Layout.fillHeight: true
                    Rectangle { anchors.right: parent.right; width: 1; height: parent.height; color: Qt.alpha(theme.foreground, 0.12) }
                    Grid {
                        anchors.horizontalCenter: parent.horizontalCenter
                        // The first sign is level with the top of the canvas.
                        y: Math.max(2, win.gap + 8 - 18)
                        spacing: 4
                        columns: win.shelves
                        readonly property int across: Math.ceil(win.tools.length / columns)
                        id: rack
                        Repeater {
                            model: win.tools
                            delegate: ActionButton {
                                id: tool
                                required property var modelData
                                objectName: "tool-" + modelData.kind
                                width: 40
                                implicitHeight: Math.max(14, Math.min(36, (shelf.height - 4 - 4 * rack.across) / rack.across))
                                height: implicitHeight
                                padding: 0
                                plain: true
                                beside: true
                                contentItem: Item { ToolSign { anchors.centerIn: parent; height: Math.min(16, tool.height - 2); kind: tool.modelData.kind } }
                                hint: modelData.name + " (" + modelData.key + ")"
                                Accessible.name: modelData.name
                                onClicked: win.add(modelData.kind)
                            }
                        }
                    }
                }

                // The canvas.
                Item {
                    id: stageBox
                    Layout.row: 0
                    Layout.column: 1
                    Layout.fillWidth: true
                    Layout.margins: win.gap
                    Layout.fillHeight: !win.stacked
                    Layout.preferredHeight: win.stacked ? Math.min(win.roomAcross * 9 / 16, win.roomDown - win.panelHeight - 2 * win.gap) : -1

                    // The frame's edge, where the desktop is as dark as it.
                    Rectangle {
                        x: stage.frame.x - 1
                        y: stage.frame.y - 1
                        width: stage.frame.width + 2
                        height: stage.frame.height + 2
                        color: "transparent"
                        border.color: Qt.alpha(theme.foreground, 0.12)
                    }
                    Stage {
                        id: stage
                        objectName: "stage"
                        anchors.fill: parent
                        source: backend
                        focus: true

                        HoverHandler { id: pointer }
                        MouseArea {
                            anchors.fill: parent
                            enabled: !win.showFilm
                            property string held: ""
                            property point pressedAt
                            property point now
                            property bool moved: false
                            // It alone was picked already, by an earlier click.
                            property bool again: false
                            property bool dropped: false
                            function drop() {
                                dropped = true
                                held === "" ? backend.selected = "" : backend.dropDrag()
                            }
                            property double tapped: 0
                            readonly property bool banding: pressed && moved && !dropped && held === ""
                            onPressed: mouse => {
                                stage.forceActiveFocus()
                                win.held = hand
                                moved = dropped = false
                                pressedAt = now = Qt.point(mouse.x, mouse.y)
                                // A drag takes what is picked, even from under
                                // a line that crosses it.
                                held = stage.objectAt(pressedAt, !(mouse.modifiers & Qt.ShiftModifier))
                                again = held !== "" && backend.selection.length === 1 && backend.selected === held && Date.now() - tapped > 600
                                tapped = Date.now()
                                if (mouse.modifiers & Qt.ShiftModifier)
                                    backend.toggle(held)
                                // One of several keeps them all, to drag together.
                                else if (held === "" || !backend.selection.includes(held))
                                    backend.selected = held
                                if (held !== "")
                                    backend.beginDrag()
                            }
                            onPositionChanged: mouse => {
                                if (dropped)
                                    return
                                // A click that trembles isn't a drag.
                                if (!moved && Math.hypot(mouse.x - pressedAt.x, mouse.y - pressedAt.y) < 4)
                                    return
                                moved = true
                                now = Qt.point(mouse.x, mouse.y)
                                const from = stage.toScene(pressedAt), to = stage.toScene(now)
                                if (held === "")
                                    backend.selectIn(from, to)
                                else
                                    backend.dragBy(Qt.point(to.x - from.x, to.y - from.y), stage.reach(mouse.modifiers))
                            }
                            onReleased: mouse => {
                                win.held = null
                                backend.endDrag()
                                // A plain click picks the one on top, alone,
                                // and another click the one under it.
                                if (!moved && !dropped && held !== "" && !(mouse.modifiers & Qt.ShiftModifier))
                                    backend.selected = again ? stage.nextAt(pressedAt) : stage.objectAt(pressedAt)
                                held = ""
                            }
                            onCanceled: { win.held = null; backend.endDrag(); held = "" }
                            // Where its words are typed: in the code while that is shown.
                            onDoubleClicked: if (backend.selected !== "") win.write()
                            id: hand
                        }

                        // How near is near enough to snap, in the frame's
                        // units. Ctrl leaves the drag free.
                        function reach(modifiers) { return modifiers & Qt.ControlModifier ? 0 : 8 * 8 / Math.max(1, stage.frame.height) }

                        Repeater {
                            model: backend.guides
                            delegate: Rectangle {
                                required property var modelData
                                readonly property point at: stage.toItem(modelData.across ? Qt.point(modelData.at, 0) : Qt.point(0, modelData.at))
                                x: modelData.across ? at.x : stage.frame.x
                                y: modelData.across ? stage.frame.y : at.y
                                width: modelData.across ? 1 : stage.frame.width
                                height: modelData.across ? stage.frame.height : 1
                                color: theme.accent
                            }
                        }
                        Rectangle {
                            visible: hand.banding
                            x: Math.min(hand.pressedAt.x, hand.now.x)
                            y: Math.min(hand.pressedAt.y, hand.now.y)
                            width: Math.abs(hand.pressedAt.x - hand.now.x)
                            height: Math.abs(hand.pressedAt.y - hand.now.y)
                            color: Qt.alpha(theme.accent, 0.12)
                            border.color: theme.accent
                        }

                        Item {
                            id: marks
                            objectName: "marks"
                            anchors.fill: parent
                            clip: true
                            visible: !win.showFilm && !backend.playing
                            readonly property var boxes: stage.boxes
                            readonly property var one: boxes.length === 1 && backend.selection.length === 1 ? backend.properties : ({})
                            readonly property var ends: one.ends || []
                            // How far from its middle a box's handles are. They
                            // leave something small room to be dragged itself.
                            function hold(size) { return Math.max(size / 2 + 6, 22) }
                            // On whole pixels, and in the frame's edge for what
                            // reaches past it, as a number plane does.
                            function around(box, alone) {
                                const across = alone ? hold(box.width) : box.width / 2 + 6, up = alone ? hold(box.height) : box.height / 2 + 6
                                const x = box.x + box.width / 2, y = box.y + box.height / 2, frame = stage.frame
                                const left = Math.round(Math.max(frame.x + 6, x - across)), top = Math.round(Math.max(frame.y + 6, y - up))
                                return Qt.rect(left, top, Math.max(12, Math.round(Math.min(frame.x + frame.width - 6, x + across)) - left),
                                               Math.max(12, Math.round(Math.min(frame.y + frame.height - 6, y + up)) - top))
                            }

                            Repeater {
                                model: marks.boxes
                                delegate: Rectangle {
                                    required property var modelData
                                    visible: marks.ends.length === 0
                                    readonly property rect drawn: marks.around(modelData, marks.boxes.length === 1)
                                    x: drawn.x
                                    y: drawn.y
                                    width: drawn.width
                                    height: drawn.height
                                    color: "transparent"
                                    border.width: marks.boxes.length === 1 ? 2 : 1
                                    border.color: theme.accent
                                    radius: Math.min(4, theme.radius)
                                }
                            }
                            // The corners size it about its middle. They stay
                            // while the box under them is made anew.
                            Repeater {
                                model: [[-1, -1], [1, -1], [-1, 1], [1, 1]]
                                delegate: Handle {
                                    required property var modelData
                                    readonly property rect box: marks.boxes.length === 1 ? marks.boxes[0] : Qt.rect(0, 0, 0, 0)
                                    objectName: "corner" + modelData[0] + modelData[1]
                                    visible: marks.one.kind !== undefined && marks.ends.length === 0 && marks.one.kind !== "Line" && marks.one.kind !== "Arrow"
                                    readonly property rect drawn: marks.around(box, true)
                                    // In the middle of the line it sits on.
                                    at: Qt.point(modelData[0] < 0 ? drawn.x + 1 : drawn.x + drawn.width - 1, modelData[1] < 0 ? drawn.y + 1 : drawn.y + drawn.height - 1)
                                    shape: modelData[0] === modelData[1] ? Qt.SizeFDiagCursor : Qt.SizeBDiagCursor
                                    // As it was when the drag began: it grows by
                                    // as much as the hand has moved since.
                                    property rect first
                                    // Held at the frame's edge, it is short of the corner it stands for.
                                    property size short_
                                    onHeld: {
                                        first = box
                                        short_ = Qt.size(marks.hold(box.width) - Math.abs(at.x - box.x - box.width / 2), marks.hold(box.height) - Math.abs(at.y - box.y - box.height / 2))
                                    }
                                    onMoved: (point, modifiers) => {
                                        const bound = (size, before, now) => Math.max(0.2, Math.min(5, Math.max(1, before / 2 + size - marks.hold(before)) / Math.max(0.5, now / 2)))
                                        const across = bound(Math.abs(point.x - box.x - box.width / 2) + short_.width, first.width, box.width)
                                        const up = bound(Math.abs(point.y - box.y - box.height / 2) + short_.height, first.height, box.height)
                                        if (marks.one.free && !(modifiers & Qt.ShiftModifier))
                                            backend.dragCorner(across, up)
                                        else
                                            backend.dragCorner(Math.max(across, up), Math.max(across, up))
                                    }
                                }
                            }
                            Repeater {
                                model: 2
                                delegate: Handle {
                                    required property int index
                                    objectName: "end" + index
                                    visible: marks.ends.length === 2
                                    at: visible ? stage.toItem(marks.ends[index]) : Qt.point(0, 0)
                                    shape: Qt.CrossCursor
                                    round: true
                                    onMoved: (point, modifiers) => backend.dragLineEnd(index === 1, stage.toScene(point), stage.reach(modifiers))
                                }
                            }
                        }
                    }
                    Loader {
                        id: film
                        active: false
                        visible: win.showFilm
                        x: stage.frame.x
                        y: stage.frame.y
                        width: stage.frame.width
                        height: stage.frame.height
                        source: "PreviewPlayer.qml"
                        // A hand reaching for what is in the film is told what it is.
                        HoverHandler { onPointChanged: if (win.showFilm) reading.restart() }
                    }
                    // The playhead goes along with the film.
                    Connections {
                        target: film.item
                        enabled: win.showFilm
                        function onTimeChanged() { if (film.item.playing) backend.time = film.item.time }
                    }

                    // What is going on, along the top of the canvas.
                    Rectangle {
                        objectName: "notice"
                        readonly property string text: backend.manim.running
                            ? qsTr("Manim is rendering, %1%").arg(Math.min(99, Math.floor(backend.manim.progress * 100)).toLocaleString(Qt.locale(translator.language), "f", 0))
                            : win.showFilm ? qsTr("Manim's preview. Escape goes back.")
                            : win.waiting !== "" ? qsTr("The preview is ready. R shows it.")
                            : backend.problem !== "" ? (backend.problemLine > 0 ? qsTr("Line %1: %2").arg(backend.problemLine).arg(backend.problem) : backend.problem)
                            : backend.codeSteps > 0 ? qsTr("%Ln steps only show in Manim's preview", "", backend.codeSteps) : ""
                        visible: text !== "" && opacity > 0
                        // What isn't wrong stays only long enough to be read.
                        readonly property int unseen: backend.codeSteps
                        onUnseenChanged: reading.restart()
                        Component.onCompleted: reading.restart()
                        opacity: (win.showFilm || (backend.problem === "" && win.waiting === "")) && !backend.manim.running && !reading.running ? 0 : 1
                        Behavior on opacity { NumberAnimation { duration: 300 } }
                        Timer { id: reading; interval: 4000 }
                        Connections { target: win; function onShowFilmChanged() { if (win.showFilm) reading.restart() } }
                        anchors.horizontalCenter: parent.horizontalCenter
                        y: stage.frame.y + 10
                        width: Math.min(stage.frame.width - 24, notice.implicitWidth + 24)
                        height: notice.implicitHeight + 12
                        radius: theme.radius
                        color: Qt.alpha(theme.background, 0.92)
                        border.color: Qt.alpha(theme.foreground, 0.2)
                        Label {
                            id: notice
                            anchors.centerIn: parent
                            width: Math.min(implicitWidth, parent.width - 24)
                            text: parent.text
                            elide: Text.ElideRight
                            font.pixelSize: theme.textSize
                        }
                    }
                    Rectangle {
                        id: toast
                        objectName: "toast"
                        property alias text: words.text
                        function show(message) { words.text = message; opacity = 1; fade.restart() }
                        opacity: 0
                        visible: opacity > 0
                        anchors.horizontalCenter: parent.horizontalCenter
                        y: stage.frame.y + stage.frame.height - height - 12
                        width: Math.min(stage.frame.width - 24, words.implicitWidth + 28)
                        height: words.height + 16
                        radius: theme.radius
                        color: theme.background
                        border.color: theme.accent
                        Behavior on opacity { NumberAnimation { duration: 150 } }
                        Timer { id: fade; interval: 4000; onTriggered: toast.opacity = 0 }
                        Label {
                            id: words
                            anchors.centerIn: parent
                            width: Math.min(implicitWidth, stage.frame.width - 52)
                            wrapMode: Text.Wrap
                            font.pixelSize: theme.textSize + 1
                        }
                    }
                }

                // The right side: what is selected, or the code.
                Rectangle {
                    Layout.row: win.stacked ? 1 : 0
                    Layout.column: win.stacked ? 1 : 2
                    Layout.preferredWidth: win.stacked ? win.roomAcross + 2 * win.gap : win.panelWidth
                    Layout.fillWidth: win.stacked
                    Layout.fillHeight: true
                    color: theme.background
                    Rectangle {
                        anchors.left: parent.left
                        anchors.top: parent.top
                        width: win.stacked ? parent.width : 1
                        height: win.stacked ? 1 : parent.height
                        color: divider.containsMouse || divider.pressed ? theme.accent : Qt.alpha(theme.foreground, 0.12)
                    }

                    StackLayout {
                        anchors.fill: parent
                        currentIndex: win.showCode ? 1 : 0
                        Inspector {
                            id: inspector
                            onDone: win.home()
                            onShowKeys: help.open()
                            onShowLine: line => { win.showCode = true; code.showLine(line) }
                        }
                        CodePane {
                            id: code
                            onDone: win.home()
                        }
                    }
                    MouseArea {
                        id: divider
                        objectName: "divider"
                        visible: win.showCode && !win.stacked
                        anchors.left: parent.left
                        // Beside the bar the code has at this edge in languages
                        // read from the right.
                        anchors.leftMargin: win.rightToLeft ? -9 : -4
                        width: 9
                        height: parent.height
                        hoverEnabled: true
                        preventStealing: true
                        cursorShape: Qt.SplitHCursor
                        onPositionChanged: mouse => {
                            if (!pressed)
                                return
                            const x = mapToItem(null, mouse.x, 0).x
                            win.codeShare = (win.rightToLeft ? x : win.width - x) / win.width
                        }
                        // As wide as it comes.
                        onDoubleClicked: win.codeShare = 0
                    }
                }
            }

            // The transport and the timeline.
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: win.timelineHeight
                color: theme.background
                Rectangle { width: parent.width; height: 1; color: Qt.alpha(theme.foreground, 0.12) }
                RowLayout {
                    anchors.fill: parent
                    anchors.topMargin: 1
                    spacing: 0
                    // Under the tools, and as wide.
                    Item {
                        Layout.preferredWidth: win.shelfWidth
                        Layout.maximumWidth: win.shelfWidth
                        Layout.fillHeight: true
                        Rectangle { anchors.right: parent.right; width: 1; height: parent.height; color: Qt.alpha(theme.foreground, 0.12) }
                        Column {
                            anchors.centerIn: parent
                            spacing: 4
                            ActionButton {
                                id: play
                                objectName: "play"
                                readonly property bool playing: win.showFilm ? film.item.playing : backend.playing
                                width: 40
                                height: 36
                                padding: 0
                                plain: true
                                beside: true
                                text: playing ? qsTr("Pause") : qsTr("Play")
                                hint: text + " (" + qsTr("Space") + ")"
                                contentItem: Item { ToolSign { anchors.centerIn: parent; kind: play.playing ? "pause" : "play" } }
                                onClicked: { win.commit(); win.showFilm ? film.item.toggle() : backend.togglePlaying() }
                            }
                            ActionButton {
                                width: 40
                                height: 36
                                padding: 0
                                plain: true
                                beside: true
                                text: qsTr("Add pause")
                                hint: text + " (W)"
                                contentItem: Item { ToolSign { anchors.centerIn: parent; kind: "wait" } }
                                onClicked: { win.commit(); backend.addWait() }
                            }
                        }
                    }
                    TimelinePane {
                        id: strip
                        objectName: "timeline"
                        onReached: win.home()
                        onTouched: win.closeFilm()
                        onSought: win.go(() => {})
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                    }
                }
            }
        }
    }

    // A small grip on the canvas.
    component Handle: Rectangle {
        id: handle
        property point at
        property int shape: Qt.ArrowCursor
        property bool round: false
        signal held()
        signal moved(point point, int modifiers)
        x: at.x - width / 2
        y: at.y - height / 2
        width: 12
        height: 12
        radius: round ? width / 2 : Math.min(2, theme.radius)
        color: theme.background
        border.width: 2
        border.color: theme.accent
        MouseArea {
            anchors.fill: parent
            anchors.margins: -5
            cursorShape: handle.shape
            preventStealing: true
            id: grab
            property bool dropped: false
            function drop() { dropped = true; backend.dropDrag() }
            onPressed: { stage.forceActiveFocus(); dropped = false; win.held = grab; backend.beginDrag(); handle.held() }
            onPositionChanged: mouse => { if (!dropped) handle.moved(mapToItem(stage, mouse.x, mouse.y), mouse.modifiers) }
            onReleased: { win.held = null; backend.endDrag() }
            onCanceled: { win.held = null; backend.endDrag() }
        }
    }

    component Sheet: Popup {
        id: sheet
        default property alias content: inside.data
        property string heading: ""
        anchors.centerIn: Overlay.overlay
        // What a sheet has room for in a narrow window.
        readonly property real room: win.width - 80
        modal: true
        focus: true
        padding: 24
        onClosed: win.home()
        // The style's own is pale, whatever the theme.
        Overlay.modal: Rectangle { color: Qt.rgba(0, 0, 0, 0.55) }
        background: Rectangle {
            color: theme.background
            border.color: Qt.alpha(theme.foreground, 0.2)
            radius: theme.radius
        }
        ColumnLayout {
            id: inside
            spacing: 14
            // A popup is not an Item and doesn't inherit the window's
            // mirroring, so its content opts in.
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true
            Label {
                visible: sheet.heading !== ""
                Layout.fillWidth: true
                text: sheet.heading
                font.pixelSize: theme.textSize + 5
                font.bold: true
                horizontalAlignment: Text.AlignLeft
            }
        }
    }
    component Words: Label {
        Layout.preferredWidth: Math.min(420, win.width - 80)
        Layout.fillWidth: true
        wrapMode: Text.Wrap
        font.pixelSize: theme.textSize + 1
        horizontalAlignment: Text.AlignLeft
    }

    Sheet {
        id: leave
        objectName: "leave"
        heading: qsTr("Save your changes?")
        // Dismissing it loses nothing and goes nowhere.
        property bool answered: false
        onAboutToShow: answered = false
        onAboutToHide: if (!answered) win.afterwards = null
        Shortcut { sequences: ["Return", "Ctrl+S"]; enabled: leave.opened; onActivated: leave.save() }
        function save() { answered = true; close(); backend.save() }
        Words { text: qsTr("%1 has changes that aren't saved.").arg(backend.fileName) }
        RowLayout {
            Layout.alignment: Qt.AlignRight
            ActionButton { text: qsTr("Cancel"); onClicked: leave.close() }
            ActionButton { objectName: "discard"; text: qsTr("Discard"); onClicked: { leave.answered = true; leave.close(); win.goOn() } }
            ActionButton { text: qsTr("Save"); strong: true; onClicked: leave.save() }
        }
    }

    Sheet {
        id: conflict
        objectName: "conflict"
        heading: qsTr("The file changed on disk")
        Words { text: qsTr("Another program changed %1 while you had unsaved changes here. Taking its version can be undone.").arg(backend.fileName) }
        RowLayout {
            Layout.alignment: Qt.AlignRight
            ActionButton { pad: win.headPad; text: qsTr("Decide later"); onClicked: conflict.close() }
            ActionButton { pad: win.headPad; text: qsTr("Keep mine"); onClicked: { backend.keepMine(); conflict.close() } }
            ActionButton { pad: win.headPad; text: qsTr("Take the file's"); strong: true; onClicked: { backend.reload(); conflict.close() } }
        }
    }

    Sheet {
        id: exporter
        objectName: "exporter"
        heading: qsTr("Export")
        property string format: "mp4"
        property string quality: "h"
        function go() { close(); backend.exportDialog(format, quality) }
        Shortcut { sequence: "Return"; enabled: exporter.opened; onActivated: exporter.go() }
        GridLayout {
            columns: 2
            Repeater {
                model: [
                    { format: "mp4", name: qsTr("MP4 video") },
                    { format: "gif", name: qsTr("GIF") },
                    { format: "mov", name: qsTr("Transparent video (MOV)") },
                    { format: "png", name: qsTr("Last frame (PNG)") }
                ]
                delegate: ActionButton {
                    required property var modelData
                    Layout.fillWidth: true
                    Layout.preferredWidth: Math.min(220, exporter.room / 2)
                    text: modelData.name
                    checked: exporter.format === modelData.format
                    onClicked: exporter.format = modelData.format
                }
            }
        }
        RowLayout {
            Repeater {
                model: [["l", "480p"], ["m", "720p"], ["h", "1080p"], ["k", "4K"]]
                delegate: ActionButton {
                    required property var modelData
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    text: modelData[1]
                    checked: exporter.quality === modelData[0]
                    onClicked: exporter.quality = modelData[0]
                }
            }
        }
        RowLayout {
            Layout.alignment: Qt.AlignRight
            ActionButton { text: qsTr("Cancel"); onClicked: exporter.close() }
            ActionButton { text: qsTr("Choose where…"); strong: true; onClicked: exporter.go() }
        }
    }

    Sheet {
        id: setup
        objectName: "setup"
        heading: backend.manim.installing ? qsTr("Installing Manim…") : qsTr("Manim isn't installed")
        Words {
            text: backend.manim.canInstall
                ? qsTr("The canvas works without it, but previews and exports are drawn by Manim. This installs it for you alone, with uv:")
                : qsTr("The canvas works without it, but previews and exports are drawn by Manim. Install uv, then run:")
        }
        Label {
            text: "uv tool install --with typst manim"
            font.family: "monospace"
            font.pixelSize: theme.textSize + 1
            LayoutMirroring.enabled: false
        }
        ProgressBar { visible: backend.manim.installing; indeterminate: visible; Layout.fillWidth: true }
        RowLayout {
            Layout.alignment: Qt.AlignRight
            ActionButton { text: qsTr("Look again"); visible: !backend.manim.installing; onClicked: backend.manim.look() }
            ActionButton {
                text: backend.manim.installing ? qsTr("Stop") : qsTr("Close")
                onClicked: { if (backend.manim.installing) backend.manim.cancel(); setup.close() }
            }
            ActionButton { text: qsTr("Install"); strong: true; visible: backend.manim.canInstall && !backend.manim.installing; onClicked: backend.manim.install() }
        }
    }

    Sheet {
        id: failure
        objectName: "failure"
        heading: qsTr("Manim couldn't finish")
        Words { Layout.preferredWidth: Math.min(600, failure.room); text: backend.manim.error; font.family: "monospace" }
        ScrollView {
            visible: backend.manim.log !== ""
            Layout.preferredWidth: Math.min(600, failure.room)
            Layout.preferredHeight: 220
            clip: true
            TextArea {
                // The style leaves room above for a label it doesn't have.
                topInset: 0
                topPadding: 10
                bottomPadding: 10
                readOnly: true
                text: backend.manim.log
                font.family: "monospace"
                font.pixelSize: theme.textSize - 1
                color: theme.secondary
                background: Rectangle { color: Qt.alpha(theme.foreground, 0.05) }
            }
        }
        ActionButton { Layout.alignment: Qt.AlignRight; text: qsTr("Close"); strong: true; onClicked: failure.close() }
    }

    Sheet {
        id: help
        objectName: "help"
        heading: qsTr("Shortcuts")
        Flickable {
            // The keys that opened it close it: a sheet keeps them from the window.
            focus: true
            Keys.onPressed: event => {
                if (event.text === "?" || event.key === Qt.Key_F1) {
                    help.close()
                    event.accepted = true
                }
            }
            readonly property bool long_: keysGrid.implicitHeight > win.height - 130
            implicitWidth: keysGrid.implicitWidth + (long_ ? 16 : 0)
            implicitHeight: Math.min(keysGrid.implicitHeight, win.height - 130)
            contentHeight: keysGrid.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: Bar { policy: keysGrid.implicitHeight > win.height - 130 ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff }
            GridLayout {
                id: keysGrid
                // Side by side where the words of this language have room.
                readonly property var all: [
                    "1 – 9, 0", qsTr("Add a shape or axes"), "Space", qsTr("Play or pause"),
                    "T", qsTr("Add text"), "PgUp PgDn", qsTr("Step before or after"),
                    "M, G", qsTr("Add an equation or a graph"), "Home End", qsTr("Start or end"),
                    "Tab, Ctrl+A", qsTr("Select the next object, or all"), "W", qsTr("Add a pause"),
                    "← → ↑ ↓", qsTr("Move the object, further with Shift"), "[ ]", qsTr("Move the step"),
                    "+ −", qsTr("Resize"), "J", qsTr("Play with the one before"),
                    ", .", qsTr("Turn"), "R", qsTr("Preview with Manim"),
                    "A", qsTr("Animate changes"), "Ctrl+Shift+E", qsTr("Export"),
                    "N", qsTr("Start another move"), "C, Ctrl+E", qsTr("Show or hide the code"),
                    "F", qsTr("Move along a curve"), "Ctrl+Z", qsTr("Undo"),
                    "L", qsTr("Attach one object to another, or detach it"), "Ctrl+Shift+Z", qsTr("Redo"),
                    "K", qsTr("Keep a line on a graph, or between two objects"), "Ctrl+S", qsTr("Save"),
                    "I", qsTr("Turn one object into another"), "Ctrl+Shift+S", qsTr("Save as"),
                    "X", qsTr("Fade out"), "Ctrl+N Ctrl+O", qsTr("New or open"),
                    "Return", qsTr("Edit the text"), "Escape", qsTr("Leave the code, or stop"),
                    "Ctrl+D", qsTr("Duplicate"), "?, F1", qsTr("Show or hide the shortcuts"),
                    "Delete", qsTr("Delete"), "Q, Ctrl+Q", qsTr("Quit")
                ]
                FontMetrics { id: letters; font.pixelSize: theme.textSize + 1; font.bold: true }
                function widest(column) {
                    let most = 0
                    for (let i = column; i < all.length; i += 4)
                        most = Math.max(most, letters.advanceWidth(all[i]))
                    return most
                }
                columns: widest(0) + widest(1) + widest(2) + widest(3) + 3 * columnSpacing + 24 > help.room ? 2 : 4
                // Read down in one pair of columns, one topic follows another.
                function sorted(all) {
                    if (columns === 4)
                        return all
                    const pairs = [[], []]
                    for (let i = 0; i < all.length; i += 2)
                        pairs[i / 2 % 2].push(all[i], all[i + 1])
                    return pairs[0].concat(pairs[1])
                }
                columnSpacing: 20
                rowSpacing: 7
                Repeater {
                    model: keysGrid.sorted(keysGrid.all)
                    delegate: Label {
                        required property string modelData
                        required property int index
                        text: modelData
                        font.pixelSize: theme.textSize + 1
                        // The two halves stand clear of each other.
                        Layout.rightMargin: keysGrid.columns === 4 && index % 4 === 1 ? 24 : 0
                        font.bold: index % 2 === 0
                        color: index % 2 === 0 ? theme.foreground : theme.secondary
                        horizontalAlignment: Text.AlignLeft
                        Layout.maximumWidth: index % 2 === 0 ? implicitWidth : Math.max(120, help.room - 190)
                        wrapMode: Text.Wrap
                    }
                }
            }
        }
    }
}
