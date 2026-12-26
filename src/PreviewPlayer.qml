import QtQuick
import QtMultimedia

// The film Manim made, over the canvas. In a file of its own, loaded with the
// first film: Qt Multimedia takes seconds to start on some graphics cards.
Item {
    property url film
    readonly property bool playing: player.playbackState === MediaPlayer.PlayingState
    function toggle() { playing ? player.pause() : player.play() }
    function start(path) {
        // The same path again holds a new film.
        player.stop()
        player.source = ""
        player.source = path
        player.play()
    }
    function stop() { player.stop(); player.source = "" }

    MediaPlayer {
        id: player
        loops: MediaPlayer.Infinite
        videoOutput: output
    }
    VideoOutput { id: output; anchors.fill: parent }
}
