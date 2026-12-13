import QtQuick
import QtQuick.Window
import QtQuick.Layouts
import QtQml.Models
import DevIslandFeaturesV0350 1.0

// All changes are temporary bindings. The existing containment and its applets
// stay in the same window, with the same QObject parents, IDs and configuration.
// Releasing this object restores the original margin, hints and thickness.
Item {
    id: host
    required property Item containment
    required property Item appletLayout
    required property var panelWindow
    required property int barHeight
    // Keep the original 124px slot on the 44px bar. A fit-to-content Plasma
    // panel grows or shrinks if an applet changes its preferred width.
    readonly property int compactControlWidth: Math.max(96, Math.min(208, Math.round(124 * barHeight / 44)))
    property bool attached: false
    property bool resetting: false
    property bool opened: false
    property bool hideNativePanel:false
    property bool nativePopupOpen:false
    property bool animationsEnabled: true
    property string motionStyle: "minimal"
    property bool coucouMotion:false
    readonly property bool surfaceAnimated: animationsEnabled && (coucouMotion || motionStyle !== "minimal")
    readonly property real revealProgress:surfaceAnimated?Math.max(0,Math.min(1,panelMotion.value)):1
    // Wayland configure and the asynchronous drawer loader can take several
    // frames. Start the reveal only once that expanded surface can be painted.
    CoucouMotion {
        id: panelMotion
        objectName: "panelCoucouMotion"
        window: host.Window.window
        enabled: host.surfaceAnimated && host.integrated
        target: host.opened && host.integrated && host.surfaceShown ? 1 : 0
        response: host.coucouMotion ? 0.4 : 0.3
        damping: 1
        closeDuration: host.coucouMotion ? 260 : 190
        onRunningChanged: if (!running && !host.opened) host.finishClosed()
    }
    property color backgroundColor: "#111b23"
    property color borderColor: "#42776e"
    property real targetWidth: parent ? parent.width : 0
    property int targetDrawerHeight: 240
    property int noBackgroundHint: 0
    property Component drawer
    property real originalBottomMargin: 0
    property bool marginCaptured: false
    property bool geometryOwned: false
    property Item capturedArea: null
    readonly property bool integrated: attached && marginCaptured && !resetting
    readonly property bool geometryActive: integrated && presented
    // A thickness request is not a committed Wayland surface. Preserve paint
    // and applet-height bindings until collapsed frames have been submitted.
    readonly property var surfaceWindow: host.Window.window
    property bool retiring: false
    property real collapsedSurfaceHeight: barHeight
    property int collapsedPaints: 0
    readonly property bool layoutLeaseActive: integrated && (presented || retiring)
    // Instant mode releases its auto-hide hold immediately, while the paint
    // lease can still wait for Wayland's final collapsed surface commit.
    readonly property bool visibilityLeaseActive:integrated && (presented || (surfaceAnimated && retiring))
    // Plasma can change the panel thickness in Edit Mode after installation.
    // Only sample a compact PanelView. Its temporary expanded request must
    // never become the recovery height saved in the applet configuration.
    signal compactThicknessChangedByPlasma(int thickness)
    function rememberCompactThickness() {
        if (!attached || layoutLeaseActive || geometryOwned || !panelWindow) return;
        const thickness = panelWindow.thickness;
        if (Number.isInteger(thickness) && thickness >= 16 && thickness <= 256 && thickness !== barHeight)
            compactThicknessChangedByPlasma(thickness);
    }
    Connections {
        target: host.panelWindow
        ignoreUnknownSignals: true
        function onThicknessChanged() { host.rememberCompactThickness(); }
    }
    function captureCollapsedSurface() {
        if(presented || retiring || !surfaceWindow)return;
        if(surfaceWindow.height>0 && surfaceWindow.height<=barHeight+128){
            collapsedSurfaceHeight=surfaceWindow.height;
        }
    }
    function cancelRetirement(){retiring=false;collapsedPaints=0;}
    function surfaceIsCollapsed() {
        // Floating/shadow margins can change while the drawer is open. The
        // native surface need not have exactly the installer-recorded thickness.
        const compactLimit=barHeight+Math.min(128,Math.max(0,targetDrawerHeight/2));
        return surfaceWindow && surfaceWindow.height>0 && surfaceWindow.height<=compactLimit
            && panelWindow && panelWindow.thickness<=barHeight+1;
    }
    function observeSurface() {
        if(!retiring || !surfaceWindow)return;
        collapsedPaints=0;
        if(surfaceIsCollapsed()){
            collapsedSurfaceHeight=surfaceWindow.height;
            if(!surfaceWindow.visible)cancelRetirement();
            else surfaceWindow.update();
        }
    }
    function submittedCollapsedFrame() {
        if(!retiring || opened || presented || !surfaceWindow || !surfaceIsCollapsed() || Math.abs(surfaceWindow.height-collapsedSurfaceHeight)>1)return;
        // A queued swap may describe the last expanded frame. Keep one more
        // submitted collapsed frame before making the native SVG visible again.
        if(++collapsedPaints<2){surfaceWindow.update();return;}
        cancelRetirement();
    }
    Connections {
        target:host.surfaceWindow
        enabled:host.retiring
        function onHeightChanged(){Qt.callLater(host.observeSurface);}
        function onVisibleChanged(){Qt.callLater(host.observeSurface);}
        function onFrameSwapped(){host.submittedCollapsedFrame();}
    }
    readonly property bool hovered: surfaceHover.hovered || panelHover.hovered || drawerHover.hovered
    readonly property real nativeBarHeight: Math.max(1, barHeight - (containment ? containment.anchors.topMargin + containment.anchors.bottomMargin : 0))
    readonly property Item dropArea: appletLayout ? appletLayout.parent : null
    readonly property Item maskOwner: {
        // This belongs to desktoppackage/views/Panel.qml, not the applet row.
        // Check its containment identity before borrowing the input region.
        let item = containment ? containment.parent : null;
        for (let depth = 0; item && depth < 64; item = item.parent, ++depth) {
            if ("panelMask" in item && "floatingTranslucentItemOffset" in item
                    && "containment" in item && item.containment === host.containment) return item;
        }
        return null;
    }
    readonly property Item nativeFocusIndicator: {
        // Plasma's Panel.qml paints its tabbar focus SVG independently of
        // backgroundHints. On an expanded surface it becomes a tall grey rim.
        // Identify only that direct shell child, never a native applet frame.
        if(!maskOwner)return null;
        for(const child of maskOwner.children)
            if("imagePath" in child && child.imagePath==="widgets/tabbar" && "prefix" in child)return child;
        return null;
    }
    property bool complete: false
    property bool presented: false
    property bool transferReady: false
    property bool surfaceShown: false
    property Item capturedGrid: null
    property bool gridPrepared: false
    readonly property real drawerExtent: geometryActive ? targetDrawerHeight : 0
    signal compactBackgroundTapped()
    function emptyBarAt(point) {
        if (!appletLayout || !containment) return false;
        for (const child of appletLayout.children) {
            if (!child.visible || child.isAppletContainer !== true) continue;
            // Plasma extends each applet's hit area to the edge of the panel.
            const x = child.mapFromItem(containment, point.x, point.y).x;
            if (x >= 0 && x < child.width) return false;
        }
        return true;
    }
    TapHandler {
        parent: host.containment
        enabled: host.integrated && !host.layoutLeaseActive && !host.nativePopupOpen
        acceptedButtons: Qt.LeftButton
        onTapped: eventPoint => { if (host.emptyBarAt(eventPoint.position)) host.compactBackgroundTapped(); }
    }
    readonly property Item widgetsSlot: drawerLoader.item ? drawerLoader.item.nativeWidgetsSlot : null
    property NativeRowTransfer rowShift: NativeRowTransfer {
        item:host.appletLayout
        active:host.geometryActive && host.transferReady && host.gridPrepared
        offset: host.widgetsSlot && host.appletLayout && host.dropArea
            ? ( host.y + drawerLoader.y + host.widgetsSlot.parent.y + host.widgetsSlot.y
              + (host.widgetsSlot.height-host.appletLayout.height)/2
              - host.containment.y-host.dropArea.y-host.appletLayout.y) * host.revealProgress : 0
    }
    function captureGrid() {
        if(capturedGrid===appletLayout && gridPrepared)return;
        gridPrepared=false;capturedGrid=appletLayout;
        gridPrepared=appletLayout!==null;
    }
    function appletRank(item) {
        if(!appletLayout)return 0;
        return Array.from(appletLayout.children).filter(child=>child.isAppletContainer===true)
            .sort((a,b)=>a.x-b.x).indexOf(item);
    }
    function finishClosed(){
        if(presented && integrated && surfaceWindow){retiring=true;collapsedPaints=0;}
        surfaceShown=false;transferReady=false;presented=false;
        if(retiring)Qt.callLater(observeSurface);
    }
    function syncPresentation() {
        if(!complete)return;
        if(!integrated){cancelRetirement();finishClosed();return;}
        if(opened){
            rememberCompactThickness();
            captureCollapsedSurface();
            presented=true;cancelRetirement();
            showReadySurface();
        } else if(presented){
            if(host.surfaceAnimated && (panelMotion.running || panelMotion.value>0))return;
            finishClosed();
        }
    }
    onOpenedChanged: syncPresentation()
    onIntegratedChanged: syncPresentation()
    onAppletLayoutChanged: captureGrid()
    readonly property bool expandedSurfaceReady: geometryActive && opened && drawerLoader.item !== null
        && surfaceWindow !== null && surfaceWindow.height >= barHeight + targetDrawerHeight
        && (hideNativePanel || (widgetsSlot !== null && widgetsSlot.height > 0))
    function showReadySurface() {
        if (!expandedSurfaceReady) return;
        transferReady = !hideNativePanel;
        surfaceShown = true;
    }
    onExpandedSurfaceReadyChanged: if (expandedSurfaceReady) showReadySurface()
    onHideNativePanelChanged: {
        transferReady = false;
        showReadySurface();
    }
    function restoreCollapsedGeometry() {
        if (!geometryActive && panelWindow && (geometryOwned || panelWindow.thickness > 256)) {
            // A Binding restores the value it captured, which may itself be
            // expanded after an older host or a shell restart. Restore the
            // recorded collapsed height on mode detach as well as destruction.
            panelWindow.thickness = barHeight;
            geometryOwned = false;
        }
    }
    onGeometryActiveChanged: {
        if (geometryActive) geometryOwned = true;
        else Qt.callLater(restoreCollapsedGeometry);
    }
    onAttachedChanged: if (attached) { rememberCompactThickness(); Qt.callLater(restoreCollapsedGeometry); }

    function captureMargin() {
        // Do not recapture our own temporary value during component completion.
        if (marginCaptured && capturedArea === dropArea) return;
        marginCaptured = false;
        capturedArea = dropArea;
        if (dropArea) {
            let margin = dropArea.anchors.bottomMargin;
            // A drawer-sized margin in a collapsed bar makes the native grid
            // negative. It can outlive an older plugin in the running shell.
            // Normalize it before a Binding captures its restore value.
            if (!Number.isFinite(margin) || Math.abs(margin) >= barHeight) {
                margin = 0;
                dropArea.anchors.bottomMargin = 0;
            }
            originalBottomMargin = margin;
            marginCaptured = true;
        }
    }
    onDropAreaChanged: captureMargin()
    Component.onCompleted: { complete=true;rememberCompactThickness();captureMargin();captureGrid();syncPresentation();Qt.callLater(restoreCollapsedGeometry); }

    // Binding objects restore on a when:true -> false transition. Destruction
    // alone is insufficient, so release while the binding targets still live.
    function release() {
        attached = false;
        opened = false;
        // PanelView persists thickness. If a previous shell crash saved an
        // expanded value, restore the installer-recorded collapsed height.
        restoreCollapsedGeometry();
    }
    Component.onDestruction: release()

    parent: containment ? containment.parent : null
    x: parent ? Math.round((parent.width - width) / 2) : 0
    y: 0
    width: parent ? Math.min(targetWidth, parent.width) : 0
    height: barHeight + targetDrawerHeight
    visible: geometryActive
    // Content sits above the native containment; the separate backdrop stays
    // below it. The transparent header does not intercept native widget input.
    z: containment ? containment.z + 1 : 1

    Binding {
        target:host.nativeFocusIndicator
        property:"opacity"
        value:0
        when:host.layoutLeaseActive && host.nativeFocusIndicator!==null
        restoreMode:Binding.RestoreBindingOrValue
    }
    // Keep the native widgets visible while KWin configures the larger
    // surface, then fade them into the drawer using the same frame progress.
    readonly property Item rowToFade: hideNativePanel && layoutLeaseActive ? appletLayout : null
    property Item fadingRow: null
    property real compactRowOpacity: 1
    onRowToFadeChanged: {
        fadingRow = null;
        if (rowToFade) {
            compactRowOpacity = rowToFade.opacity;
            fadingRow = rowToFade;
        }
    }
    Binding {
        target: host.fadingRow
        property: "opacity"
        value: host.surfaceAnimated ? host.compactRowOpacity * (1 - host.revealProgress) : 0
        when: host.fadingRow !== null
        restoreMode: Binding.RestoreBindingOrValue
    }
    Binding {
        target:host.appletLayout
        property:"enabled"
        value:false
        when:host.hideNativePanel && host.layoutLeaseActive && !host.nativePopupOpen
        restoreMode:Binding.RestoreBindingOrValue
    }
    Binding {
        target: host.maskOwner
        property: "panelMask"
        // NoBackground can leave the SVG's old bar-sized mask cached. Painting
        // a larger window does not enlarge its Wayland input region. A QRectF
        // selects PanelView::updateMask's full-window fallback, and changes on
        // actual surface resize so an asynchronous Wayland configure refreshes
        // the input region too. Restore the native SVG binding on close/detach.
        value: host.parent && host.width < host.parent.width
            ? host.rowShift.inputRegion(Qt.rect(host.mapToItem(null, 0, 0).x - host.maskOwner.floatingTranslucentItemOffset.x,
                host.mapToItem(null, 0, 0).y - host.maskOwner.floatingTranslucentItemOffset.y, host.width, host.height))
            : Qt.rect(0, 0, host.Window.window ? host.Window.window.width : host.width,
                        host.Window.window ? host.Window.window.height : host.height)
        when: host.geometryActive && host.maskOwner !== null
        restoreMode: Binding.RestoreBindingOrValue
    }
    Binding {
        target: host.dropArea ? host.dropArea.anchors : null
        // Keep the CONTAINMENT full-height for PanelView hit testing. Only
        // reserve space in its child layout: PanelView otherwise remaps drawer
        // clicks to the native row (its Fitts-law margin handling).
        property: "bottomMargin"
        value: host.originalBottomMargin + Math.min(host.targetDrawerHeight,
            Math.max(0, host.containment ? host.containment.height - host.nativeBarHeight : 0))
        when: host.geometryActive
        restoreMode: Binding.RestoreBindingOrValue
    }
    Binding {
        target: host.dropArea ? host.dropArea.anchors : null
        property: "leftMargin"
        value: host.x + 14
        when: host.geometryActive && host.x > 0
        restoreMode: Binding.RestoreBindingOrValue
    }
    Binding {
        target: host.dropArea ? host.dropArea.anchors : null
        property: "rightMargin"
        value: host.x + 14
        when: host.geometryActive && host.x > 0
        restoreMode: Binding.RestoreBindingOrValue
    }
    // Release drawer-sized margins before asking PanelView to shrink. While
    // the old surface is still on screen, keep only its native row compact.
    Binding {
        target: host.appletLayout
        property: "height"
        value: Math.max(1, host.nativeBarHeight - host.originalBottomMargin - (host.dropArea ? host.dropArea.anchors.topMargin : 0))
        when: host.integrated && host.retiring && !host.presented
        restoreMode: Binding.RestoreBindingOrValue
    }
    Binding {
        // Panel.qml calculates the Wayland surface length from these hints.
        // Lend the chosen open width even when the collapsed fit-to-content
        // bar is narrower. Plasma takes back both bindings on close.
        target: host.containment ? host.containment.Layout : null
        property: "fillWidth"
        value: false
        when: host.geometryActive
        restoreMode: Binding.RestoreBindingOrValue
    }
    Binding {
        target: host.containment ? host.containment.Layout : null
        property: "preferredWidth"
        value: host.targetWidth
        when: host.geometryActive
        restoreMode: Binding.RestoreBindingOrValue
    }
    Binding {
        target: host.panelWindow
        property: "thickness"
        value: host.barHeight + host.targetDrawerHeight
        when: host.geometryActive
        restoreMode: Binding.RestoreBindingOrValue
    }
    Binding {
        target: host.containment ? host.containment.plasmoid : null
        property: "backgroundHints"
        value: host.noBackgroundHint
        when: host.layoutLeaseActive
        restoreMode: Binding.RestoreBindingOrValue
    }

    Binding {
        target: host.dropArea
        property: "clip"
        value: false
        when: host.layoutLeaseActive
        restoreMode: Binding.RestoreBindingOrValue
    }
    Instantiator {
        model: host.appletLayout ? host.appletLayout.children : []
        delegate: NativeAppletReveal {panelHost:host}
    }
    Rectangle {
        id: backdrop
        parent: host.parent
        x: host.x; y: host.y; width: host.width
        height: host.barHeight + (host.geometryActive && host.surfaceShown ? host.targetDrawerHeight * host.revealProgress : 0)
        visible: host.layoutLeaseActive
        z: host.containment ? host.containment.z - 1 : -1
        color: host.backgroundColor; border.color: host.borderColor; border.width: 0; radius: 22
    }
    HoverHandler {id:surfaceHover;blocking:false}
    HoverHandler {id:panelHover;parent:host.containment;blocking:false}
    Item {
        id: drawerArea
        objectName:"panelDrawerClip"
        width:parent.width;height:host.surfaceAnimated?host.barHeight+host.targetDrawerHeight*host.revealProgress:parent.height
        clip:host.surfaceAnimated
        opacity:host.surfaceShown?host.revealProgress:0
        HoverHandler {id:drawerHover;blocking:false}
        Loader {
            id: drawerLoader
            objectName: "nativeDrawerLoader"
            // Clip the reveal without relaying out every card/web view on each
            // frame; the content keeps the final expanded size throughout.
            x:14;y:14;width:Math.max(0,parent.width-28);height:Math.max(0,host.height-28)
            sourceComponent:host.drawer
            asynchronous:true
            active:host.integrated
        }
    }
}
