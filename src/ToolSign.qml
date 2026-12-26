import QtQuick
import QtQuick.Shapes

// What a tool adds or how objects line up, drawn in lines of one weight on a
// square of 16.
Item {
    id: sign
    property string kind: ""
    readonly property var drawn: ({
        Circle: "M 14 8 A 6 6 0 1 1 2 8 A 6 6 0 1 1 14 8 Z",
        Square: "M 2.5 2.5 H 13.5 V 13.5 H 2.5 Z",
        Rectangle: "M 1.5 4.5 H 14.5 V 11.5 H 1.5 Z",
        Triangle: "M 8 2.5 L 14.5 13.5 H 1.5 Z",
        Star: "M 8 1.5 L 9.9 5.9 L 14.7 6.3 L 11 9.5 L 12.1 14.2 L 8 11.7 L 3.9 14.2 L 5 9.5 L 1.3 6.3 L 6.1 5.9 Z",
        Line: "M 2.5 13.5 L 13.5 2.5",
        Arrow: "M 2.5 13.5 L 13.5 2.5 M 6.5 2.5 H 13.5 V 9.5",
        Dot: "M 10.5 8 A 2.5 2.5 0 1 1 5.5 8 A 2.5 2.5 0 1 1 10.5 8 Z",
        Axes: "M 3.5 1.5 V 12.5 H 14.5 M 1.5 3.5 L 3.5 1.5 L 5.5 3.5 M 12.5 10.5 L 14.5 12.5 L 12.5 14.5",
        NumberPlane: "M 5 1.5 V 14.5 M 11 1.5 V 14.5 M 1.5 5 H 14.5 M 1.5 11 H 14.5",
        plot: "M 1.5 8 C 3.5 1 5.8 1 8 8 S 12.5 15 14.5 8",
        Text: "M 3 5 V 3 H 13 V 5 M 8 3 V 13.5 M 6 13.5 H 10",
        MathTypst: "M 12.5 4.5 V 2.5 H 3.5 L 8.5 8 L 3.5 13.5 H 12.5 V 11.5",
        play: "M 4 2.5 L 13 8 L 4 13.5 Z",
        pause: "M 4 3 H 6 V 13 H 4 Z M 10 3 H 12 V 13 H 10 Z",
        wait: "M 2 2.5 V 13.5 M 6 2.5 V 13.5 M 8.5 8 H 14.5 M 11.5 5 V 11",
        left: "M 2 1.5 V 14.5 M 5.5 4.5 H 13.5 V 5.5 H 5.5 Z M 5.5 10.5 H 10 V 11.5 H 5.5 Z",
        center: "M 8 1.5 V 14.5 M 3 4.5 H 13 V 5.5 H 3 Z M 5.5 10.5 H 10.5 V 11.5 H 5.5 Z",
        right: "M 14 1.5 V 14.5 M 10.5 4.5 H 2.5 V 5.5 H 10.5 Z M 10.5 10.5 H 6 V 11.5 H 10.5 Z",
        top: "M 1.5 2 H 14.5 M 4.5 5.5 V 13.5 H 5.5 V 5.5 Z M 10.5 5.5 V 10 H 11.5 V 5.5 Z",
        middle: "M 1.5 8 H 14.5 M 4.5 3 V 13 H 5.5 V 3 Z M 10.5 5.5 V 10.5 H 11.5 V 5.5 Z",
        bottom: "M 1.5 14 H 14.5 M 4.5 10.5 V 2.5 H 5.5 V 10.5 Z M 10.5 10.5 V 6 H 11.5 V 10.5 Z",
        across: "M 2 1.5 V 14.5 M 14 1.5 V 14.5 M 7.5 4.5 H 8.5 V 11.5 H 7.5 Z",
        up: "M 1.5 2 H 14.5 M 1.5 14 H 14.5 M 4.5 7.5 V 8.5 H 11.5 V 7.5 Z"
    })
    implicitWidth: 16
    implicitHeight: 16
    Shape {
        width: 16
        height: 16
        anchors.centerIn: parent
        scale: Math.min(1, sign.height / 16)
        preferredRendererType: Shape.CurveRenderer
        ShapePath {
            strokeColor: theme.foreground
            strokeWidth: 1.5
            fillColor: sign.kind === "Dot" || sign.kind === sign.kind.toLowerCase() && sign.kind !== "plot" ? theme.foreground : "transparent"
            capStyle: ShapePath.FlatCap
            joinStyle: ShapePath.MiterJoin
            PathSvg { path: sign.drawn[sign.kind] || "" }
        }
    }
}
