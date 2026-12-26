import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// What is selected, an object or a step, and what can be changed about it.
Item {
    id: inspector
    readonly property var what: backend.properties
    readonly property string type: what.type || ""
    signal done()
    signal showLine(int line)

    readonly property var kinds: ({
        Circle: qsTr("Circle"), Dot: qsTr("Dot"), Ellipse: qsTr("Ellipse"), Square: qsTr("Square"),
        Rectangle: qsTr("Rectangle"), Triangle: qsTr("Triangle"), Star: qsTr("Star"), Line: qsTr("Line"),
        Arrow: qsTr("Arrow"), Text: qsTr("Text"), MathTypst: qsTr("Equation")
    })
    readonly property var names: ({
        radius: qsTr("Radius"), side_length: qsTr("Side"), width: qsTr("Width"), height: qsTr("Height"),
        n: qsTr("Points"), outer_radius: qsTr("Radius"), font_size: qsTr("Size"), fill_opacity: qsTr("Fill"),
        stroke_width: qsTr("Outline")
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
            Repeater {
                id: fields
                model: inspector.type === "object" ? inspector.what.fields : []
                delegate: Field {
                    required property var modelData
                    objectName: "field-" + modelData.key
                    Layout.fillWidth: true
                    label: modelData.text ? "" : inspector.names[modelData.key]
                    value: modelData.value
                    wide: modelData.text
                    editable: modelData.plain
                    commit: text => backend.setProperty(modelData.key, text)
                    onDone: inspector.done()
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
            GridLayout {
                visible: inspector.type === "object"
                Layout.topMargin: 6
                columns: 6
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
                        MouseArea { anchors.fill: parent; onClicked: backend.paint(modelData[0]) }
                    }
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
                visible: inspector.type !== "" && inspector.type !== "object"
                text: inspector.type === "wait" ? qsTr("Pause") : inspector.type === "code" ? qsTr("Code") : qsTr("Animation")
                font.pixelSize: theme.textSize + 4
                font.bold: true
            }
            Label {
                visible: inspector.type !== "" && inspector.type !== "object" && !inspector.what.understood
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: theme.secondary
                font.pixelSize: theme.textSize + 1
                text: qsTr("The canvas can't show all of this step. Preview it with Manim to see it.")
            }
            Field {
                visible: inspector.type === "play" || inspector.type === "wait"
                objectName: "stepDuration"
                Layout.fillWidth: true
                label: qsTr("Seconds")
                value: visible ? Number(inspector.what.duration.toFixed(2)).toString() : ""
                commit: text => {
                    const seconds = Number(text.replace(",", "."))
                    if (seconds > 0)
                        backend.setStepDuration(backend.selectedStep, seconds, false)
                }
                onDone: inspector.done()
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
                        visible: animation.modelData.kind !== "animate"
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
                        visible: animation.modelData.kind === "animate"
                        text: animation.modelData.what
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
            ActionButton {
                visible: inspector.type === "play"
                Layout.fillWidth: true
                text: qsTr("Play with the one before")
                hint: "J"
                onClicked: backend.joinPrevious()
            }
            ActionButton {
                visible: inspector.type !== ""
                Layout.fillWidth: true
                text: qsTr("Show in code")
                onClicked: inspector.showLine(inspector.what.line)
            }
            ActionButton {
                visible: inspector.type !== ""
                Layout.fillWidth: true
                text: qsTr("Delete")
                hint: "Delete"
                onClicked: backend.removeSelected()
            }
        }
    }
}
