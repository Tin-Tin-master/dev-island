import QtQuick
import org.kde.kirigami as Kirigami
import QtQuick.Window
import QtQuick.Layouts
import QtQuick.Controls as QQC2
import org.kde.plasma.plasmoid
import org.kde.plasma.core as PlasmaCore
import org.kde.taskmanager as TaskManager
import "backend" as Island
import org.kde.notificationmanager as NotificationManager
import "PanelDiscovery.js" as PanelDiscovery

PlasmoidItem {
    id: root
    preferredRepresentation: compactRepresentation
    activationTogglesExpanded: false
    Plasmoid.icon: "applications-development"
    // Keep a usable return control in the native bar even while Floating owns
    // the expanded interface. A mode selection must never hide every entry point.
    Plasmoid.status: root.drawerOpen ? PlasmaCore.Types.AcceptingInputStatus : PlasmaCore.Types.ActiveStatus
    readonly property bool panelActive: islandBackend.modeState.mode === "panel" && islandBackend.modeState.panelId === Plasmoid.containment.id
    onPanelActiveChanged: { if(!panelActive) {closeDrawer();expanded=false;} else {Qt.callLater(findPanel);Qt.callLater(openStartupMenu);} }
    toolTipMainText: drawerOpen ? "" : "Dev Island · full panel"
    toolTipSubText: drawerOpen ? "" : !compatible ? attachStatus : !panelActive ? "Return to this panel"
        : (compactRepresentationItem && compactRepresentationItem.statusLabel) || "Open Dev Island"

    property Item nativeRow: null
    property Item nativeGrid: null
    property var nativeWindow: root.Window.window
    readonly property int nativeHeight: Plasmoid.configuration.originalPanelHeight >= 16 && Plasmoid.configuration.originalPanelHeight <= 256 ? Plasmoid.configuration.originalPanelHeight : 44
    property alias drawerOpen: drawerSession.opened
    property alias pinned: drawerSession.pinned
    property int attachAttempts: 0
    property bool keyboardOwned: false
    property bool startupMenuPending:true
    property string attachStatus: "Finding the native top panel…"
    readonly property bool compatible: nativeRow !== null && nativeGrid !== null && islandBackend.supportsPanelWindow(nativeWindow)
    onCompatibleChanged:Qt.callLater(openStartupMenu)
    readonly property bool editing: Plasmoid.userConfiguring || Plasmoid.containment.corona.editMode
    readonly property bool nativePopupOpen: {
        if (!nativeRow) return false;
        const applets = nativeRow.plasmoid.applets;
        for (let i = 0; i < applets.length; ++i) {
            if (applets[i].id === Plasmoid.id) continue;
            const item = nativeRow.itemFor(applets[i]);
            if (PanelDiscovery.isExpandedPopup(item)) return true;
        }
        return false;
    }

    Island.DesktopActivity {
        id: desktopActivity
        readonly property bool ownsFeed: (islandBackend.modeState.panelId || islandBackend.modeState.lastPanelId) === Plasmoid.containment.id
        powerMonitoring: root.panelActive && root.preferences.compactPower !== false
        headphoneMonitoring: root.panelActive && root.preferences.compactHeadphones !== false
        onOwnsFeedChanged: publish(ownsFeed)
        Component.onCompleted: publish(ownsFeed)
        Component.onDestruction: publish(false)
    }
    NotificationManager.Notifications {
        id: activityModel
        showJobs: desktopActivity.ownsFeed && root.preferences.compactJobs !== false
        showNotifications: desktopActivity.ownsFeed && root.preferences.compactNotifications !== false
        function publishCounts() {
            desktopActivity.update(activeJobsCount, jobsPercentage, activeNotificationsCount)
        }
        onActiveJobsCountChanged: publishCounts()
        onJobsPercentageChanged: publishCounts()
        onActiveNotificationsCountChanged: publishCounts()
        Component.onCompleted: publishCounts()
    }
    Island.PanelBackend { id: islandBackend }
    readonly property bool returnReady: compatible && nativeGrid.height > 0 && nativeGrid.width > 0 && nativeRow.height > 0 && !editing && root.visible && !host.resetting
    onReturnReadyChanged: Qt.callLater(publishReadiness)
    function publishReadiness() { islandBackend.sessionControl.setPanelReady(Plasmoid.containment.id, returnReady); }
    readonly property var preferences: islandBackend.preferences.values
    readonly property var panelPalette: ({window: root.Kirigami.Theme.backgroundColor, windowText: root.Kirigami.Theme.textColor, base: root.Kirigami.Theme.alternateBackgroundColor})
    IslandColors { id: colors; platformPalette: root.panelPalette; settings: root.preferences; musicMode: root.drawerOpen && drawerSession.selectedTab === "music" && !drawerSession.editing; artworkAccent: islandBackend.artwork.accent }
    Connections {
        target: islandBackend
        function onActivationFailed() { drawerSession.pendingActivation = false; }
    }
    Connections {
        target: islandBackend.modeState
        function onChanged() {
            if (!root.panelActive) return;
            // Re-enabling an already selected panel is also a recovery action.
            // Drop temporary bindings before accepting its canonical height.
            host.resetting = true;
            root.closeDrawer();
            Qt.callLater(function() { host.resetting = false; });
        }
    }
    DrawerState {
        id: drawerSession
        active:root.panelActive
        openAllowed:root.compatible && !root.editing
        hoverEnabled:root.preferences.hoverEnabled
        openDelay:root.preferences.openDelayMs
        onHoverOpenRequested:root.openDrawer(true)
        handoffOnClose:true
        onPresentationCloseRequested:islandBackend.sessionControl.closePresentation()
        hovered: host.hovered
        popupOpen: root.nativePopupOpen
        closeDelay: root.preferences.closeDelayMs
    }
    PanelVisibilityLease {
        containment: Plasmoid.containment
        active: host.visibilityLeaseActive && root.panelActive && !root.editing
        holdStatus: PlasmaCore.Types.NeedsAttentionStatus
        restoreAllowed: !root.nativePopupOpen
    }
    PanelKeyboardLease {
        id: keyboardLease
        containment: Plasmoid.containment
        acceptingStatus: PlasmaCore.Types.AcceptingInputStatus
        active: root.keyboardOwned && root.panelActive && root.drawerOpen && !root.editing
        suspended: root.nativePopupOpen
    }

    function findPanel() {
        if (Plasmoid.location !== PlasmaCore.Types.TopEdge || !islandBackend.supportsPanelWindow(nativeWindow)) {
            attachStatus = "This prototype requires a native top panel on Plasma 6.6.";
            return;
        }
        const item = PanelDiscovery.findNativeRow(root.parent, Plasmoid.containment);
        const grid = item ? PanelDiscovery.findNativeLayout(root.parent, item) : null;
        if (item && grid) {
            nativeRow = item;
            nativeGrid = grid;
            expanded = false;
            attachStatus = "Native panel attached";
            return;
        }
        attachStatus = attachAttempts < 20 ? "Waiting for the native panel layout…"
            : "Native panel not found. Click Retry after leaving Plasma Edit Mode.";
    }
    function openDrawer(fromHover=false) {
        if (!panelActive || !compatible || editing) return;
        if(fromHover)drawerSession.openHovered();else drawerSession.open();
    }
    function openStartupMenu(){
        if(!startupMenuPending || !panelActive || !compatible || editing)return;
        startupMenuPending=false;
        if(preferences.startupOpenMain===false)return;
        drawerSession.selectedTab="home";
        drawerSession.pinned=true;
        openDrawer();
    }
    function activateDrawer() {
        if (!compatible) { expanded = !expanded; return; }
        if (!panelActive) {
            if (islandBackend.activatePanel(Plasmoid.containment.id)) Qt.callLater(openDrawer);
        } else if (drawerOpen) closeDrawer();
        else openDrawer();
    }
    function requestDrawerKeyboard() {
        if(!panelActive || !drawerOpen || editing)return;
        // PanelView gates Wayland keyboard interactivity on the CONTAINMENT
        // status. An applet status alone does not reacquire a lost panel focus.
        keyboardOwned=true;
        keyboardLease.update();
        if(nativeWindow)nativeWindow.requestActivate();
    }
    function releaseDrawerKeyboard() {
        keyboardOwned=false;
        keyboardLease.update();
    }
    onDrawerOpenChanged: if(!drawerOpen)releaseDrawerKeyboard()
    function closeDrawer() { drawerSession.close(); releaseDrawerKeyboard(); }
    function launch(id, action = "") {
        if(action === "terminal") {if(islandBackend.prepareProjectTerminal(id))drawerSession.selectedTab="terminal";return;}
        drawerSession.pendingActivation = true;
        const accepted = action ? islandBackend.activateProject(id, action) : islandBackend.activate(id);
        if (!accepted) drawerSession.pendingActivation = false;
    }

    onParentChanged: Qt.callLater(findPanel)
    onEditingChanged: {
        closeDrawer();
    }
    Plasmoid.onLocationChanged: { closeDrawer(); nativeRow = null; nativeGrid = null; attachAttempts = 0; Qt.callLater(findPanel); }
    Plasmoid.onActivated: activateDrawer()
    Component.onCompleted: { Qt.callLater(findPanel); Qt.callLater(publishReadiness);Qt.callLater(openStartupMenu); }
    Component.onDestruction: {islandBackend.sessionControl.setPanelReady(0, false);releaseDrawerKeyboard();host.release();}
    Timer {
        interval: 300
        running: !root.compatible && root.attachAttempts < 20
        repeat: true
        onTriggered: { root.attachAttempts++; root.findPanel(); }
    }
    TaskManager.TasksModel {
        // A successful launch request is not proof that a window is ready. Keep
        // the drawer until focus actually changes, or the user leaves/closes it.
        onActiveTaskChanged: {
            drawerSession.windowActivated();
        }
    }

    IslandSize {
        id: surfaceSize
        settings: root.preferences
        availableWidth: root.Screen.desktopAvailableWidth
        // Expanding PanelView changes its own work-area reservation.
        property int compactAvailableHeight: 0
        Binding on compactAvailableHeight {
            value: root.Screen.desktopAvailableHeight
            when: !host.layoutLeaseActive
            restoreMode: Binding.RestoreNone
        }
        availableHeight: compactAvailableHeight || root.Screen.height
        screenHeight: root.Screen.height
        topGap: root.preferences.floatingCustomPosition ? 0 : root.preferences.floatingTopGap
    }
    PanelHost {
        id: host
        containment: root.nativeRow
        appletLayout: root.nativeGrid
        panelWindow: root.nativeWindow
        barHeight: root.nativeHeight
        onCompactThicknessChangedByPlasma: value => Plasmoid.configuration.originalPanelHeight = value
        onCompactBackgroundTapped: root.openDrawer()
        attached: root.panelActive && root.compatible && !root.editing
        animationsEnabled: root.preferences.animationsEnabled
        motionStyle: root.preferences.motionStyle || "minimal"
        coucouMotion: root.preferences.motionProfile === "coucou"
        backgroundColor: colors.background
        borderColor: colors.border
        opened: root.drawerOpen
        hideNativePanel:root.preferences.mainHideNativePanel===true
        nativePopupOpen:root.nativePopupOpen
        noBackgroundHint: PlasmaCore.Types.NoBackground
        targetWidth: surfaceSize.width
        targetDrawerHeight: Math.max(1, surfaceSize.height - barHeight)
        drawer: Component {
            ShortcutDrawer {
                platformPalette: root.panelPalette
                font.family: root.Kirigami.Theme.defaultFont.family
                nativeAppletLayout:root.nativeGrid
                nativeStripHeight:host.hideNativePanel?0:host.nativeBarHeight+12
                backend: islandBackend
                session: drawerSession
                onKeyboardActivationRequested: root.requestDrawerKeyboard()
                onLaunchRequested: entryId => root.launch(entryId)
                onProjectActionRequested: (entryId, action) => root.launch(entryId, action)
            }
        }
    }

    compactRepresentation: Item {
        readonly property string statusLabel: compactStatus.label
        id: compactButton
        objectName: "panelCompactButton"
        Accessible.id: "panelCompactButton"
        FileDropTarget {
            anchors.fill: parent
            enabled: root.panelActive && root.compatible && !root.editing
            shelf: islandBackend.fileShelf
            onShelfRequested: { drawerSession.shelfOpen = true; root.openDrawer() }
        }
        // Let Plasma own the row height and scale the compact readout to that bar.
        Layout.minimumWidth: Math.min(88, 3 * root.nativeHeight)
        Layout.preferredWidth: host.compactControlWidth
        Layout.fillHeight: true
        HoverHandler { id: compactHover }
        Binding {
            target: drawerSession
            property: "triggerHovered"
            value: compactHover.hovered && !compactStatus.controlsHovered
            restoreMode: Binding.RestoreNone
        }
        MouseArea {
            anchors.fill: parent
            onClicked: compactButton.activateStatus()
        }
        Component.onDestruction: drawerSession.triggerHovered = false

        CompactStatus {
            id: compactStatus
            desktop: desktopActivity
            activeJobs: desktopActivity.counts[0]
            jobsPercentage: desktopActivity.counts[1]
            activeNotifications: desktopActivity.counts[2]
            systemVolume: desktopActivity.volume
            objectName: "panelCompactStatus"
            anchors.fill: parent
            active: root.panelActive && !root.drawerOpen
            fallbackText: root.drawerOpen ? "⌃" : "Dev Island"
            media: islandBackend.media
            jarvis: islandBackend.jarvis
            settings: root.preferences
            statusFont: root.Kirigami.Theme.defaultFont
            textColor: root.Kirigami.Theme.textColor
        }
        Accessible.role: Accessible.Button
        Accessible.name: "Dev Island · " + compactStatus.label
        function activateStatus() {
            if (compactStatus.page) {
                drawerSession.selectedTab = compactStatus.page
                drawerSession.pinned = true
                if (compactStatus.page === "jarvis") drawerSession.jarvisTailRequested()
            }
            root.activateDrawer()
        }
        Accessible.onPressAction: activateStatus()
    }
    fullRepresentation: ColumnLayout {
        Layout.minimumWidth: 340
        Layout.minimumHeight: 120
        QQC2.Label {
            Layout.fillWidth: true
            text: root.attachStatus
            wrapMode: Text.Wrap
            padding: 12
        }
        IslandButton {
            text: "Retry"
            onClicked: { root.attachAttempts = 0; root.findPanel(); if (root.compatible) root.openDrawer(); }
        }
        IslandButton { text: "Switch to Floating"; onClicked: islandBackend.sessionControl.openFloating() }
    }
}
