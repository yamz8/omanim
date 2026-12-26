import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import Omanim

ApplicationWindow {
    id: win
    width: 1200
    height: 780
    minimumWidth: 760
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

    // Single keys belong to a text field while it has the keyboard, and to a
    // dialog while one is open.
    readonly property bool typing: activeFocusItem !== null && activeFocusItem.cursorPosition !== undefined
    readonly property bool asking: help.opened || leave.opened || conflict.opened || exporter.opened || setup.opened || failure.opened
    readonly property bool keys: !typing && !asking

    readonly property var tools: [
        { key: "1", kind: "Circle", sign: "●", name: qsTr("Circle") },
        { key: "2", kind: "Square", sign: "■", name: qsTr("Square") },
        { key: "3", kind: "Rectangle", sign: "▬", name: qsTr("Rectangle") },
        { key: "4", kind: "Triangle", sign: "▲", name: qsTr("Triangle") },
        { key: "5", kind: "Star", sign: "★", name: qsTr("Star") },
        { key: "6", kind: "Line", sign: "╱", name: qsTr("Line") },
        { key: "7", kind: "Arrow", sign: "→", name: qsTr("Arrow") },
        { key: "8", kind: "Dot", sign: "•", name: qsTr("Dot") },
        { key: "9", kind: "Axes", sign: "┼", name: qsTr("Axes") },
        { key: "0", kind: "NumberPlane", sign: "▦", name: qsTr("Number plane") },
        { key: "G", kind: "plot", sign: "∿", name: qsTr("Graph") },
        { key: "T", kind: "Text", sign: "T", name: qsTr("Text") },
        { key: "M", kind: "MathTypst", sign: "∑", name: qsTr("Equation") }
    ]

    function add(kind) {
        closeFilm()
        if (kind === "plot") {
            backend.addGraph()
            if (!showCode)
                Qt.callLater(inspector.editText)
            return
        }
        // Under the mouse when it is over the canvas, else in the middle.
        const inside = pointer.hovered
        const at = inside ? stage.toScene(pointer.point.position) : Qt.point(0, 0)
        backend.addObject(kind, Qt.point(Math.max(-7, Math.min(7, at.x)), Math.max(-3.9, Math.min(3.9, at.y))))
        if ((kind === "Text" || kind === "MathTypst") && !showCode)
            Qt.callLater(inspector.editText)
    }
    function home() { stage.forceActiveFocus() }
    function toggleCode() {
        showCode = !showCode
        if (showCode)
            code.code.forceActiveFocus()
        else
            home()
    }
    function closeFilm() {
        if (showFilm)
            film.item.stop()
        showFilm = false
    }
    function preview() {
        if (!backend.manim.installed)
            setup.open()
        else
            backend.preview()
    }
    function wantsExport() {
        if (!backend.manim.installed)
            setup.open()
        else
            exporter.open()
    }

    // Leaving the file, whichever way, asks about unsaved work first.
    property var afterwards: null
    property bool quitting: false
    function leaveFor(action) {
        if (!backend.dirty) {
            action()
            return
        }
        afterwards = action
        leave.open()
    }
    function goOn() {
        const action = afterwards
        afterwards = null
        if (action)
            action()
    }
    function quit() { quitting = true; win.close() }
    onClosing: close => {
        if (backend.dirty && !quitting) {
            close.accepted = false
            leaveFor(quit)
        }
    }

    Connections {
        target: backend
        function onSaid(message) { toast.show(message) }
        function onSaved() { win.goOn() }
        function onSaveDismissed() { win.afterwards = null }
        function onFileChanged() { if (backend.conflict && !conflict.opened) conflict.open() }
    }
    Connections {
        target: backend.manim
        function onPreviewReady(path) {
            film.active = true
            film.item.start("file://" + encodeURI(path).replace(/#/g, "%23").replace(/\?/g, "%3F"))
            win.showFilm = true
        }
        function onFailed() { failure.open() }
        function onChanged() { if (backend.manim.installed && setup.opened) setup.close() }
    }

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
    Shortcut { sequence: "Q"; enabled: win.keys; onActivated: win.leaveFor(win.quit) }
    Shortcut { sequence: "Ctrl+Q"; onActivated: win.leaveFor(win.quit) }
    Shortcut { sequence: "Space"; enabled: win.keys; onActivated: win.showFilm ? film.item.toggle() : backend.togglePlaying() }
    Shortcut { sequence: "A"; enabled: win.keys; onActivated: backend.animating = !backend.animating }
    Shortcut { sequence: "W"; enabled: win.keys; onActivated: backend.addWait() }
    Shortcut { sequence: "C"; enabled: win.keys; onActivated: win.toggleCode() }
    Shortcut { sequence: "Ctrl+E"; enabled: !win.asking; onActivated: win.toggleCode() }
    Shortcut { sequence: "R"; enabled: win.keys; onActivated: win.preview() }
    Shortcut { sequence: "Ctrl+R"; enabled: !win.asking; onActivated: win.preview() }
    Shortcut { sequence: "Ctrl+Shift+E"; enabled: !win.asking; onActivated: win.wantsExport() }
    Shortcut { sequence: "Tab"; enabled: win.keys; onActivated: backend.selectNext(1) }
    Shortcut { sequence: "Shift+Tab"; enabled: win.keys; onActivated: backend.selectNext(-1) }
    Shortcut { sequence: "Ctrl+A"; enabled: win.keys; onActivated: backend.selectAll() }
    Shortcut { sequence: "Return"; enabled: win.keys && !win.showCode; onActivated: inspector.editText() }
    Shortcut { sequences: ["Delete", "Backspace"]; enabled: win.keys; onActivated: backend.removeSelected() }
    Shortcut { sequences: ["+", "="]; enabled: win.keys; onActivated: backend.resize(1.1) }
    Shortcut { sequence: "-"; enabled: win.keys; onActivated: backend.resize(1 / 1.1) }
    Shortcut { sequence: ","; enabled: win.keys; onActivated: backend.turn(15) }
    Shortcut { sequence: "."; enabled: win.keys; onActivated: backend.turn(-15) }
    Shortcut { sequence: "["; enabled: win.keys; onActivated: backend.moveStep(-1) }
    Shortcut { sequence: "]"; enabled: win.keys; onActivated: backend.moveStep(1) }
    Shortcut { sequence: "J"; enabled: win.keys; onActivated: backend.joinPrevious() }
    Shortcut { sequence: "Home"; enabled: win.keys; onActivated: backend.time = 0 }
    Shortcut { sequence: "End"; enabled: win.keys; onActivated: backend.time = backend.duration }
    Shortcut { sequence: "PgUp"; enabled: win.keys; onActivated: backend.jump(-1) }
    Shortcut { sequence: "PgDown"; enabled: win.keys; onActivated: backend.jump(1) }
    // With an object selected the arrows move it; otherwise they step in time.
    Shortcut { sequence: "Left"; enabled: win.keys; onActivated: backend.selected ? backend.nudge(-0.1, 0) : backend.jump(-1) }
    Shortcut { sequence: "Right"; enabled: win.keys; onActivated: backend.selected ? backend.nudge(0.1, 0) : backend.jump(1) }
    Shortcut { sequence: "Up"; enabled: win.keys && backend.selected !== ""; onActivated: backend.nudge(0, 0.1) }
    Shortcut { sequence: "Down"; enabled: win.keys && backend.selected !== ""; onActivated: backend.nudge(0, -0.1) }
    Shortcut {
        sequence: "Escape"
        enabled: win.keys
        onActivated: {
            if (win.showFilm)
                win.closeFilm()
            else if (backend.manim.running)
                backend.manim.cancel()
            else
                backend.selected = ""
        }
    }
    Shortcut { sequences: [StandardKey.Undo]; enabled: !win.asking; onActivated: backend.undo() }
    Shortcut { sequences: ["Ctrl+Shift+Z", "Ctrl+Y"]; enabled: !win.asking; onActivated: backend.redo() }
    Shortcut { sequence: "Ctrl+S"; enabled: !win.asking; onActivated: { win.home(); backend.save() } }
    Shortcut { sequence: "Ctrl+Shift+S"; enabled: !win.asking; onActivated: { win.home(); backend.saveAs() } }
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
                Layout.margins: 10
                spacing: 8

                Label {
                    objectName: "fileName"
                    Layout.leftMargin: 6
                    Layout.fillWidth: true
                    text: (backend.dirty ? "• " : "") + backend.fileName
                    font.pixelSize: theme.textSize + 2
                    font.bold: true
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignLeft
                }
                ComboBox {
                    visible: backend.sceneNames.length > 1
                    implicitHeight: 40
                    implicitWidth: 180
                    focusPolicy: Qt.NoFocus
                    Material.roundedScale: theme.radius
                    model: backend.sceneNames
                    currentIndex: backend.sceneNames.indexOf(backend.sceneName)
                    onActivated: at => backend.sceneName = backend.sceneNames[at]
                }
                ActionButton {
                    objectName: "animate"
                    text: qsTr("Animate")
                    hint: qsTr("Changes become movement (A)")
                    checked: backend.animating
                    onClicked: backend.animating = !backend.animating
                }
                ActionButton { objectName: "codeButton"; text: qsTr("Code"); hint: "C"; checked: win.showCode; onClicked: win.toggleCode() }
                ActionButton {
                    objectName: "previewButton"
                    text: backend.manim.running ? qsTr("Stop") : qsTr("Preview")
                    hint: qsTr("Render with Manim (R)")
                    onClicked: backend.manim.running ? backend.manim.cancel() : win.preview()
                }
                ActionButton { text: qsTr("Export"); hint: "Ctrl+Shift+E"; strong: true; enabled: !backend.manim.running; onClicked: win.wantsExport() }
            }

            RowLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 0

                // The shapes.
                Item {
                    Layout.preferredWidth: 56
                    Layout.fillHeight: true
                    Column {
                        anchors.horizontalCenter: parent.horizontalCenter
                        y: 2
                        spacing: 4
                        Repeater {
                            model: win.tools
                            delegate: ActionButton {
                                id: tool
                                required property var modelData
                                objectName: "tool-" + modelData.kind
                                width: 40
                                implicitHeight: Math.min(36, (stageBox.height - 4 - 4 * win.tools.length) / win.tools.length)
                                height: implicitHeight
                                leftPadding: 0
                                rightPadding: 0
                                text: modelData.sign
                                hint: modelData.name + " (" + modelData.key + ")"
                                onClicked: win.add(modelData.kind)
                            }
                        }
                    }
                }

                // The canvas.
                Item {
                    id: stageBox
                    Layout.fillWidth: true
                    Layout.fillHeight: true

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
                            readonly property bool banding: pressed && moved && held === ""
                            onPressed: mouse => {
                                stage.forceActiveFocus()
                                moved = false
                                pressedAt = now = Qt.point(mouse.x, mouse.y)
                                held = stage.objectAt(pressedAt)
                                if (mouse.modifiers & Qt.ShiftModifier)
                                    backend.toggle(held)
                                // One of several keeps them all, to drag together.
                                else if (held === "" || !backend.selection.includes(held))
                                    backend.selected = held
                                if (held !== "")
                                    backend.beginDrag()
                            }
                            onPositionChanged: mouse => {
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
                                backend.endDrag()
                                // A plain click on one of several picks it alone.
                                if (!moved && held !== "" && !(mouse.modifiers & Qt.ShiftModifier))
                                    backend.selected = held
                                held = ""
                            }
                            onCanceled: { backend.endDrag(); held = "" }
                            onDoubleClicked: if (backend.selected !== "") inspector.editText()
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
                            visible: !win.showFilm && !backend.playing
                            readonly property var boxes: stage.boxes
                            readonly property var one: boxes.length === 1 && backend.selection.length === 1 ? backend.properties : ({})
                            readonly property var ends: one.ends || []

                            Repeater {
                                model: marks.boxes
                                delegate: Rectangle {
                                    required property var modelData
                                    visible: marks.ends.length === 0
                                    x: modelData.x - 6
                                    y: modelData.y - 6
                                    width: modelData.width + 12
                                    height: modelData.height + 12
                                    color: "transparent"
                                    border.width: 2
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
                                    at: Qt.point(box.x + box.width / 2 + modelData[0] * (box.width / 2 + 6), box.y + box.height / 2 + modelData[1] * (box.height / 2 + 6))
                                    shape: modelData[0] === modelData[1] ? Qt.SizeFDiagCursor : Qt.SizeBDiagCursor
                                    onMoved: (point, modifiers) => {
                                        const bound = (size, half) => Math.max(0.2, Math.min(5, Math.max(4, size - 6) / Math.max(1, half)))
                                        const across = bound(Math.abs(point.x - box.x - box.width / 2), box.width / 2)
                                        const up = bound(Math.abs(point.y - box.y - box.height / 2), box.height / 2)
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
                    }

                    // What is going on, along the top of the canvas.
                    Rectangle {
                        objectName: "notice"
                        readonly property string text: backend.manim.running
                            ? qsTr("Manim is rendering, %1%").arg(Math.round(backend.manim.progress * 100).toLocaleString(Qt.locale(translator.language), "f", 0))
                            : win.showFilm ? qsTr("Manim's preview. Escape goes back.")
                            : backend.problem !== "" ? (backend.problemLine > 0 ? qsTr("Line %1: %2").arg(backend.problemLine).arg(backend.problem) : backend.problem)
                            : backend.codeSteps > 0 ? qsTr("%Ln steps only show in Manim's preview", "", backend.codeSteps) : ""
                        visible: text !== ""
                        anchors.horizontalCenter: parent.horizontalCenter
                        y: stage.frame.y + 10
                        width: Math.min(parent.width - 20, notice.implicitWidth + 24)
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
                        width: Math.min(parent.width - 20, words.implicitWidth + 28)
                        height: words.height + 16
                        radius: theme.radius
                        color: theme.background
                        border.color: theme.accent
                        Behavior on opacity { NumberAnimation { duration: 150 } }
                        Timer { id: fade; interval: 4000; onTriggered: toast.opacity = 0 }
                        Label {
                            id: words
                            anchors.centerIn: parent
                            width: Math.min(implicitWidth, stageBox.width - 48)
                            wrapMode: Text.Wrap
                            font.pixelSize: theme.textSize + 1
                        }
                    }
                }

                // The right side: what is selected, or the code.
                Rectangle {
                    Layout.preferredWidth: win.showCode ? Math.max(360, Math.min(620, win.width * 0.4)) : 268
                    Layout.fillHeight: true
                    color: theme.colors.lighter_background || theme.background

                    StackLayout {
                        anchors.fill: parent
                        currentIndex: win.showCode ? 1 : 0
                        Inspector {
                            id: inspector
                            onDone: win.home()
                            onShowLine: line => { win.showCode = true; code.showLine(line) }
                        }
                        CodePane {
                            id: code
                            onDone: win.home()
                        }
                    }
                }
            }

            // The transport and the timeline.
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 132
                color: theme.background
                Rectangle { width: parent.width; height: 1; color: Qt.alpha(theme.foreground, 0.12) }
                RowLayout {
                    anchors.fill: parent
                    anchors.topMargin: 1
                    spacing: 0
                    ColumnLayout {
                        Layout.preferredWidth: 104
                        Layout.maximumWidth: 104
                        Layout.leftMargin: 12
                        spacing: 6
                        ActionButton {
                            objectName: "play"
                            Layout.fillWidth: true
                            text: backend.playing ? qsTr("Pause") : qsTr("Play")
                            hint: qsTr("Space")
                            onClicked: { win.closeFilm(); backend.togglePlaying() }
                        }
                        ActionButton { Layout.fillWidth: true; leftPadding: 6; rightPadding: 6; text: qsTr("Add pause"); hint: "W"; onClicked: backend.addWait() }
                        Label {
                            Layout.fillWidth: true
                            horizontalAlignment: Text.AlignHCenter
                            text: qsTr("%1 of %2 s").arg(backend.time.toLocaleString(Qt.locale(translator.language), "f", 1))
                                                  .arg(backend.duration.toLocaleString(Qt.locale(translator.language), "f", 1))
                            font.pixelSize: theme.textSize
                            color: theme.secondary
                        }
                    }
                    TimelinePane {
                        objectName: "timeline"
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
        signal moved(point point, int modifiers)
        x: at.x - width / 2
        y: at.y - height / 2
        width: 11
        height: 11
        radius: round ? width / 2 : Math.min(2, theme.radius)
        color: theme.background
        border.width: 2
        border.color: theme.accent
        MouseArea {
            anchors.fill: parent
            anchors.margins: -5
            cursorShape: handle.shape
            preventStealing: true
            onPressed: { stage.forceActiveFocus(); backend.beginDrag() }
            onPositionChanged: mouse => handle.moved(mapToItem(stage, mouse.x, mouse.y), mouse.modifiers)
            onReleased: backend.endDrag()
            onCanceled: backend.endDrag()
        }
    }

    component Sheet: Popup {
        id: sheet
        default property alias content: inside.data
        property string heading: ""
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        padding: 24
        onClosed: win.home()
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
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
        Layout.preferredWidth: 420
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
        onOpened: answered = false
        onClosed: if (!answered) win.afterwards = null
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
            ActionButton { text: qsTr("Decide later"); onClicked: conflict.close() }
            ActionButton { text: qsTr("Keep mine"); onClicked: { backend.keepMine(); conflict.close() } }
            ActionButton { text: qsTr("Take the file's"); strong: true; onClicked: { backend.reload(); conflict.close() } }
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
                    Layout.preferredWidth: 220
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
        Words { Layout.preferredWidth: 600; text: backend.manim.error; font.family: "monospace" }
        ScrollView {
            visible: backend.manim.log !== ""
            Layout.preferredWidth: 600
            Layout.preferredHeight: 220
            clip: true
            TextArea {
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
        GridLayout {
            columns: 4
            columnSpacing: 20
            rowSpacing: 7
            Repeater {
                model: [
                    "1 – 9, 0", qsTr("Add a shape or axes"), "Space", qsTr("Play or pause"),
                    "T", qsTr("Add text"), "PgUp PgDn", qsTr("Step before or after"),
                    "M, G", qsTr("Add an equation or a graph"), "Home End", qsTr("Start or end"),
                    "Tab, Ctrl+A", qsTr("Select the next object, or all"), "W", qsTr("Add a pause"),
                    "← → ↑ ↓", qsTr("Move the object"), "[ ]", qsTr("Move the step"),
                    "+ −", qsTr("Resize"), "J", qsTr("Play with the one before"),
                    ", .", qsTr("Turn"), "R", qsTr("Preview with Manim"),
                    "A", qsTr("Animate changes"), "Ctrl+Shift+E", qsTr("Export"),
                    "Return", qsTr("Edit the text"), "Ctrl+N Ctrl+O", qsTr("New or open"),
                    "Delete", qsTr("Delete"), "Ctrl+S", qsTr("Save"),
                    "C, Ctrl+E", qsTr("Show or hide the code"), "Ctrl+Z", qsTr("Undo"),
                    "Escape", qsTr("Leave the code, or stop"), "Ctrl+Shift+Z", qsTr("Redo"),
                    "?, F1", qsTr("Show or hide the shortcuts"), "Q, Ctrl+Q", qsTr("Quit")
                ]
                delegate: Label {
                    required property string modelData
                    required property int index
                    text: modelData
                    font.pixelSize: theme.textSize + 1
                    font.bold: index % 2 === 0
                    color: index % 2 === 0 ? theme.accent : theme.foreground
                    horizontalAlignment: Text.AlignLeft
                }
            }
        }
    }
}
