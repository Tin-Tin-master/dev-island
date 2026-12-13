import QtQuick
import QtQuick.Window
import DevIslandFeaturesV0350 1.0
import QtQuick.Layouts
import QtQuick.Controls.Basic

Window {
    id: root
    required property Backend backend
    DesktopActivity {
        id: desktopActivity
        powerMonitoring: root.visible && root.preferences.compactPower !== false
        headphoneMonitoring: root.visible && root.preferences.compactHeadphones !== false
        Component.onCompleted: subscribe()
    }
    property int topGapOverride: -1
    // The desktop launcher supplies QScreen::availableGeometry when running.
    // This QML fallback also keeps the offscreen/editor fixture self-contained.
    property rect availableScreenRect: Qt.rect(Screen.virtualX, Screen.virtualY, Screen.desktopAvailableWidth, Screen.desktopAvailableHeight)
    // A layer surface receives motion in surface-local coordinates. Keep its
    // input origin still throughout a grab; KWin applies new margins on commit.
    property bool layerSurface: false
    readonly property bool movingLayer: layerSurface && geometryActive && geometryKind === "move"
    property bool geometryActive: false
    property bool geometryMoved: false
    property string geometryKind: ""
    property point geometryLastDelta: Qt.point(0,0)
    property point geometryStartPoint: Qt.point(0,0)
    property real geometryStartX: 0
    property real geometryStartY: 0
    property real geometryStartWidth: 0
    property real geometryStartHeight: 0
    property real geometryPreviewX: 0
    property real geometryPreviewY: 0
    property real geometryPreviewWidth: 0
    property real geometryPreviewHeight: 0
    property var geometryOriginal: ({})
    property string geometryStatus: ""
    readonly property bool customFloatingPosition: (geometryActive && geometryMoved && !movingLayer) || preferences.floatingCustomPosition === true
    readonly property int placementX: customFloatingPosition
        ? Math.round(boundCoordinate(geometryActive && geometryMoved && !movingLayer ? geometryPreviewX : availableScreenRect.x + availableScreenRect.width * (preferences.floatingPositionX === undefined ? 500 : preferences.floatingPositionX) / 1000 - width / 2, availableScreenRect.x, availableScreenRect.width, width))
        : Screen.virtualX + (preferences.floatingAlignment === "left" ? 12 : preferences.floatingAlignment === "right" ? Screen.width - width - 12 : Math.round((Screen.width - width) / 2))
    readonly property int placementY: customFloatingPosition
        ? Math.round(boundCoordinate(geometryActive && geometryMoved && !movingLayer ? geometryPreviewY : availableScreenRect.y + availableScreenRect.height * (preferences.floatingPositionY || 0) / 1000, availableScreenRect.y, availableScreenRect.height, height))
        : Screen.virtualY + topGap
    function boundCoordinate(value, start, extent, size) {
        const margin=Math.min(12,Math.max(0,(extent-size)/2));
        return Math.max(start+margin,Math.min(start+extent-size-margin,value));
    }
    function restoreFloatingScreen() {
        if(geometryActive || !preferences.floatingScreenName)return;
        for(const candidate of Qt.application.screens)if(candidate.name===preferences.floatingScreenName){if(!root.screen || root.screen.name!==candidate.name)root.screen=candidate;return;}
    }
    function screenForGeometryPoint(point) {
        for(const candidate of Qt.application.screens){
            if(point.x>=candidate.virtualX && point.x<candidate.virtualX+candidate.width && point.y>=candidate.virtualY && point.y<candidate.virtualY+candidate.height){
                if(!root.screen || root.screen.name!==candidate.name)root.screen=candidate;
                return;
            }
        }
    }
    function beginFloatingGeometry(kind, point) {
        if(geometryActive || (kind!=="move" && kind!=="resize") || (kind==="resize" && !expanded))return;
        geometryOriginal=JSON.parse(JSON.stringify(preferences));
        geometryKind=kind;geometryStartPoint=point;
        geometryStartX=placementX;geometryStartY=placementY;
        geometryStartWidth=width;geometryStartHeight=height;
        geometryPreviewX=placementX;geometryPreviewY=placementY;
        geometryPreviewWidth=width;geometryPreviewHeight=height;
        geometryMoved=false;geometryStatus="";geometryActive=true;
        session.cancelTimers();if(expanded)session.pinned=true;
    }
    function updateFloatingGeometry(point) {
        if(!geometryActive)return;
        const dx=point.x-geometryStartPoint.x,dy=point.y-geometryStartPoint.y;
        if(!geometryMoved && Math.abs(dx)+Math.abs(dy)<4)return;
        geometryLastDelta=Qt.point(dx,dy);
        geometryMoved=true;
        if(geometryKind==="move"){
            if (!movingLayer) screenForGeometryPoint(point);
            geometryPreviewX=boundCoordinate(geometryStartX+dx,availableScreenRect.x,availableScreenRect.width,width);
            geometryPreviewY=boundCoordinate(geometryStartY+dy,availableScreenRect.y,availableScreenRect.height,height);
        }else{
            geometryPreviewX=geometryStartX;geometryPreviewY=geometryStartY;
            const maxWidth=Math.max(1,availableScreenRect.x+availableScreenRect.width-geometryStartX-12);
            const maxHeight=Math.max(1,availableScreenRect.y+availableScreenRect.height-geometryStartY-12);
            geometryPreviewWidth=Math.max(1,Math.min(maxWidth,Math.max(420,geometryStartWidth+dx)));
            geometryPreviewHeight=Math.max(1,Math.min(maxHeight,Math.max(320,geometryStartHeight+dy)));
        }
    }
    function finishFloatingGeometry() {
        if(!geometryActive)return;
        if(!geometryMoved){geometryActive=false;return;}
        if (movingLayer) {
            const destination = Qt.point(geometryStartX + geometryLastDelta.x, geometryStartY + geometryLastDelta.y);
            screenForGeometryPoint(Qt.point(destination.x + width / 2, destination.y));
            geometryPreviewX = boundCoordinate(destination.x, availableScreenRect.x, availableScreenRect.width, width);
            geometryPreviewY = boundCoordinate(destination.y, availableScreenRect.y, availableScreenRect.height, height);
        }
        const savedWidth = geometryKind === "resize" ? geometryPreviewWidth : width;
        const draft=Object.assign({},geometryOriginal,{
            floatingCustomPosition:true,
            floatingPositionX:Math.max(0,Math.min(1000*(geometryPreviewX+savedWidth/2-availableScreenRect.x)/Math.max(1,availableScreenRect.width),1000)),
            floatingPositionY:Math.max(0,Math.min(1000*(geometryPreviewY-availableScreenRect.y)/Math.max(1,availableScreenRect.height),1000)),
            floatingScreenName:root.screen?root.screen.name:""
        });
        if(geometryKind==="resize"){
            draft.floatingCustomSize=true;
            draft.floatingExpandedWidth=Math.max(420,Math.min(3000,Math.round(geometryPreviewWidth)));
            draft.floatingExpandedHeight=Math.max(320,Math.min(2160,Math.round(geometryPreviewHeight)));
        }
        if(!backend.preferences.save(draft,geometryOriginal))geometryStatus=backend.preferences.status;
        geometryActive=false;geometryMoved=false;geometryKind="";
        updateExpandedGeometry();
    }
    function cancelFloatingGeometry() {geometryActive=false;geometryMoved=false;geometryKind="";updateExpandedGeometry();}
    property string initialPage: "shortcuts"
    property string requestedPage: ""
    onRequestedPageChanged: if(requestedPage==="home"){session.selectedTab="home";requestedPage="";}else if(backend.assistants.contains(requestedPage)){session.selectedTab=requestedPage;requestedPage="";}else if(["telegram-native","notion-native"].includes(requestedPage)){session.selectedTab=requestedPage==="telegram-native"?"telegram":"notion";requestedPage="";}else if(["spotify-web","telegram","notion"].includes(requestedPage) && backend.webAvailable){session.selectedTab=requestedPage==="telegram"?"telegram-web":requestedPage==="notion"?"notion-web":requestedPage;requestedPage="";}
    readonly property var preferences: backend.preferences.values
    readonly property int topGap: Math.min(topGapOverride >= 0 ? topGapOverride : preferences.floatingTopGap, Math.max(0, Screen.desktopAvailableHeight - 320))
    IslandColors { id: colors; settings: root.preferences; musicMode: root.expanded && session.selectedTab === "music" && !root.editing; artworkAccent: root.backend.artwork.accent }
    readonly property bool coucouStyle: preferences.interfaceStyle === "coucou"
    readonly property bool coucouAnimated: preferences.animationsEnabled && preferences.motionProfile === "coucou"
    readonly property bool surfaceAnimated: coucouAnimated || (preferences.animationsEnabled && preferences.floatingMotion === "soft")
    CoucouMotion {id:openMotion;objectName:"coucouOpenMotion";window:root;enabled:root.coucouAnimated;target:root.expanded?1:0;response:.5;damping:.72}
    CoucouMotion {id:widthMotion;window:root;enabled:root.coucouAnimated;target:root.expanded?root.heldWidth:236;response:.5;damping:.72}
    CoucouMotion {id:heightMotion;window:root;enabled:root.coucouAnimated;target:root.expanded?root.heldHeight:46;response:.5;damping:.72}
    CoucouMotion {id:radiusMotion;window:root;enabled:root.coucouAnimated;target:root.expanded?26:22;response:.5;damping:.72}
    CoucouMotion {id:bodyMotion;window:root;enabled:root.coucouAnimated;target:root.expanded?1:0;response:.4;damping:.8;delay:160;closeDuration:160;cubicIn:true}
    property alias expanded: session.opened
    property alias pinned: session.pinned
    property alias editing: session.editing
    property bool presentationDismissed: false
    property bool quitting:false
    property bool closingRequested:false
    readonly property bool visualReady: expanded
    IslandSize {
        id: surfaceSize
        settings: root.preferences
        availableWidth: root.availableScreenRect.width
        availableHeight: root.availableScreenRect.height
        screenHeight: root.Screen.height
        topGap: root.customFloatingPosition ? 0 : root.topGap
        readonly property bool resizing: root.geometryActive && root.geometryMoved && root.geometryKind === "resize"
        previewWidth: resizing ? root.geometryPreviewWidth : 0
        previewHeight: resizing ? root.geometryPreviewHeight : 0
    }
    readonly property int desiredWidth: surfaceSize.width
    readonly property int boundedExpandedHeight: surfaceSize.height
    property int heldWidth: 236
    property int heldHeight: 46
    readonly property real revealProgress: coucouAnimated?Math.max(0,Math.min(1,openMotion.value)):surfaceAnimated?expandedVisual.opacity:(expanded?1:0)
    readonly property bool presentationActive: !presentationDismissed && (expanded || (surfaceAnimated && (root.coucouAnimated?(openMotion.running || widthMotion.running || heightMotion.running || radiusMotion.running || openMotion.value>0):(floatingFade.running || floatingScale.running || expandedVisual.opacity>0))))
    property bool motionResetting:false
    function resetVisualMotion(){
        motionResetting=true;floatingFade.complete();floatingScale.complete();openMotion.jump(root.expanded?1:0);bodyMotion.jump(root.expanded?1:0);widthMotion.jump(root.expanded?root.heldWidth:236);heightMotion.jump(root.expanded?root.heldHeight:46);radiusMotion.jump(root.expanded?26:22);
        expandedVisual.opacity=Qt.binding(()=>root.coucouAnimated?Math.max(0,Math.min(1,openMotion.value*3)):root.expanded?1:0);
        expandedVisual.scale=Qt.binding(()=>root.coucouAnimated?1:root.expanded?1:0.985);
        motionResetting=false;
    }
    function updateExpandedGeometry() { if(expanded) { heldWidth = desiredWidth; heldHeight = boundedExpandedHeight; } }
    onExpandedChanged: {
        updateExpandedGeometry();
    }
    onDesiredWidthChanged: updateExpandedGeometry()
    onBoundedExpandedHeightChanged: updateExpandedGeometry()
    Component.onCompleted: {restoreFloatingScreen();updateExpandedGeometry();}
    onVisibleChanged:if(!visible)resetVisualMotion()
    onSurfaceAnimatedChanged:if(!surfaceAnimated)resetVisualMotion()
    Connections {
        target: root.backend.preferences
        function onChanged(){root.restoreFloatingScreen();root.updateExpandedGeometry();}
    }
    width: presentationActive ? heldWidth : 236
    height: presentationActive ? heldHeight : 46
    x: placementX
    y: placementY
    visible: false
    color: "transparent"
    title: "Dev Island"
    flags: Qt.FramelessWindowHint | Qt.Tool | Qt.WindowStaysOnTopHint
    Shortcut {
        sequence: "Escape"
        enabled: !content.terminalFocused && !content.webFocused && !content.nativeFocused
        onActivated: { if (root.editing) root.editing = false; else root.collapse(); }
    }
    Shortcut { sequence: "Ctrl+Q"; enabled: !content.terminalFocused && !content.webFocused && !content.nativeFocused; onActivated: root.dismiss(true) }
    onClosing:event=>{if(!quitting){event.accepted=false;root.dismiss();}}
    Connections {
        target:root.backend.sessionControl
        function onDismissRequested(){root.closingRequested=false;root.hideAfterSwitch();}
        function onQuitRequested(){root.closingRequested=false;root.quitting=true;}
        function onChanged(){
            if(root.closingRequested && !root.backend.sessionControl.busy && root.backend.sessionControl.hasError){
                root.closingRequested=false;root.expanded=true;root.pinned=true;
            }
        }
    }
    DrawerState {
        id:session
        selectedTab:root.initialPage
        canDismiss:true
        handoffOnClose:true
        active:root.visible && !root.presentationDismissed
        hovered:hover.hovered
        triggerHovered:hover.hovered && !floatingStatus.controlsHovered
        hoverEnabled:root.preferences.hoverEnabled && !root.geometryActive
        openDelay:root.preferences.openDelayMs
        closeDelay:root.preferences.closeDelayMs
        onHoverOpenRequested:{root.backend.reload();session.openHovered();}
        onPresentationCloseRequested:root.dismiss()
    }
    Connections {
        target:root.backend.jarvis
        function onWakeRequested(){
            if(!root.backend.jarvis.enabled || (root.visible && (content.keepWakeCompact || content.typingInPage)))return;
            root.presentationDismissed=false;root.show();session.selectedTab="jarvis";session.pinned=true;session.open();
        }
    }
    function collapse(){session.close();}
    function dismiss(quit=false){if(root.backend.sessionControl.busy)return;root.closingRequested=true;root.backend.sessionControl.closePresentation(quit);}
    function hideAfterSwitch() { presentationDismissed = true; session.cancelTimers(); collapse(); resetVisualMotion(); root.hide(); }
    function reveal() { presentationDismissed = false; root.show(); }
    HoverHandler {id:hover}
    Item {
        id:surface
        objectName:"islandSurface"
        width:root.width;height:root.height
        Item {
            id:expandedVisual
            objectName:"floatingExpandedVisual"
            width:root.heldWidth;height:root.heldHeight
            visible:root.presentationActive
            opacity:root.coucouAnimated?Math.max(0,Math.min(1,openMotion.value*3)):root.expanded?1:0
            scale:root.coucouAnimated?1:root.expanded?1:0.985
            transformOrigin:Item.Top
            Behavior on opacity {
                enabled:!root.coucouAnimated && root.surfaceAnimated && root.visible && !root.motionResetting
                OpacityAnimator {id:floatingFade;duration:root.expanded?180:340;easing.type:root.expanded?Easing.OutCubic:Easing.BezierSpline;easing.bezierCurve:[0.45,0,0.2,1,1,1]}
            }
            Behavior on scale {
                enabled:!root.coucouAnimated && root.surfaceAnimated && root.visible && !root.motionResetting
                ScaleAnimator {id:floatingScale;duration:root.expanded?180:340;easing.type:root.expanded?Easing.OutCubic:Easing.BezierSpline;easing.bezierCurve:[0.45,0,0.2,1,1,1]}
            }
            Item {
                id:morphShell;objectName:"coucouMorphShell"
                width:root.coucouAnimated?Math.max(1,Math.min(root.heldWidth,widthMotion.value)):root.heldWidth
                height:root.coucouAnimated?Math.max(1,Math.min(root.heldHeight,heightMotion.value)):root.heldHeight
                x:(root.heldWidth-width)/2;clip:true
                Rectangle {anchors.fill:parent;radius:root.coucouAnimated?Math.max(0,radiusMotion.value):root.coucouStyle?26:22;color:colors.background;border.width:0}
    ShortcutDrawer {
        id: content
        x: 16-(root.heldWidth-morphShell.width)/2; y: 12
        opacity:root.coucouAnimated?Math.max(0,Math.min(1,bodyMotion.value)):1
        scale:root.coucouAnimated?.97+.03*bodyMotion.value:1
        width: Math.max(0, root.heldWidth - 32)
        height: Math.max(0, root.heldHeight - 24)
        visible: root.presentationActive
        enabled: root.expanded
        backend: root.backend
        session: session
        onKeyboardActivationRequested: {session.userInteracted();root.requestActivate();}
        onLaunchRequested: entryId => { root.requestActivate(); root.backend.activate(entryId); }
        onProjectActionRequested: (entryId, action) => {
            root.requestActivate();
            if(action === "terminal") {if(root.backend.prepareProjectTerminal(entryId))session.selectedTab="terminal";}
            else root.backend.activateProject(entryId, action);
        }
    }        }
        }
        Item {
            id:compactShell
            FileDropTarget {
                anchors.fill: parent
                shelf: root.backend.fileShelf
                onShelfRequested: { session.shelfOpen = true; session.open() }
            }
            width:236;height:46
            x:preferences.floatingAlignment==="left"?0:preferences.floatingAlignment==="right"?parent.width-width:(parent.width-width)/2
            opacity:1
            visible:!root.presentationActive
            Rectangle {anchors.fill:parent;radius:22;color:colors.background;border.color:colors.border}
    Button {
        id: header
        objectName: "floatingHeaderButton"
        Accessible.id: "floatingHeaderButton"
        x: 8; y: 4
        width: parent.width - 72; height: 38
        visible: true
        enabled: !root.expanded
        opacity: 1
        contentItem: CompactStatus {
            id: floatingStatus
            desktop: desktopActivity
            activeJobs: desktopActivity.counts[0]
            jobsPercentage: desktopActivity.counts[1]
            activeNotifications: desktopActivity.counts[2]
            systemVolume: desktopActivity.volume
            objectName: "floatingCompactStatus"
            active: root.visible && !root.expanded && !root.presentationDismissed
            media: root.backend.media
            jarvis: root.backend.jarvis
            settings: root.preferences
            textColor: colors.text
        }
        palette.buttonText: colors.text
        background: Rectangle { radius: 17; color: header.hovered ? colors.hover : "transparent" }
        Accessible.name: "Open and pin Dev Island · " + floatingStatus.label
        onClicked: {
            if (floatingStatus.page) {
                session.selectedTab = floatingStatus.page
                if (floatingStatus.page === "jarvis") session.jarvisTailRequested()
            }
            root.requestActivate(); root.backend.reload(); root.pinned = true; root.expanded = true
        }
    }
    ToolButton {
        objectName: "floatingDismissButton"
        x: parent.width - 38; y: 6; width: 30; height: 34
        visible: !root.expanded
        text: "×"; palette.buttonText: colors.text
        enabled:!root.backend.sessionControl.busy
        Accessible.name: "Close Floating and return to panel"
        ToolTip.text: "Return to panel"
        ToolTip.visible: hovered
        onClicked: root.dismiss()
    }
        }
        Item {
            id:moveGrip
            objectName:"floatingMoveHandle"
            z:120
            x:root.presentationActive?(parent.width-width)/2:parent.width-63
            y:root.presentationActive?1:8
            width:root.presentationActive?72:24;height:root.presentationActive?11:30
            visible:!root.presentationActive || root.expanded
            Accessible.name:"Move Floating Island"
            Rectangle {anchors.centerIn:parent;width:root.presentationActive?38:3;height:root.presentationActive?3:16;radius:2;color:moveMouse.containsMouse || moveMouse.pressed?colors.accent:colors.muted;opacity:.65}
            MouseArea {
                id:moveMouse;anchors.fill:parent;hoverEnabled:true;preventStealing:true
                cursorShape:pressed?Qt.ClosedHandCursor:Qt.OpenHandCursor
                onPressed:mouse=>root.beginFloatingGeometry("move",mapToGlobal(mouse.x,mouse.y))
                onPositionChanged:mouse=>{if(pressed)root.updateFloatingGeometry(mapToGlobal(mouse.x,mouse.y));}
                onReleased:root.finishFloatingGeometry()
                onCanceled:root.cancelFloatingGeometry()
                ToolTip.visible:(containsMouse && !pressed) || (pressed && root.movingLayer && root.geometryMoved)
                ToolTip.delay:pressed ? 0 : 700
                ToolTip.text:pressed ? qsTr("Move to %1, %2").arg(Math.round(root.geometryPreviewX)).arg(Math.round(root.geometryPreviewY))
                                     : root.geometryStatus || "Drag to move Island"
            }
        }
        Item {
            id:resizeGrip;objectName:"floatingResizeHandle";z:120
            x:parent.width-32;y:parent.height-32;width:24;height:24
            visible:root.expanded && ((root.geometryActive && root.geometryKind==="resize") || (!root.surfaceAnimated || (root.revealProgress>.995 && (!root.coucouAnimated || (!widthMotion.running && !heightMotion.running)))))
            Accessible.name:"Resize Floating Island"
            Canvas {
                anchors.fill:parent
                property color gripColor:resizeMouse.containsMouse || resizeMouse.pressed?colors.accent:colors.muted
                onGripColorChanged:requestPaint()
                onPaint:{const ctx=getContext("2d");ctx.clearRect(0,0,width,height);ctx.strokeStyle=gripColor;ctx.lineWidth=1.5;for(let i=0;i<3;++i){ctx.beginPath();ctx.moveTo(6+i*5,20);ctx.lineTo(20,6+i*5);ctx.stroke();}}
            }
            MouseArea {
                id:resizeMouse;anchors.fill:parent;hoverEnabled:true;preventStealing:true;cursorShape:Qt.SizeFDiagCursor
                onPressed:mouse=>root.beginFloatingGeometry("resize",mapToGlobal(mouse.x,mouse.y))
                onPositionChanged:mouse=>{if(pressed)root.updateFloatingGeometry(mapToGlobal(mouse.x,mouse.y));}
                onReleased:root.finishFloatingGeometry()
                onCanceled:root.cancelFloatingGeometry()
                ToolTip.visible:containsMouse && !pressed
                ToolTip.delay:700
                ToolTip.text:root.geometryStatus || "Drag to resize Island"
            }
        }
    }
}
