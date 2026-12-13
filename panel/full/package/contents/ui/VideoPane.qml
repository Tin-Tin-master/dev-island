import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic as Controls
import QtMultimedia

Controls.Control {
    id: pane
    required property var backend
    readonly property bool popupOpen: picker.visible
    signal activationRequested()
    background: null
    MediaPlayer {
        id: player
        videoOutput: picture
        audioOutput: AudioOutput {}
        onMediaStatusChanged: if (mediaStatus === MediaPlayer.LoadedMedia) play()
    }
    IslandFilePicker {
        id: picker
        title: "Open video"
        colorSet: pane.palette
        nameFilters: ["*.mp4", "*.mkv", "*.webm", "*.mov", "*.avi", "*.m4v"]
        onActivationRequested: pane.activationRequested()
        onChosen: files => { if (files.length) player.source = pane.backend.localFileUrl(files[0]) }
    }
    contentItem: ColumnLayout {
        RowLayout {
            Controls.Label { text: "Video"; Layout.fillWidth: true }
            IslandButton { text: "Open video…"; onClicked: picker.open() }
            IslandButton {
                enabled: !!player.source.toString()
                text: player.playbackState === MediaPlayer.PlayingState ? "Pause" : "Play"
                onClicked: player.playbackState === MediaPlayer.PlayingState ? player.pause() : player.play()
            }
        }
        VideoOutput {
            id: picture
            Layout.fillWidth: true
            Layout.fillHeight: true
            fillMode: VideoOutput.PreserveAspectFit
        }
        Controls.Label { Layout.fillWidth: true; visible: !!text; text: player.errorString; wrapMode: Text.Wrap }
    }
}
