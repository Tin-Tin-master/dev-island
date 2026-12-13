import QtQuick
import "../panel/full/package/contents/ui" as Island

Window {
    id: window
    required property var lyricsController
    property var spotifyController: null
    property var artworkController: null
    Binding {target:window.artworkController;property:"source";value:media.track.artUrl || "";when:window.artworkController!==null}
    Binding {target:window.artworkController;property:"active";value:pane.active;when:window.artworkController!==null}
    width: 1040; height: 700
    visible: true
    color: "#121212"
    property alias controllerObject: media
    property alias paneObject: pane
    QtObject {
        id: media
        property var players: [{service:"org.mpris.MediaPlayer2.spotify.fixture",name:"Spotify fixture"}]
        property string selected: "org.mpris.MediaPlayer2.spotify.fixture"
        property bool connected: true
        property string status: "Fixture connected"
        property real position: 0
        property real lastSeek: -1
        property var track: ({title:"Original test track",artist:"Fixture artist",album:"Fixture album",duration:60,volume:0.5,playing:false,canToggle:true,canNext:true,canPrevious:true,canSeek:true,hasVolume:true})
        signal changed()
        onTrackChanged: changed()
        function setActive(value) {}
        function refresh() {}
        function selectPlayer(service) {}
        function seek(seconds) {lastSeek=seconds;position=seconds;window.lyricsController.setPosition(seconds);}
        function seekBy(seconds) {seek(Math.max(0,Math.min(track.duration,position+seconds)));}
        function command(action) {if(action==="PlayPause")track=Object.assign({},track,{playing:!track.playing});}
        function setVolume(value) {track=Object.assign({},track,{volume:value});}
    }
    Island.MediaPane {id:pane;anchors.fill:parent;anchors.margins:10;controller:media;lyrics:window.lyricsController;spotify:window.spotifyController;artworkAccent:window.artworkController?window.artworkController.accent:"#356453";animationsEnabled:false}
}
