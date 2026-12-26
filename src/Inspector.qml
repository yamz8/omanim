import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// What is selected, an object or a step, and what can be changed about it.
Item {
    id: inspector
    readonly property var what: backend.properties
    readonly property string type: what.type || ""
    // Under the canvas there is room for two of everything.
    readonly property bool wide: width > 440
    readonly property bool step: type === "play" || type === "wait" || type === "code"
    signal done()
    signal showLine(int line)

    readonly property var kinds: ({
        Circle: qsTr("Circle"), Dot: qsTr("Dot"), Ellipse: qsTr("Ellipse"), Square: qsTr("Square"),
        Rectangle: qsTr("Rectangle"), Triangle: qsTr("Triangle"), Star: qsTr("Star"), Line: qsTr("Line"),
        Arrow: qsTr("Arrow"), Axes: qsTr("Axes"), NumberPlane: qsTr("Number plane"), plot: qsTr("Graph"), Text: qsTr("Text"), MathTypst: qsTr("Equation")
    })
    readonly property var names: ({
        radius: qsTr("Radius"), side_length: qsTr("Side"), width: qsTr("Width"), height: qsTr("Height"),
        n: qsTr("Points"), outer_radius: qsTr("Radius"), font_size: qsTr("Size"), fill_opacity: qsTr("Fill"),
        stroke_width: qsTr("Outline"), x_range: qsTr("X range"), y_range: qsTr("Y range"), x_length: qsTr("Width"),
        y_length: qsTr("Height"), function: qsTr("Function of x"), angle: qsTr("Angle")
    })
    readonly property var effects: ["Create", "Write", "FadeIn", "GrowFromCenter", "SpinInFromNothing", "Indicate", "Rotate",
                                    "Uncreate", "Unwrite", "FadeOut", "ShrinkToCenter"]
    readonly property var swatches: [
        ["WHITE", "#FFFFFF"], ["GRAY", "#888888"], ["RED", "#FC6255"], ["ORANGE", "#FF862F"], ["YELLOW", "#F7D96F"], ["GREEN", "#83C167"],
        ["TEAL", "#5CD0B3"], ["BLUE", "#58C4DD"], ["DARK_BLUE", "#236B8E"], ["PURPLE", "#9A72AC"], ["PINK", "#D147BD"], ["BLACK", "#000000"]
    ]

    function editText() {
        for (let i = 0; i < fields.count; ++i)
            if (fields.itemAt(i) && fields.itemAt(i).modelData.text) {
                fields.itemAt(i).edit()
                return
            }
    }

    Flickable {
        anchors.fill: parent
        anchors.margins: 16
        contentHeight: column.implicitHeight
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar {
            parent: inspector
            height: inspector.height
            anchors.right: parent.right
            policy: column.implicitHeight > inspector.height - 32 ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
        }

        ColumnLayout {
            id: column
            width: parent.width
            spacing: 10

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

            // An object.
            RowLayout {
                visible: inspector.type === "object"
                Layout.fillWidth: true
                Label {
                    objectName: "kind"
                    text: inspector.kinds[inspector.what.kind] || ""
                    font.pixelSize: theme.textSize + 4
                    font.bold: true
                }
                Label {
                    Layout.fillWidth: true
                    text: inspector.what.name || ""
                    font.family: "monospace"
                    font.pixelSize: theme.textSize
                    color: theme.secondary
                    elide: Text.ElideRight
                }
            }
            GridLayout {
                visible: inspector.type === "object"
                Layout.fillWidth: true
                columns: inspector.wide ? 2 : 1
                columnSpacing: 28
                rowSpacing: 10
                Repeater {
                    id: fields
                    model: inspector.type === "object" ? inspector.what.fields : []
                    delegate: Field {
                        required property var modelData
                        objectName: "field-" + modelData.key
                        Layout.fillWidth: true
                        Layout.columnSpan: modelData.text && inspector.wide ? 2 : 1
                        spoken: inspector.names[modelData.key] || inspector.kinds[inspector.what.kind] || ""
                        label: modelData.text && modelData.key !== "function" ? "" : inspector.names[modelData.key]
                        value: modelData.value
                        wide: modelData.text
                        editable: modelData.plain
                        commit: text => backend.setProperty(modelData.key, text)
                        subject: inspector.what.name || ""
                        onDone: inspector.done()
                    }
                }
                // Where its middle is, in the frame's units.
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 16
                    Repeater {
                        model: ["x", "y"]
                        delegate: Field {
                            required property string modelData
                            objectName: "field-" + modelData
                            Layout.fillWidth: true
                            room: 72
                            label: modelData.toUpperCase()
                            value: inspector.type === "object" ? Number(inspector.what[modelData].toFixed(2)).toString() : ""
                            commit: text => backend.setProperty(modelData, text)
                            subject: inspector.what.name || ""
                            onDone: inspector.done()
                        }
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
            GridLayout {
                visible: inspector.type === "several"
                // Left is on the left on the canvas, whichever way one reads.
                LayoutMirroring.enabled: false
                Layout.fillWidth: true
                columns: 3
                rowSpacing: 6
                columnSpacing: 6
                Repeater {
                    model: [["left", qsTr("Left", "align")], ["center", qsTr("Center", "align")], ["right", qsTr("Right", "align")],
                            ["top", qsTr("Top", "align")], ["middle", qsTr("Middle", "align")], ["bottom", qsTr("Bottom", "align")]]
                    delegate: ActionButton {
                        required property var modelData
                        objectName: "align-" + modelData[0]
                        Layout.fillWidth: true
                        Layout.preferredWidth: 1
                        leftPadding: 4
                        rightPadding: 4
                        text: modelData[1]
                        onClicked: backend.align(modelData[0])
                    }
                }
            }
            GridLayout {
                visible: inspector.type === "several"
                Layout.fillWidth: true
                columns: inspector.wide ? 2 : 1
                rowSpacing: 10
                columnSpacing: 10
                ActionButton { enabled: (inspector.what.count || 0) > 2; Layout.fillWidth: true; Layout.preferredWidth: 1; text: qsTr("Space evenly across"); onClicked: backend.spread(true) }
                ActionButton { enabled: (inspector.what.count || 0) > 2; Layout.fillWidth: true; Layout.preferredWidth: 1; text: qsTr("Space evenly up"); onClicked: backend.spread(false) }
            }
            GridLayout {
                visible: inspector.type === "object" || inspector.type === "several"
                Layout.topMargin: 6
                columns: inspector.wide ? 12 : 6
                rowSpacing: 8
                columnSpacing: 8
                Repeater {
                    model: inspector.swatches
                    delegate: Rectangle {
                        required property var modelData
                        readonly property bool current: inspector.type === "object" && Qt.colorEqual(inspector.what.color, modelData[1])
                        objectName: "color-" + modelData[0]
                        implicitWidth: 32
                        implicitHeight: 32
                        radius: Math.min(4, theme.radius)
                        color: modelData[1]
                        border.width: current ? 3 : 1
                        border.color: current ? theme.accent : Qt.alpha(theme.foreground, 0.25)
                        Accessible.role: Accessible.Button
                        Accessible.name: modelData[0]
                        Accessible.onPressAction: backend.paint(modelData[0])
                        MouseArea { anchors.fill: parent; onClicked: backend.paint(modelData[0]) }
                    }
                }
            }
            // Movement.
            GridLayout {
                visible: (inspector.what.rider || "") !== "" || (inspector.what.attaches || "") !== "" || (inspector.what.attached || "") !== "" || !!inspector.what.tie || !!inspector.what.turns || (inspector.what.correcting || inspector.what.anew) === true
                Layout.fillWidth: true
                columns: inspector.wide ? 2 : 1
                rowSpacing: 10
                columnSpacing: 10
                ActionButton {
                    objectName: "follow"
                    visible: (inspector.what.rider || "") !== ""
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    text: qsTr("Move %1 along %2").arg(inspector.what.rider || "").arg(inspector.what.path || "")
                    hint: "F"
                    onClicked: backend.follow()
                }
                ActionButton {
                    objectName: "attach"
                    visible: (inspector.what.attaches || "") !== ""
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    text: qsTr("Attach %1 to %2").arg(inspector.what.attaches || "").arg(inspector.what.to || "")
                    hint: qsTr("From here on it stays beside it, wherever that goes (L)")
                    onClicked: backend.attach()
                }
                ActionButton {
                    objectName: "tie"
                    readonly property string tie: inspector.what.tie || ""
                    readonly property var to: inspector.what.ties || []
                    visible: tie !== ""
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    text: tie === "" ? "" : tie === "touch" ? qsTr("Keep %1 touching %2").arg(inspector.what.tied).arg(to[0])
                        : tie === "step" ? qsTr("Keep %1 in step with %2").arg(inspector.what.tied).arg(to[0])
                        : qsTr("Keep %1 between %2 and %3").arg(inspector.what.tied).arg(to[0]).arg(to[1])
                    hint: "K"
                    onClicked: backend.tie()
                }
                ActionButton {
                    objectName: "turnInto"
                    visible: !!inspector.what.turns
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    text: qsTr("Turn %1 into %2").arg(inspector.what.turns || "").arg(inspector.what.into || "")
                    hint: "I"
                    onClicked: backend.turnInto()
                }
                ActionButton {
                    objectName: "detach"
                    visible: (inspector.what.attached || "") !== ""
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    text: qsTr("Detach from %1").arg(inspector.what.attached || "")
                    hint: "L"
                    onClicked: backend.detach()
                }
                ActionButton {
                    objectName: "anew"
                    visible: (inspector.what.correcting || inspector.what.anew) === true
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    checked: inspector.what.anew === true
                    text: checked ? qsTr("Now move it") : qsTr("Start another move")
                    hint: qsTr("Until then, dragging corrects the move that ends here (N)")
                    onClicked: backend.startMove()
                }
            }
            ActionButton {
                visible: inspector.type === "object" && !inspector.what.shown
                Layout.fillWidth: true
                text: qsTr("Bring in here")
                hint: qsTr("It isn't on screen at the playhead")
                onClicked: backend.bringIn(inspector.what.name)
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
                text: qsTr("The canvas can't show all of this step. Preview it with Manim to see it.")
            }
            Field {
                visible: inspector.type === "play" || inspector.type === "wait"
                objectName: "stepDuration"
                subject: backend.selectedStep
                Layout.fillWidth: true
                label: qsTr("Seconds")
                value: visible ? Number(inspector.what.duration.toFixed(2)).toString() : ""
                commit: text => {
                    const seconds = backend.typed(text)
                    if (!(seconds > 0))
                        return false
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
                        onClicked: backend.setStepPace(backend.selectedStep, modelData[0])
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
                    ComboBox {
                        visible: animation.modelData.kind !== "animate" && !animation.modelData.along
                        Layout.fillWidth: true
                        implicitHeight: 40
                        focusPolicy: Qt.NoFocus
                        Material.roundedScale: theme.radius
                        // Manim's own names, which the code shows too.
                        model: inspector.effects.includes(animation.modelData.kind) ? inspector.effects : [animation.modelData.kind].concat(inspector.effects)
                        currentIndex: Math.max(0, model.indexOf(animation.modelData.kind))
                        onActivated: at => backend.setStepAnimation(backend.selectedStep, animation.index, model[at])
                    }
                    Label {
                        visible: animation.modelData.kind === "animate" || animation.modelData.along !== ""
                        text: animation.modelData.what + (animation.modelData.along ? " " + animation.modelData.along : "")
                        font.family: "monospace"
                        font.pixelSize: theme.textSize + 1
                    }
                }
            }
            RowLayout {
                visible: inspector.type === "play" || inspector.type === "wait"
                Layout.fillWidth: true
                ActionButton { Layout.fillWidth: true; Layout.preferredWidth: 1; text: qsTr("Earlier"); hint: "["; onClicked: backend.moveStep(-1) }
                ActionButton { Layout.fillWidth: true; Layout.preferredWidth: 1; text: qsTr("Later"); hint: "]"; onClicked: backend.moveStep(1) }
            }
            GridLayout {
                visible: inspector.type !== ""
                Layout.fillWidth: true
                columns: inspector.wide ? 3 : 1
                rowSpacing: 10
                columnSpacing: 10
                ActionButton {
                    visible: inspector.type === "play"
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    text: qsTr("Play with the one before")
                    hint: "J"
                    onClicked: backend.joinPrevious()
                }
                ActionButton {
                    visible: inspector.type === "several" || (inspector.type === "object" && !!inspector.what.shown)
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    text: qsTr("Fade out here")
                    hint: "X"
                    onClicked: backend.takeAway()
                }
                ActionButton {
                    visible: inspector.type === "object" || inspector.type === "several"
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    text: qsTr("Duplicate")
                    hint: "Ctrl+D"
                    onClicked: backend.duplicate()
                }
                ActionButton {
                    visible: inspector.type !== "several"
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    text: qsTr("Show in code")
                    onClicked: inspector.showLine(inspector.what.line)
                }
                ActionButton {
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    text: qsTr("Delete")
                    hint: "Delete"
                    onClicked: backend.removeSelected()
                }
            }
        }
    }
}
