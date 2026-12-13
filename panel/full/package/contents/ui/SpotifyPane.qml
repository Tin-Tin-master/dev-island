import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic as QQC2

QQC2.Control {
    id: pane
    implicitWidth: 360
    required property var controller
    property bool settingsOpen: false
    property color surfaceColor: "#181a1b"
    readonly property bool popupOpen: devices.popup.visible
    readonly property bool interacting: clientField.activeFocus || searchField.activeFocus || popupOpen
    signal activationRequested()
    function focusField(field) { activationRequested(); Qt.callLater(()=>field.forceActiveFocus()); }
    Component.onCompleted: { controller.reloadConfiguration(); clientField.text=controller.clientId; }
    padding: 14
    palette.text: "#f5f5f5"
    palette.buttonText: "#eeeeee"
    palette.button: "#292929"
    palette.base: "#252525"
    palette.highlight: "#1ed760"
    palette.placeholderText: "#b3b3b3"
    background: Rectangle {color:pane.surfaceColor;radius:12}
    contentItem: ColumnLayout {
        spacing: 8
        RowLayout {
            Layout.fillWidth: true
            QQC2.Label {text:"SPOTIFY";font.pixelSize:10;font.letterSpacing:1.4;color:"#1ed760";Layout.fillWidth:true}
            IslandToolButton {objectName:"spotifySettingsButton";text:pane.settingsOpen?"Done":"Account";visible:pane.controller.connected;implicitHeight:28;onClicked:pane.settingsOpen=!pane.settingsOpen}
        }
        QQC2.Label {
            visible: pane.controller.connected
            text: (pane.controller.accountName || "Spotify")+(pane.controller.remembered ? " · remembered on this device" : " · connected for this session")
            color: "#b3b3b3";font.pixelSize:10;Layout.fillWidth:true;elide:Text.ElideRight;textFormat:Text.PlainText
        }
        QQC2.Label {text:pane.controller.storageStatus;visible:text.length>0;color:"#b3b3b3";font.pixelSize:10;Layout.fillWidth:true;wrapMode:Text.Wrap;textFormat:Text.PlainText}
        IslandButton {objectName:"spotifyRememberButton";text:"Save sign-in in KWallet";visible:pane.controller.connected && !pane.controller.remembered;enabled:!pane.controller.busy;onClicked:pane.controller.rememberAccount()}
        QQC2.ScrollView {
            id: setupScroll
            visible: !pane.controller.connected || pane.settingsOpen
            Layout.fillWidth: true
            Layout.fillHeight: true
            contentWidth: availableWidth
            clip: true
            ColumnLayout {
                width: setupScroll.availableWidth
                spacing: 10
                QQC2.Label {text:"Connect your library";font.pixelSize:22;font.bold:true;color:"white";Layout.fillWidth:true;wrapMode:Text.Wrap}
                QQC2.Label {text:"Already signed in to the Spotify desktop app? Choose Player & lyrics in Music and select Spotify to control it immediately. To browse your library here, save your Developer Dashboard Client ID and authorize once.";color:"#b3b3b3";font.pixelSize:12;Layout.fillWidth:true;wrapMode:Text.Wrap}
                IslandTextField {
                    id: clientField;objectName:"spotifyClientIdField"
                    Layout.fillWidth:true;placeholderText:"Spotify Client ID";maximumLength:32
                    selectByMouse:true
                    Accessible.name:"Spotify Client ID"
                    TapHandler {onTapped:pane.focusField(clientField)}
                }
                QQC2.Label {text:"Dashboard → Redirect URIs (exactly):";color:"#b3b3b3";font.pixelSize:10;Layout.fillWidth:true;wrapMode:Text.Wrap}
                IslandTextField {objectName:"spotifyRedirectField";Layout.fillWidth:true;text:pane.controller.redirectUri;readOnly:true;selectByMouse:true;font.pixelSize:11;Accessible.name:"Spotify Redirect URI";TapHandler{onTapped:pane.focusField(parent)}}
                RowLayout {
                    Layout.fillWidth: true
                    IslandButton {
                        objectName:"spotifyConnectButton";text:"Connect Spotify"
                        Layout.fillWidth:true;enabled:pane.controller.available && !pane.controller.busy
                        onClicked:if(pane.controller.configureClient(clientField.text)){clientField.focus=false;pane.controller.connectAccount();}
                    }
                    IslandButton {objectName:"spotifyCancelButton";text:"Cancel";visible:pane.controller.authorizing;onClicked:pane.controller.cancelConnect()}
                }
                IslandButton {objectName:"spotifyRestoreButton";text:"Restore saved account";enabled:!pane.controller.busy && pane.controller.clientId.length>0;visible:!pane.controller.connected;onClicked:pane.controller.restoreAccount()}
                IslandButton {objectName:"spotifyReloadButton";text:"Reload saved Client ID";enabled:!pane.controller.busy;onClicked:{pane.controller.reloadConfiguration();clientField.text=pane.controller.clientId;}}
                IslandButton {objectName:"spotifyDisconnectButton";text:"Disconnect";visible:pane.controller.connected || pane.controller.remembered;onClicked:{pane.controller.disconnectAccount();pane.settingsOpen=false;}}
                QQC2.Label {text:"Spotify account permissions and provider limits apply. The public Client ID is saved in settings; the refresh grant is saved securely in KWallet for automatic reconnection. A locked/unavailable wallet keeps sign-in session-only. Spotify may require authorization again if access expires or is revoked.";color:"#8d8d8d";font.pixelSize:10;Layout.fillWidth:true;wrapMode:Text.Wrap}
            }
        }
        ColumnLayout {
            visible: pane.controller.connected && !pane.settingsOpen
            Layout.fillWidth: true;Layout.fillHeight:true
            spacing: 8
            RowLayout {
                Layout.fillWidth:true
                IslandTextField {
                    id:searchField;objectName:"spotifySearchField"
                    Layout.fillWidth:true;placeholderText:"Search songs…";maximumLength:200;selectByMouse:true
                    Accessible.name:"Search Spotify songs"
                    onAccepted:{focus=false;pane.controller.search(text);}
                    TapHandler{onTapped:pane.focusField(searchField)}
                }
                IslandButton {objectName:"spotifySearchButton";text:"Search";enabled:searchField.text.trim().length>0 && !pane.controller.busy;onClicked:{searchField.focus=false;pane.controller.search(searchField.text);}}
            }
            RowLayout {
                Layout.fillWidth:true
                IslandButton {objectName:"spotifyPlaylistsButton";text:"My playlists";enabled:!pane.controller.busy;onClicked:pane.controller.showPlaylists()}
                IslandToolButton {objectName:"spotifyBackButton";text:"← Back";visible:pane.controller.inPlaylist;enabled:!pane.controller.busy;onClicked:pane.controller.backToPlaylists()}
                Item {Layout.fillWidth:true}
            }
            QQC2.Label {text:pane.controller.viewTitle;color:"white";font.bold:true;font.pixelSize:15;elide:Text.ElideRight;Layout.fillWidth:true;textFormat:Text.PlainText}
            ListView {
                id:results;objectName:"spotifyResults"
                Layout.fillWidth:true;Layout.fillHeight:true;Layout.minimumHeight:70
                clip:true;spacing:5;model:pane.controller.entries
                QQC2.ScrollBar.vertical: QQC2.ScrollBar {}
                delegate: Rectangle {
                    id:entry
                    required property var modelData
                    required property int index
                    objectName:"spotifyResult"+index
                    width:results.width;height:64;radius:8;color:titleButton.hovered?"#303030":"#242424"
                    RowLayout {
                        anchors.fill:parent;anchors.margins:5;spacing:7
                        Rectangle {
                            implicitWidth:42;implicitHeight:42;radius:4;color:"#333333"
                            QQC2.Label {anchors.centerIn:parent;text:entry.modelData.kind==="playlist"?"≡":"♪";color:"#1ed760";font.pixelSize:23;visible:art.status!==Image.Ready}
                            Image {id:art;anchors.fill:parent;source:entry.modelData.artUrl || "";sourceSize.width:84;sourceSize.height:84;fillMode:Image.PreserveAspectCrop;asynchronous:true;visible:status===Image.Ready}
                        }
                        IslandToolButton {
                            id:titleButton;objectName:"spotifyEntryTitle"+entry.index
                            Layout.fillWidth:true;Layout.fillHeight:true;padding:0
                            enabled:entry.modelData.kind==="playlist" && !!entry.modelData.id
                            contentItem: Column {
                                anchors.verticalCenter:parent.verticalCenter
                                spacing:4
                                QQC2.Label {width:parent.width;text:entry.modelData.name || "Unavailable item";font.bold:true;font.pixelSize:12;color:"white";elide:Text.ElideRight;textFormat:Text.PlainText}
                                QQC2.Label {width:parent.width;text:entry.modelData.subtitle || "";font.pixelSize:10;color:"#aaaaaa";elide:Text.ElideRight;textFormat:Text.PlainText}
                            }
                            Accessible.name:entry.modelData.name
                            onClicked:pane.controller.openPlaylist(entry.modelData.id,entry.modelData.name)
                        }
                        IslandToolButton {objectName:"spotifyEntryPlay"+entry.index;text:"▶";implicitWidth:30;enabled:!!entry.modelData.playable && pane.controller.canPlay;Accessible.name:"Play "+entry.modelData.name;onClicked:pane.controller.play(entry.modelData.uri)}
                        IslandToolButton {objectName:"spotifyEntryOpen"+entry.index;text:"↗";implicitWidth:26;enabled:!!entry.modelData.uri;Accessible.name:"Open in Spotify";onClicked:pane.controller.openInSpotify(entry.modelData.uri)}
                    }
                }
                QQC2.Label {anchors.centerIn:parent;visible:results.count===0;text:pane.controller.busy?"Loading…":"No music to display";color:"#999999";font.pixelSize:12}
            }
            RowLayout {
                Layout.fillWidth:true
                IslandToolButton {objectName:"spotifyPreviousPage";text:"← Previous";enabled:pane.controller.canPrevious;onClicked:pane.controller.previousPage()}
                Item {Layout.fillWidth:true}
                IslandToolButton {objectName:"spotifyNextPage";text:"Next →";enabled:pane.controller.canNext;onClicked:pane.controller.nextPage()}
            }
            RowLayout {
                Layout.fillWidth:true
                IslandComboBox {
                    id:devices;objectName:"spotifyDevices"
                    Layout.fillWidth:true;model:pane.controller.devices;textRole:"name"
                    currentIndex:pane.controller.devices.findIndex(device=>device.id===pane.controller.deviceId)
                    displayText:count>0?currentText:"Open Spotify, then refresh →"
                    Accessible.name:"Spotify playback device"
                    onActivated:pane.controller.selectDevice(model[currentIndex].id)
                }
                IslandToolButton {objectName:"spotifyDevicesRefresh";text:"↻";enabled:!pane.controller.busy;Accessible.name:"Refresh Spotify devices";onClicked:pane.controller.refreshDevices()}
            }
        }
        QQC2.Label {objectName:"spotifyStatus";text:pane.controller.status;color:"#aaaaaa";font.pixelSize:10;Layout.fillWidth:true;wrapMode:Text.Wrap;maximumLineCount:3;elide:Text.ElideRight;textFormat:Text.PlainText}
    }
}
