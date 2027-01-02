import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// What is selected, an object or a step, and what can be changed about it.
Item {
    id: inspector
    readonly property var what: backend.properties
    readonly property string type: what.type || ""
    // Under the canvas there is room for two of everything.
    readonly property bool wide: width > 440
    readonly property bool step: type === "play" || type === "wait" || type === "code"
    // Every value ends at the panel's edge and is as wide as the one of Y, which
    // has half of the panel, less its letter.
    readonly property int room: wide ? 84 : Math.max(84, Math.floor((width - 32 - 16) / 2) - 26)
    signal done()
    signal showLine(int line)
    signal showKeys()

    readonly property var kinds: ({
        Circle: qsTr("Circle"), Dot: qsTr("Dot"), Ellipse: qsTr("Ellipse"), Square: qsTr("Square"),
        Rectangle: qsTr("Rectangle"), Triangle: qsTr("Triangle"), Star: qsTr("Star"), Line: qsTr("Line"),
        Polygon: qsTr("Polygon"), Arc: qsTr("Arc"), Vector: qsTr("Vector"),
        Arrow: qsTr("Arrow"), Axes: qsTr("Axes"), NumberPlane: qsTr("Number plane"), plot: qsTr("Graph"), Text: qsTr("Text"), MathTypst: qsTr("Equation")
    })
    readonly property var names: ({
        radius: qsTr("Radius"), side_length: qsTr("Side"), width: qsTr("Width"), height: qsTr("Height"),
        n: qsTr("Points"), outer_radius: qsTr("Radius"), font_size: qsTr("Size"), fill_opacity: qsTr("Fill"),
        stroke_width: qsTr("Outline"), x_range: qsTr("X range"), y_range: qsTr("Y range"), x_length: qsTr("Width"),
        y_length: qsTr("Height"), function: qsTr("Function of x"), angle: qsTr("Angle"), start_angle: qsTr("Start")
    })
    readonly property var effects: ["Create", "Write", "FadeIn", "GrowFromCenter", "SpinInFromNothing", "Indicate", "Rotate",
                                    "Uncreate", "Unwrite", "FadeOut", "ShrinkToCenter"]
    readonly property var swatches: [
        ["WHITE", "#FFFFFF"], ["GRAY", "#888888"], ["RED", "#FC6255"], ["ORANGE", "#FF862F"], ["YELLOW", "#F7D96F"], ["GREEN", "#83C167"],
        ["TEAL", "#5CD0B3"], ["BLUE", "#58C4DD"], ["DARK_BLUE", "#236B8E"], ["PURPLE", "#9A72AC"], ["PINK", "#D147BD"], ["BLACK", "#000000"]
    ]

    // What is typed in a field counts from here on, and one goes on typing in
    // it, though the change may have made it anew.
    function settle() {
        const all = () => [...Array(fields.count).keys()].map(i => fields.itemAt(i))
            .concat([places.itemAt(0), places.itemAt(1), seconds]).filter(each => each !== null)
        const field = all().find(each => each.typing)
        if (!field)
            return true
        const name = field.objectName, cursor = field.cursor
        if (!field.take())
            return false
        const same = all().find(each => each.objectName === name)
        if (same && !same.typing)
            same.goOn(cursor)
        return true
    }
    // What was being typed counts first, and the keys are for the canvas.
    function act(action) {
        done()
        action()
    }
    function editText() {
        for (let i = 0; i < fields.count; ++i)
            if (fields.itemAt(i) && fields.itemAt(i).modelData.text) {
                fields.itemAt(i).edit()
                return
            }
    }

    Flickable {
        anchors.fill: parent
        anchors.topMargin: 12
        anchors.leftMargin: 8
        anchors.rightMargin: 8
        contentHeight: column.implicitHeight + 12
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: Bar {
            parent: inspector
            height: inspector.height
            anchors.right: parent.right
            policy: column.implicitHeight > inspector.height - 24 ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
        }

        ColumnLayout {
            id: column
            // The lines to press reach out to both sides, so that their words
            // stand under the others.
            x: 8
            width: parent.width - 16
            spacing: 8

            // Nothing selected: how to begin.
            Label {
                visible: inspector.type === ""
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                lineHeight: 1.3
                font.pixelSize: theme.textSize + 1
                color: theme.secondary
                text: qsTr("Pick a shape on the left, or press its key, to add it at the playhead.\n\nDrag it to place it. With Animate on, dragging makes it move there instead.")
            }
            Rows {
                visible: inspector.type === ""
                ActionRow { Layout.fillWidth: true; text: qsTr("Shortcuts"); key: "?"; onClicked: inspector.showKeys() }
            }

            // An object.
            RowLayout {
                visible: inspector.type === "object"
                Layout.fillWidth: true
                Label {
                    objectName: "kind"
                    Layout.alignment: Qt.AlignBaseline
                    text: inspector.kinds[inspector.what.kind] || ""
                    font.pixelSize: theme.textSize + 4
                    font.bold: true
                }
                Label {
                    Layout.fillWidth: true
                    Layout.alignment: Qt.AlignBaseline
                    text: inspector.what.name || ""
                    font.family: "monospace"
                    font.pixelSize: theme.textSize
                    color: theme.secondary
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignLeft
                }
            }
            GridLayout {
                id: grid
                visible: inspector.type === "object"
                Layout.fillWidth: true
                // Under the canvas a value stands by its name, several in a row.
                columns: inspector.wide ? Math.max(2, 2 * Math.floor(inspector.width / (400 * theme.textSize / 12))) : 2
                uniformCellWidths: true
                columnSpacing: inspector.wide ? 24 : 16
                rowSpacing: 6
                Repeater {
                    id: fields
                    model: inspector.type === "object" ? inspector.what.fields : []
                    delegate: Field {
                        required property var modelData
                        objectName: "field-" + modelData.key
                        Layout.fillWidth: true
                        Layout.preferredWidth: 1
                        readonly property bool range: modelData.key === "x_range" || modelData.key === "y_range"
                        Layout.columnSpan: !inspector.wide || modelData.text ? grid.columns : range ? 2 : 1
                        // From, to and step.
                        room: range ? Math.min(inspector.width * 0.6, Math.max(136 * theme.textSize / 12, inspector.room + 26)) : inspector.room
                        spoken: inspector.names[modelData.key] || inspector.kinds[inspector.what.kind] || ""
                        label: modelData.text && modelData.key !== "function" ? "" : inspector.names[modelData.key]
                        value: modelData.value
                        wide: modelData.text
                        editable: modelData.plain
                        commit: text => backend.setProperty(modelData.key, text)
                        onTyped: text => backend.draft(modelData.key, text)
                        onQuitted: backend.endDraft()
                        subject: inspector.what.name || ""
                        onDone: inspector.done()
                    }
                }
                // Where its middle is, in the frame's units.
                Repeater {
                    id: places
                    model: ["x", "y"]
                    delegate: Field {
                        required property string modelData
                        objectName: "field-" + modelData
                        Layout.fillWidth: true
                        Layout.preferredWidth: 1
                        room: inspector.room
                        label: modelData.toUpperCase()
                        value: inspector.type === "object" ? Number(inspector.what[modelData].toFixed(2)).toString() : ""
                        commit: text => backend.setProperty(modelData, text)
                        subject: inspector.what.name || ""
                        onDone: inspector.done()
                    }
                }
            }
            Label {
                visible: (inspector.what.error || "") !== ""
                Layout.fillWidth: true
                text: inspector.what.error || ""
                wrapMode: Text.Wrap
                color: theme.colors.red
                font.pixelSize: theme.textSize
            }
            // Several objects.
            Label {
                visible: inspector.type === "several"
                text: qsTr("%Ln objects", "", inspector.what.count || 0)
                font.pixelSize: theme.textSize + 4
                font.bold: true
            }
            // How they line up, and even gaps between three or more.
            Rectangle {
                visible: inspector.type === "several"
                Layout.fillWidth: !inspector.wide
                implicitWidth: 36 * lines.count
                implicitHeight: 32
                radius: theme.radius
                color: Qt.alpha(theme.foreground, 0.05)
                Row {
                    // Left is on the left on the canvas, whichever way one reads.
                    LayoutMirroring.enabled: false
                    anchors.fill: parent
                    Repeater {
                        id: lines
                        model: [["left", qsTr("Left", "align")], ["center", qsTr("Center", "align")], ["right", qsTr("Right", "align")],
                                ["top", qsTr("Top", "align")], ["middle", qsTr("Middle", "align")], ["bottom", qsTr("Bottom", "align")]]
                            .concat((inspector.what.count || 0) > 2 ? [["across", qsTr("Space evenly across")], ["up", qsTr("Space evenly up")]] : [])
                        delegate: ActionButton {
                            id: line
                            required property var modelData
                            objectName: "align-" + modelData[0]
                            width: parent ? parent.width / lines.count : 0
                            height: 32
                            padding: 0
                            plain: true
                            text: modelData[1]
                            hint: text
                            contentItem: Item { ToolSign { anchors.centerIn: parent; kind: line.modelData[0] } }
                            onClicked: modelData[0] === "across" || modelData[0] === "up" ? backend.spread(modelData[0] === "across") : backend.align(modelData[0])
                        }
                    }
                }
            }
            GridLayout {
                visible: inspector.type === "object" || inspector.type === "several"
                Layout.fillWidth: !inspector.wide
                Layout.topMargin: 8
                columns: inspector.wide ? 12 : 6
                rowSpacing: 6
                columnSpacing: 6
                Repeater {
                    model: inspector.swatches
                    delegate: Rectangle {
                        id: swatch
                        required property var modelData
                        readonly property bool current: inspector.type === "object" && Qt.colorEqual(inspector.what.color, modelData[1])
                        objectName: "color-" + modelData[0]
                        // To the edge of the panel, as the fields above.
                        Layout.fillWidth: !inspector.wide
                        implicitWidth: 24
                        implicitHeight: 24
                        radius: Math.min(4, theme.radius)
                        color: "transparent"
                        border.width: current ? 2 : 0
                        border.color: theme.foreground
                        Accessible.role: Accessible.Button
                        Accessible.name: modelData[0]
                        Accessible.onPressAction: backend.paint(modelData[0])
                        // The one it has stands in a ring, clear of the color.
                        Rectangle {
                            anchors.fill: parent
                            anchors.margins: swatch.current ? 4 : 0
                            radius: Math.min(4, theme.radius)
                            color: swatch.modelData[1]
                            border.width: over.containsMouse && !swatch.current ? 2 : 1
                            border.color: Qt.alpha(theme.foreground, over.containsMouse && !swatch.current ? 0.8 : 0.25)
                        }
                        MouseArea { id: over; anchors.fill: parent; hoverEnabled: true; onClicked: inspector.act(() => backend.paint(swatch.modelData[0])) }
                    }
                }
            }
            // Movement.
            Rows {
                visible: (inspector.what.rider || "") !== "" || (inspector.what.attaches || "") !== "" || (inspector.what.attached || "") !== "" || !!inspector.what.tie || !!inspector.what.turns || (inspector.what.correcting || inspector.what.anew) === true
                ActionRow {
                    objectName: "follow"
                    visible: (inspector.what.rider || "") !== ""
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    text: qsTr("Move %1 along %2").arg(inspector.what.rider || "").arg(inspector.what.path || "")
                    key: "F"
                    onClicked: inspector.act(() => backend.follow())
                }
                ActionRow {
                    objectName: "attach"
                    visible: (inspector.what.attaches || "") !== ""
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    text: qsTr("Attach %1 to %2").arg(inspector.what.attaches || "").arg(inspector.what.to || "")
                    key: "L"
                    hint: qsTr("From here on it stays beside it, wherever that goes (L)")
                    onClicked: inspector.act(() => backend.attach())
                }
                ActionRow {
                    objectName: "tie"
                    readonly property string tie: inspector.what.tie || ""
                    readonly property var to: inspector.what.ties || []
                    visible: tie !== ""
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    text: tie === "" ? "" : tie === "touch" ? qsTr("Keep %1 touching %2").arg(inspector.what.tied).arg(to[0])
                        : tie === "step" ? qsTr("Keep %1 in step with %2").arg(inspector.what.tied).arg(to[0])
                        : qsTr("Keep %1 between %2 and %3").arg(inspector.what.tied).arg(to[0]).arg(to[1])
                    key: "K"
                    onClicked: inspector.act(() => backend.tie())
                }
                ActionRow {
                    objectName: "turnInto"
                    visible: !!inspector.what.turns
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    text: qsTr("Turn %1 into %2").arg(inspector.what.turns || "").arg(inspector.what.into || "")
                    key: "I"
                    onClicked: inspector.act(() => backend.turnInto())
                }
                ActionRow {
                    objectName: "detach"
                    visible: (inspector.what.attached || "") !== ""
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    text: qsTr("Detach from %1").arg(inspector.what.attached || "")
                    key: "L"
                    onClicked: inspector.act(() => backend.detach())
                }
                ActionRow {
                    objectName: "anew"
                    visible: (inspector.what.correcting || inspector.what.anew) === true
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    checked: inspector.what.anew === true
                    text: checked ? qsTr("Now move it") : qsTr("Start another move")
                    key: "N"
                    hint: qsTr("Until then, dragging corrects the move that ends here (N)")
                    onClicked: inspector.act(() => backend.startMove())
                }
            }
            Rows {
                visible: inspector.type === "object" && !inspector.what.shown
                ActionRow {
                    Layout.fillWidth: true
                    text: qsTr("Bring in here")
                    hint: qsTr("It isn't on screen at the playhead")
                    onClicked: inspector.act(() => backend.bringIn(inspector.what.name))
                }
            }

            // A step.
            Label {
                visible: inspector.step
                text: inspector.type === "wait" ? qsTr("Pause") : inspector.type === "code" ? qsTr("Code") : qsTr("Animation")
                font.pixelSize: theme.textSize + 4
                font.bold: true
            }
            Label {
                visible: inspector.step && !inspector.what.understood
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: theme.secondary
                font.pixelSize: theme.textSize + 1
                // The reason comes as the command line says it, after a dash; here it is a sentence of its own.
                readonly property string why: inspector.what.why || ""
                text: why !== "" && !why.startsWith("the canvas can't")
                    ? qsTr("The canvas can't show all of this step. Preview it with Manim to see it.") + "\n" + why.charAt(0).toUpperCase() + why.slice(1) + "."
                    : qsTr("The canvas can't show all of this step. Preview it with Manim to see it.")
            }
            Field {
                id: seconds
                visible: inspector.type === "play" || inspector.type === "wait"
                objectName: "stepDuration"
                subject: backend.selectedStep
                Layout.fillWidth: true
                room: inspector.room
                label: qsTr("Seconds")
                value: visible ? Number(inspector.what.duration.toFixed(2)).toString() : ""
                commit: text => {
                    const seconds = backend.typed(text)
                    if (!(seconds > 0)) {
                        backend.said(qsTr("%1 isn't a duration").arg(text))
                        return false
                    }
                    backend.setStepDuration(backend.selectedStep, seconds, false)
                }
                onDone: inspector.done()
            }
            // How the movement goes.
            RowLayout {
                visible: inspector.type === "play" && (inspector.what.pace || "") !== ""
                Layout.fillWidth: true
                spacing: 6
                Repeater {
                    model: [["smooth", qsTr("Smooth", "pace")], ["linear", qsTr("Even", "pace")], ["there_and_back", qsTr("And back", "pace")]]
                    delegate: ActionButton {
                        required property var modelData
                        objectName: "pace-" + modelData[0]
                        visible: modelData[0] !== "there_and_back" || !!inspector.what.returns
                        Layout.fillWidth: true
                        Layout.preferredWidth: 1
                        leftPadding: 4
                        rightPadding: 4
                        text: modelData[1]
                        hint: "rate_func=" + modelData[0]
                        checked: inspector.what.pace === modelData[0]
                        onClicked: inspector.act(() => backend.setStepPace(backend.selectedStep, modelData[0]))
                    }
                }
            }
            Repeater {
                model: inspector.type === "play" ? inspector.what.animations : []
                delegate: ColumnLayout {
                    id: animation
                    required property var modelData
                    required property int index
                    Layout.fillWidth: true
                    spacing: 4
                    Label {
                        text: animation.modelData.target
                        font.family: "monospace"
                        font.pixelSize: theme.textSize
                        color: theme.secondary
                    }
                    Choice {
                        objectName: "effect"
                        Accessible.name: qsTr("Animation")
                        onDone: inspector.done()
                        visible: animation.modelData.kind !== "animate" && !animation.modelData.along
                        Layout.fillWidth: true
                        // Manim's own names, which the code shows too.
                        model: inspector.effects.includes(animation.modelData.kind) ? inspector.effects : [animation.modelData.kind].concat(inspector.effects)
                        currentIndex: Math.max(0, model.indexOf(animation.modelData.kind))
                        onActivated: at => {
                            // The change makes the list anew, without this one.
                            const step = backend.selectedStep, which = animation.index, effect = model[at]
                            inspector.done()
                            backend.setStepAnimation(step, which, effect)
                        }
                    }
                    Label {
                        visible: animation.modelData.kind === "animate" || animation.modelData.along !== ""
                        text: animation.modelData.what + (animation.modelData.along ? " " + animation.modelData.along : "")
                        font.family: "monospace"
                        font.pixelSize: theme.textSize + 1
                    }
                }
            }
            Rows {
                visible: inspector.type !== ""
                ActionRow { visible: inspector.type === "play" || inspector.type === "wait"; Layout.fillWidth: true; Layout.preferredWidth: 1; text: qsTr("Earlier"); key: "["; onClicked: inspector.act(() => backend.moveStep(-1)) }
                ActionRow { visible: inspector.type === "play" || inspector.type === "wait"; Layout.fillWidth: true; Layout.preferredWidth: 1; text: qsTr("Later"); key: "]"; onClicked: inspector.act(() => backend.moveStep(1)) }
                ActionRow {
                    visible: inspector.type === "play"
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    text: qsTr("Play with the one before")
                    key: "J"
                    onClicked: inspector.act(() => backend.joinPrevious())
                }
                ActionRow {
                    visible: inspector.type === "several" || (inspector.type === "object" && !!inspector.what.shown)
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    text: qsTr("Fade out here")
                    key: "X"
                    onClicked: inspector.act(() => backend.takeAway())
                }
                ActionRow {
                    visible: inspector.type === "object" || inspector.type === "several"
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    text: qsTr("Duplicate")
                    key: "Ctrl+D"
                    onClicked: inspector.act(() => backend.duplicate())
                }
                ActionRow {
                    visible: inspector.type !== "several"
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    text: qsTr("Show in code")
                    onClicked: inspector.showLine(inspector.what.line)
                }
                ActionRow {
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    text: qsTr("Delete")
                    key: "Delete"
                    onClicked: inspector.act(() => backend.removeSelected())
                }
            }
        }
    }

    // Things to do, one under the other, or two in a row where there is room.
    component Rows: GridLayout {
        Layout.fillWidth: true
        Layout.topMargin: 8
        Layout.leftMargin: -8
        Layout.rightMargin: -8
        columns: Math.max(1, Math.floor(inspector.width / (260 * theme.textSize / 12)))
        rowSpacing: 0
        columnSpacing: 8
    }
}
