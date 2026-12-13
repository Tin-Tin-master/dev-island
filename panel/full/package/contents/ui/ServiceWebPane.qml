import QtQuick
import QtQuick.Window
import QtQuick.Layouts
import QtQuick.Controls.Basic as QQC2
import QtWebEngine
import DevIslandFeaturesV0350 1.0

QQC2.Control {
    id: pane
    required property var policy
    property var clipboardChannel:null
    property bool rememberSignIn:true
    property bool lowMemory:false
    readonly property bool youtube:policy.service==="youtube" || policy.service==="youtube-music"
    readonly property bool persistentProfile:rememberSignIn && "persistentProfile" in policy && policy.persistentProfile
    objectName: policy.service+"EmbeddedPage"
    readonly property bool focused: web.activeFocus
    readonly property bool interacting: visible && focused && (!Window.window || Window.window.active)
    readonly property bool popupOpen: options.visible
    property url externalUrl: ""
    property string message: ""
    signal endSessionRequested()
    padding: 0
    function focusWeb(){if(visible)web.forceActiveFocus(Qt.OtherFocusReason);}
    onVisibleChanged:if(visible)Qt.callLater(focusWeb)
    palette.text: "#eeeeee";palette.buttonText:"#eeeeee";palette.button:"#292929";palette.base:"#252525"
    palette.highlight: policy.service==="spotify-web"?"#1ed760":policy.service==="telegram"?"#3390ec":"#7c7c7c"
    background: Rectangle {color:"#121212";radius:14}
    function refuse(url) {
        externalUrl=url;
        message=youtube?"This link needs your browser. Browser sign-in stays in that browser; it does not sign in this Island view.":"This link or sign-in needs another browser. You can also use the service's email/phone sign-in here.";
    }
    function openRequestedWindow(request) {
        if(!request.userInitiated)return;
        const target=request.requestedUrl.toString();
        // OAuth commonly opens a blank window and navigates it afterwards.
        // Reusing the current view for that placeholder erases the service
        // before its cross-origin sign-in is accepted or refused.
        if(!target || target==="about:blank"){
            message="This sign-in needs another browser window. Install Firefox or Chromium and restart Island, or use this service's email sign-in.";
            return;
        }
        if(policy.allowedNavigation(request.requestedUrl))request.openIn(web);
        else refuse(request.requestedUrl);
    }
    IslandToolButton {anchors.top:parent.top;anchors.right:parent.right;anchors.margins:6;z:4;text:"•••";Accessible.name:"Service options";onClicked:options.open()}
            QQC2.Menu {
                id:options;parent:pane;x:Math.max(0,pane.width-width);y:32
                QQC2.MenuItem {text:"Back";enabled:web.canGoBack;onTriggered:web.goBack()}
                QQC2.MenuItem {text:"Home";onTriggered:web.url=pane.policy.home}
                QQC2.MenuItem {text:"Reload";onTriggered:web.reload()}
                QQC2.MenuItem {text:"Zoom out";enabled:web.zoomFactor>0.65;onTriggered:web.zoomFactor=Math.max(0.65,web.zoomFactor-0.1)}
                QQC2.MenuItem {text:"Zoom in";enabled:web.zoomFactor<1.5;onTriggered:web.zoomFactor=Math.min(1.5,web.zoomFactor+0.1)}
                QQC2.MenuItem {text:"Open in browser";onTriggered:pane.policy.openInBrowser()}
                QQC2.MenuItem {objectName:"youtubeBrowserSignIn";visible:pane.youtube;text:"Sign in using your browser";onTriggered:pane.policy.openInBrowser()}
                QQC2.MenuSeparator {}
                QQC2.MenuItem {objectName:"serviceWebEnd";text:pane.persistentProfile?"Close view (keeps sign-in)":"End this session";onTriggered:pane.endSessionRequested()}
            }
    contentItem: ColumnLayout {
        spacing: 6
        QQC2.ProgressBar {from:0;to:100;value:web.loadProgress;visible:web.loading;Layout.fillWidth:true;implicitHeight:3}
        WebEngineView {
            audioMuted:!!pane.clipboardChannel && pane.clipboardChannel.audioMuted
            id: web
            objectName: pane.policy.service==="spotify-web"?"spotifyWebView":"serviceWebView"
            Layout.fillWidth:true;Layout.fillHeight:true;Layout.minimumHeight:100
            url: pane.policy.home
            backgroundColor:"#181818"
            focus:true
            activeFocusOnTab:true
            Component.onCompleted:setActiveFocusOnPress(true)
            WebKeyboardGuard {
                anchors.fill:parent;target:web
                bridgeClipboard:!!pane.clipboardChannel
                onPasteRequested:pane.clipboardChannel.requestPaste()
                onCopyRequested:pane.clipboardChannel.armCopy()
            }
            Connections {target:pane.clipboardChannel;function onPasteReady(){web.triggerWebAction(WebEngineView.Paste);}}
            profile: WebEngineProfile {
                objectName:"serviceWebProfile"
                storageName:pane.persistentProfile?pane.policy.profileStorageName:""
                persistentStoragePath:pane.persistentProfile?pane.policy.profileStoragePath:""
                offTheRecord:!pane.persistentProfile
                httpCacheType:WebEngineProfile.MemoryHttpCache
                httpCacheMaximumSize:pane.lowMemory?8*1024*1024:32*1024*1024
                // Account providers may use session cookies. Persist those as
                // well so closing the owned Island view does not sign out.
                persistentCookiesPolicy:pane.persistentProfile?WebEngineProfile.ForcePersistentCookies:WebEngineProfile.NoPersistentCookies
                onDownloadRequested:download=>{download.cancel();pane.message="Use Open browser to download files.";}
            }
            settings.localContentCanAccessFileUrls:false
            settings.localContentCanAccessRemoteUrls:false
            settings.javascriptCanAccessClipboard:false
            settings.javascriptCanPaste:false
            settings.javascriptCanOpenWindows:true
            settings.playbackRequiresUserGesture:true
            settings.fullScreenSupportEnabled:true
            onFullScreenRequested:request=>request.accept()
            onPermissionRequested:permission=>{permission.deny();pane.message="Use Open browser for calls, camera or notifications.";}
            onCertificateError:error=>{error.rejectCertificate();pane.message="The secure connection could not be verified.";}
            onNavigationRequested:request=>{
                if(request.isMainFrame && !pane.policy.allowedNavigation(request.url)){
                    request.action=WebEngineNavigationRequest.IgnoreRequest;pane.refuse(request.url);
                }else if(request.isMainFrame && pane.youtube && pane.policy.isAccountNavigation(request.url)){
                    pane.message="Google may require your system browser for sign-in. An accepted Island sign-in is saved here; browser sign-in stays separate.";
                }
            }
            onNewWindowRequested:request=>pane.openRequestedWindow(request)
            onLoadingChanged:info=>{if(info.status===WebEngineView.LoadFailedStatus)pane.message="The page could not load. Try Reload or Open browser.";}
            onRenderProcessTerminated:()=>pane.message="The page stopped. Use Reload to restart it."
            onContextMenuRequested:request=>request.accepted=true
            onJavaScriptConsoleMessage:(level,message,line,source)=>{}
        }
        RowLayout {
            visible:!!pane.message || !!pane.externalUrl.toString()
            Layout.fillWidth:true
            QQC2.Label {text:pane.message;textFormat:Text.PlainText;color:"#aaaaaa";font.pixelSize:10;Layout.fillWidth:true;wrapMode:Text.Wrap;maximumLineCount:2;elide:Text.ElideRight}
            IslandButton {visible:!!pane.externalUrl.toString();text:"Open link";onClicked:{pane.policy.openExternal(pane.externalUrl);pane.externalUrl="";}}
            IslandButton {objectName:"youtubeBrowserFallback";visible:pane.youtube && !!pane.message;text:"Open YouTube in browser";onClicked:pane.policy.openInBrowser()}
        }
    }
}
