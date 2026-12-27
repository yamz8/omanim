import QtQuick
import QtMultimedia

// The film Manim made, over the canvas. In a file of its own, loaded with the
// first film: Qt Multimedia takes seconds to start on some graphics cards.
Item {
    property url film
    // Seconds in.
    readonly property real time: player.position / 1000
    readonly property bool playing: player.playbackState === MediaPlayer.PlayingState
    function toggle() { playing ? player.pause() : player.play() }
    function pause() { player.pause() }
    // A preview has 15 frames a second. Past where the last one begins there
    // is none to show, and the one before the seek would stay.
    function seek(seconds) { player.position = Math.max(0, Math.min(player.duration - 100, seconds * 1000)) }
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
