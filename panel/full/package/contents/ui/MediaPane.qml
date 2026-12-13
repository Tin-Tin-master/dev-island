import QtQuick
import QtQuick.Window
import QtQuick.Layouts
import QtQuick.Controls.Basic as QQC2

QQC2.Control {
    id: pane
    implicitWidth: 880
    required property var controller
    required property var lyrics
    property var spotify: null
    property var assistantController:null
    property var sessionActions:null
    property var resourceSettings: ({})
    property string requestedService:""
    property string loadedService:""
    readonly property var sourceChoices:[{name:"Player & lyrics",id:""},{name:"Spotify",id:"spotify-web"},{name:"YouTube Music",id:"youtube-music"},{name:"SoundCloud",id:"soundcloud"},{name:"Bandcamp",id:"bandcamp"}]
    readonly property bool webFocused:servicePage.visible && servicePage.item?servicePage.item.focused:false
    signal serviceSelected(string key)
    property bool browsing: false
    property bool webSupported: false
    signal webRequested()
    signal activationRequested()
    property bool animationsEnabled: true
    property bool pageActive: true
    property color accentColor: "#1ed760"
    property color artworkAccent: "#356453"
    property color tone: artworkAccent
    readonly property color lyricsSurface: Qt.tint("#141619",Qt.rgba(tone.r,tone.g,tone.b,0.42))
    Behavior on tone { enabled: pane.animationsEnabled; ColorAnimation { duration: 600; easing.type: Easing.InOutSine } }
    readonly property bool active: pageActive && visible && (!Window.window || Window.window.visible)
    readonly property var track: controller.track
    readonly property real position: controller.position
    readonly property bool meterActive: active && !browsing && !requestedService && animationsEnabled
        && controller.selected === "local" && !!track.playing
    onMeterActiveChanged: if (controller && controller.setMeterActive) controller.setMeterActive(meterActive)
    readonly property bool wide: width>=620
    readonly property bool popupOpen: sourceChoice.popup.visible || rateChoice.popup.visible || audioPicker.visible || queuePopup.visible || (servicePage.item?servicePage.item.popupOpen:false) || playerChoice.popup.visible || (!browsing && words.popupOpen) || (catalogue.item ? catalogue.item.popupOpen : false)
    readonly property bool interacting: active && ((servicePage.visible && servicePage.item ? servicePage.item.interacting : false) || seek.pressed || volume.pressed || (!requestedService && !browsing && words.interacting) || (!requestedService && catalogue.item ? catalogue.item.interacting : false))
    function time(value) { const n=Math.max(0,Math.floor(value || 0));return Math.floor(n/60)+":"+String(n%60).padStart(2,"0"); }
    onActiveChanged: {controller.setActive(active);lyrics.setActive(active && !browsing && !requestedService);}
    onBrowsingChanged: lyrics.setActive(active && !browsing && !requestedService)
    onRequestedServiceChanged:{if(lyrics)lyrics.setActive(active && !browsing && !requestedService);if(requestedService && controller.pauseForService)controller.pauseForService();if(servicePage)servicePage.preparePage();}
    Component.onCompleted: {lyrics.enableAutomaticLookup();controller.setActive(active);lyrics.setActive(active && !browsing && !requestedService);}
    Component.onDestruction: {if (controller.setMeterActive) controller.setMeterActive(false); controller.setActive(false);lyrics.setActive(false);}
    padding: 14
    palette.text: "#f5f5f5"
    palette.buttonText: "#eeeeee"
    palette.button: "#2a2a2a"
    palette.base: "#252525"
    palette.highlight: "#1ed760"
    palette.placeholderText: "#b3b3b3"
    background: Rectangle {
        radius: 16
        gradient: Gradient {
            GradientStop { position: 0; color: Qt.tint("#121315",Qt.rgba(pane.tone.r,pane.tone.g,pane.tone.b,0.28)) }
            GradientStop { position: 1; color: "#111214" }
        }
    }
    component TrackSkipButton: IslandToolButton {
        id: skip
        property bool next: false
        implicitWidth: 40; implicitHeight: 40
        onEnabledChanged: symbol.requestPaint()
        onHoveredChanged: symbol.requestPaint()
        contentItem: Canvas {
            id: symbol
            implicitWidth: 22; implicitHeight: 22
            onPaint: {
                const c=getContext("2d");c.reset();c.clearRect(0,0,width,height);
                c.fillStyle=skip.enabled ? (skip.hovered ? "#ffffff" : "#b3b3b3") : "#555555";
                c.translate(width/2,height/2);c.scale(skip.next ? 1 : -1,1);
                c.beginPath();c.moveTo(-8,-7);c.lineTo(5,0);c.lineTo(-8,7);c.closePath();c.fill();c.fillRect(7,-7,3,14);
            }
        }
    }
    component MusicSlider: QQC2.Slider {
        id: slider
        implicitHeight: 24
        background: Rectangle {
            x: slider.leftPadding; y: slider.topPadding+(slider.availableHeight-height)/2
            width: slider.availableWidth; height: 4; radius: 2; color: "#4d4d4d"
            Rectangle { width: slider.visualPosition*parent.width; height: parent.height; radius: 2; color: slider.enabled ? "#1ed760" : "#777777" }
        }
        handle: Rectangle {
            x: slider.leftPadding+slider.visualPosition*(slider.availableWidth-width)
            y: slider.topPadding+(slider.availableHeight-height)/2
            width: 11; height: 11; radius: 6; color: "white"
        }
    }
    contentItem:ColumnLayout {
        spacing:10
        RowLayout {
            Layout.fillWidth:true
            QQC2.Label {text:"Music";font.pixelSize:20;font.bold:true;color:"white"}
            Item {Layout.fillWidth:true}
            IslandComboBox {id:sourceChoice;objectName:"musicSourceChoice";enabled:pane.webSupported;model:pane.sourceChoices;textRole:"name";valueRole:"id";currentIndex:Math.max(0,model.findIndex(v=>v.id===pane.requestedService));Layout.preferredWidth:165;onActivated:if(!model[currentIndex].id || pane.webSupported)pane.serviceSelected(model[currentIndex].id)}
            IslandButton {objectName:"addAudioFilesButton";text:"+ Files";onClicked:audioPicker.open()}
            IslandButton {objectName:"localQueueButton";text:"Queue";onClicked:queuePopup.open()}
        }
        Item {
            Layout.fillWidth:true;Layout.fillHeight:true;Layout.minimumHeight:0
            GridLayout {
                anchors.fill:parent;visible:!pane.requestedService

        columns: pane.wide ? 2 : 1
        columnSpacing: 12
        rowSpacing: 10
        QQC2.Control {
            id: player
            implicitWidth: 280
            objectName: "mediaPlayerPanel"
            Layout.fillHeight: true
            Layout.fillWidth: true
            Layout.preferredWidth: pane.wide ? Math.min(360,pane.availableWidth*0.37) : pane.availableWidth
            Layout.maximumWidth: pane.wide ? 380 : Infinity
            Layout.preferredHeight: pane.wide ? -1 : Math.min(350,pane.availableHeight*0.55)
            Layout.minimumHeight: 150
            padding: 12
            background: Rectangle {
                radius:12
                gradient: Gradient {
                    GradientStop { position:0; color:Qt.tint("#17191b",Qt.rgba(pane.tone.r,pane.tone.g,pane.tone.b,0.23)) }
                    GradientStop { position:1; color:"#171819" }
                }
            }
            contentItem: QQC2.ScrollView {
                id: playerScroll
                contentWidth: availableWidth
                clip: true
                ColumnLayout {
                    width: playerScroll.availableWidth
                    spacing: 8
                    RowLayout {
                        Layout.fillWidth: true
                        QQC2.Label {text:"NOW PLAYING";color:"#aaaaaa";font.pixelSize:9;font.letterSpacing:1.3;Layout.fillWidth:true}
                        IslandToolButton {objectName:"spotifyBrowseButton";text:pane.browsing?"Lyrics":"Browse";visible:!!pane.spotify;implicitHeight:26;onClicked:pane.browsing=!pane.browsing}
                        IslandToolButton {objectName:"spotifyWebButton";text:"Spotify";visible:pane.webSupported;implicitHeight:26;onClicked:pane.webRequested()}
                        IslandToolButton {objectName:"mediaRefreshButton";text:"↻";implicitHeight:26;Accessible.name:"Refresh players";onClicked:pane.controller.refresh()}
                    }
                    IslandComboBox {
                        id: playerChoice
                        objectName: "mediaPlayerChoice"
                        Layout.fillWidth: true
                        implicitHeight: 28
                        model: pane.controller.players
                        textRole: "name"
                        currentIndex: pane.controller.players.findIndex(player=>player.service===pane.controller.selected)
                        Accessible.name: "Media player"
                        onActivated: pane.controller.selectPlayer(model[currentIndex].service)
                    }
                    QQC2.Label {
                        visible:!pane.controller.connected
                        text:"Open Spotify or another desktop player and start a track, then select it here. No extra Island sign-in is needed."
                        Layout.fillWidth:true;wrapMode:Text.Wrap;color:"#aaaaaa";font.pixelSize:10
                    }
                    Rectangle {
                        Layout.alignment: Qt.AlignHCenter
                        Layout.preferredWidth: Math.min(playerScroll.availableWidth,280,Math.max(96,pane.availableHeight-340))
                        Layout.preferredHeight: width
                        radius: 8
                        gradient: Gradient {GradientStop{position:0;color:"#32614f"}GradientStop{position:1;color:"#17251e"}}
                        QQC2.Label {anchors.centerIn:parent;text:"♪";font.pixelSize:54;color:"#1ed760";visible:cover.status!==Image.Ready}
                        Image {
                            id: cover
                            objectName: "mediaAlbumArt"
                            anchors.fill: parent
                            source: pane.track.artUrl || ""
                            sourceSize: Qt.size(320, 320)
                            fillMode: Image.PreserveAspectCrop
                            asynchronous: true
                            retainWhileLoading: true
                            Behavior on source {
                                enabled: pane.active && pane.animationsEnabled
                                SequentialAnimation {
                                    NumberAnimation { target: cover; property: "opacity"; to: 0; duration: 95 }
                                    PropertyAction {}
                                    NumberAnimation { target: cover; property: "opacity"; to: 1; duration: 170 }
                                }
                            }
                        }
                        Rectangle {
                            id: levelMeter
                            objectName: "localAudioLevel"
                            visible: pane.meterActive
                            anchors { left: parent.left; right: parent.right; bottom: parent.bottom; margins: 8 }
                            height: 4
                            radius: 2
                            color: "#b0202020"
                            Accessible.role: Accessible.Indicator
                            Accessible.name: "Audio level"
                            Rectangle {
                                height: parent.height
                                width: parent.width * (pane.controller.audioLevel || 0)
                                color: "#1ed760"
                                radius: 2
                            }
                        }
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 3
                        QQC2.Label {
                            id: trackTitle
                            objectName: "mediaTrackTitle"
                            text: pane.track.title || "Nothing playing"
                            color: "white"; font.bold: true; font.pixelSize: player.width > 300 ? 25 : 20
                            Layout.fillWidth: true; wrapMode: Text.Wrap
                            maximumLineCount: 2; elide: Text.ElideRight; textFormat: Text.PlainText
                            Behavior on text {
                                enabled: pane.active && pane.animationsEnabled
                                SequentialAnimation {
                                    NumberAnimation { target: trackTitle; property: "opacity"; to: 0; duration: 95 }
                                    PropertyAction {}
                                    NumberAnimation { target: trackTitle; property: "opacity"; to: 1; duration: 170 }
                                }
                            }
                        }
                        QQC2.Label {text:pane.track.artist || "Choose a file or a player";color:"#b3b3b3";font.pixelSize:12;Layout.fillWidth:true;elide:Text.ElideRight;textFormat:Text.PlainText}
                        QQC2.Label {text:pane.track.album || "";visible:!!text;color:"#777777";font.pixelSize:10;Layout.fillWidth:true;elide:Text.ElideRight;textFormat:Text.PlainText}
                    }
                    RowLayout {
                        Layout.alignment: Qt.AlignHCenter
                        spacing: Math.max(0,Math.min(6,(playerScroll.availableWidth-204)/4))
                        TrackSkipButton {objectName:"mediaPreviousButton";enabled:pane.controller.connected && !!pane.track.canPrevious;Accessible.name:"Previous track";onClicked:pane.controller.command("Previous")}
                        IslandToolButton {objectName:"mediaRewindButton";text:"−10";implicitWidth:36;leftPadding:2;rightPadding:2;font.pixelSize:11;enabled:pane.controller.connected && !!pane.track.canSeek;Accessible.name:"Back ten seconds";onClicked:pane.controller.seekBy(-10)}
                        QQC2.RoundButton {
                            id: play
                            objectName: "mediaPlayPauseButton"
                            implicitWidth: 44; implicitHeight: 44
                            enabled: pane.controller.connected && !!pane.track.canToggle
                            Accessible.name: pane.track.playing ? "Pause" : "Play"
                            background: Rectangle {radius:width/2;color:!play.enabled?"#666666":play.hovered?"#3be477":"#1ed760";scale:play.down?0.94:1;Behavior on scale {enabled:pane.animationsEnabled;NumberAnimation{duration:100}}}
                            contentItem: Canvas {
                                id: playSymbol
                                Connections {target:pane.controller;function onChanged(){playSymbol.requestPaint();}}
                                onPaint: {const c=getContext("2d");c.reset();c.clearRect(0,0,width,height);c.translate(width/2,height/2);c.fillStyle="#101010";if(pane.track.playing){c.fillRect(-6,-8,4,16);c.fillRect(2,-8,4,16);}else{c.beginPath();c.moveTo(-5,-9);c.lineTo(8,0);c.lineTo(-5,9);c.closePath();c.fill();}}
                            }
                            onClicked: pane.controller.command("PlayPause")
                        }
                        IslandToolButton {objectName:"mediaForwardButton";text:"+10";implicitWidth:36;leftPadding:2;rightPadding:2;font.pixelSize:11;enabled:pane.controller.connected && !!pane.track.canSeek;Accessible.name:"Forward ten seconds";onClicked:pane.controller.seekBy(10)}
                        TrackSkipButton {objectName:"mediaNextButton";next:true;enabled:pane.controller.connected && !!pane.track.canNext;Accessible.name:"Next track";onClicked:pane.controller.command("Next")}
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        QQC2.Label {text:pane.time(seek.pressed?seek.value:pane.position);color:"#b3b3b3";font.pixelSize:10}
                        MusicSlider {
                            id: seek; objectName: "mediaSeekSlider"
                            Layout.fillWidth: true
                            from: 0; to: Math.max(1,pane.track.duration || 1)
                            enabled: pane.controller.connected && !!pane.track.canSeek
                            Accessible.name: "Track position"
                            Binding {target:seek;property:"value";value:pane.position;when:!seek.pressed;restoreMode:Binding.RestoreNone}
                            onPressedChanged: if(!pressed && enabled)pane.controller.seek(value)
                            onMoved: if(!pressed)pane.controller.seek(value)
                        }
                        QQC2.Label {text:pane.time(pane.track.duration);color:"#b3b3b3";font.pixelSize:10}
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        visible: !!pane.track.canSetRate && pane.controller.connected
                        QQC2.Label { text: qsTr("Playback speed"); color: "#b3b3b3"; Layout.fillWidth: true }
                        IslandComboBox {
                            id: rateChoice
                            objectName: "mediaPlaybackSpeed"
                            Accessible.name: qsTr("Playback speed")
                            implicitWidth: 105; implicitHeight: 28
                            textRole: "label"
                            property string openedFor: ""
                            readonly property string selectedPlayer: pane.controller.selected
                            onSelectedPlayerChanged: { if (popup.visible) popup.close(); else openedFor = "" }
                            onVisibleChanged: if (!visible && popup.visible) popup.close()
                            Connections {
                                target: rateChoice.popup
                                function onAboutToShow() { rateChoice.openedFor = rateChoice.selectedPlayer }
                            }
                            model: {
                                if (!pane.track.canSetRate) return []
                                const lo = pane.track.minimumRate, hi = pane.track.maximumRate
                                const rates = [lo, .5, .75, 1, 1.25, 1.5, 1.75, 2, 3, 4, hi, pane.track.rate]
                                return [...new Set(rates)].filter(v => Number.isFinite(v) && v !== 0 && v >= lo && v <= hi)
                                    .sort((a,b) => a-b).map(rate => ({rate:rate, label:Number(rate.toFixed(3)) + "×"}))
                            }
                            currentIndex: model.findIndex(choice => choice.rate === pane.track.rate)
                            onActivated: index => {
                                if (index >= 0 && model[index])
                                    pane.controller.setPlaybackRate(openedFor || selectedPlayer, model[index].rate)
                                openedFor = ""
                            }
                        }
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        QQC2.Label {text:"Volume";color:"#b3b3b3";font.pixelSize:10}
                        MusicSlider {
                            id: volume; objectName: "mediaVolumeSlider"
                            Layout.fillWidth: true
                            from: 0; to: 1
                            enabled: pane.controller.connected && !!pane.track.hasVolume
                            Accessible.name: "Player volume"
                            Binding {target:volume;property:"value";value:pane.track.volume || 0;when:!volume.pressed;restoreMode:Binding.RestoreNone}
                            onPressedChanged: if(!pressed && enabled)pane.controller.setVolume(value)
                            onMoved: if(!pressed)pane.controller.setVolume(value)
                        }
                        QQC2.Label {text:Math.round((pane.track.volume || 0)*100)+"%";color:"#b3b3b3";font.pixelSize:10}
                    }
                    QQC2.Label {text:pane.controller.status;color:"#777777";font.pixelSize:10;elide:Text.ElideRight;Layout.fillWidth:true;textFormat:Text.PlainText}
                }
            }
        }
        Item {
            implicitWidth: 360
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: 150
            LyricsPane {
                id: words
                anchors.fill:parent
                visible:!pane.browsing
                objectName: "mediaLyricsPanel"
                controller: pane.lyrics
                canSeek: pane.controller.connected && !!pane.track.canSeek
                animationsEnabled: pane.animationsEnabled
                surfaceColor: pane.lyricsSurface
                onSeekRequested: seconds=>pane.controller.seek(seconds)
            }
            Loader {
                id: catalogue
                anchors.fill:parent
                active:pane.browsing && !!pane.spotify
                visible:active
                sourceComponent: SpotifyPane {controller:pane.spotify;surfaceColor:Qt.tint("#17191b",Qt.rgba(pane.tone.r,pane.tone.g,pane.tone.b,0.2));onActivationRequested:pane.activationRequested()}
            }
        }
            }
            Loader {
                id:servicePage;objectName:"musicServiceLoader";anchors.fill:parent
                visible:!!pane.requestedService
                function preparePage(){
                    if(item && item.session && item.session.audioMuted!==undefined)item.session.audioMuted=pane.loadedService!==pane.requestedService;
                    if(!pane.requestedService || !pane.assistantController)return;
                    if(pane.loadedService===pane.requestedService && source.toString())return;
                    pane.loadedService=pane.requestedService;
                    const session=pane.assistantController.webFor(pane.requestedService);
                    if(session.audioMuted!==undefined)session.audioMuted=false;
                    setSource("NativeAppPane.qml",{session:session,sessionActions:pane.sessionActions,resourceSettings:Qt.binding(()=>pane.resourceSettings)});
                }
                Component.onCompleted:preparePage()
                Connections {target:servicePage.item;function onActivationRequested(){pane.activationRequested();}}
            }
            DropArea {
                anchors.fill:parent;enabled:!pane.requestedService
                onDropped:drop=>{if(drop.hasUrls && pane.controller.addLocalFiles(drop.urls.map(u=>u.toString())))drop.acceptProposedAction();}
            }
        }
    }
    IslandFilePicker {
        id:audioPicker;objectName:"audioFilePicker";title:"Add music";multiple:true;colorSet:pane.palette
        nameFilters:["*.mp3","*.flac","*.wav","*.ogg","*.opus","*.m4a","*.aac","*.aiff","*.aif","*.wma"]
        onChosen:files=>{if(pane.controller.addLocalFiles(files))pane.serviceSelected("");}
        onActivationRequested:pane.activationRequested()
    }
    QQC2.Popup {
        id:queuePopup;objectName:"musicQueuePopup";parent:QQC2.Overlay.overlay
        modal:true;focus:true;padding:16
        width:Math.min(520,parent?parent.width-24:480);height:Math.min(450,parent?parent.height-24:400)
        x:parent?(parent.width-width)/2:0;y:parent?(parent.height-height)/2:0
        background:Rectangle {radius:14;color:"#18191c";border.color:"#333438"}
        contentItem:ColumnLayout {
            RowLayout {Layout.fillWidth:true;QQC2.Label {text:"Local music";font.bold:true;Layout.fillWidth:true} IslandToolButton {text:"×";onClicked:queuePopup.close()}}
            QQC2.Label {text:"Drop audio files into Music, or add them below.";Layout.fillWidth:true;wrapMode:Text.Wrap;color:"#a4a5aa"}
            ListView {
                id:queueList;Layout.fillWidth:true;Layout.fillHeight:true;clip:true
                model:pane.controller.localQueue || []
                delegate:RowLayout {
                    required property var modelData;width:queueList.width
                    IslandButton {text:(modelData.current?"•  ":"")+modelData.title;Layout.fillWidth:true;Layout.minimumWidth:0;onClicked:{pane.controller.playLocal(modelData.index);pane.serviceSelected("");}}
                    IslandToolButton {text:"×";Accessible.name:"Remove track";onClicked:pane.controller.removeLocal(modelData.index)}
                }
                QQC2.Label {anchors.centerIn:parent;visible:queueList.count===0;text:"Your queue is empty";color:"#a4a5aa"}
            }
            RowLayout {Layout.fillWidth:true;IslandButton {text:"+ Files";onClicked:audioPicker.open()}Item {Layout.fillWidth:true}IslandButton {text:"Clear queue";enabled:queueList.count>0;onClicked:pane.controller.clearLocal()}}
        }
    }
}
