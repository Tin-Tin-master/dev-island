import QtQuick
import QtQuick.Window
import QtQuick.Layouts
import QtQuick.Controls.Basic as QQC2
import DevIslandFeaturesV0350 1.0

QQC2.Control {
    id: drawer
    objectName: "shortcutDrawer"
    required property var backend
    required property var session
    readonly property var sessionActions:"sessionControl" in backend ? backend.sessionControl : null
    readonly property var assistantController: "assistants" in backend ? backend.assistants : null
    readonly property bool presentationBusy:sessionActions ? sessionActions.busy : false
    readonly property bool dashboardLayout: width >= 760 && height >= 400
    readonly property string activeTab: session.selectedTab
    readonly property var jarvisController:"jarvis" in backend ? backend.jarvis : null
    readonly property bool jarvisEnabled:!!jarvisController && appearance.jarvisEnabled===true
    readonly property bool lowMemory: appearance.webMemoryMode === "low-memory"
    // Only explicitly selected low-memory mode retires idle non-media pages.
    // Profile data belongs to the session and survives destruction of this view.
    component IdleWebRelease: Timer {
        id:idleRelease
        required property var pageLoader
        property bool eligible: true
        property bool stoppingOwnedSession: false
        readonly property var ownedSession:pageLoader && pageLoader.item && "session" in pageLoader.item ? pageLoader.item.session : null
        interval: 60000
        repeat: false
        readonly property bool accountHeld:!!pageLoader && !!pageLoader.item && (("accountWindowOpen" in pageLoader.item && pageLoader.item.accountWindowOpen) || ("accountWindowBusy" in pageLoader.item && pageLoader.item.accountWindowBusy))
        running: drawer.lowMemory && eligible && !accountHeld && !stoppingOwnedSession && !!pageLoader && !pageLoader.visible && !!pageLoader.source.toString()
        function completeRetirement(){
            if(!stoppingOwnedSession)return;
            if(!drawer.lowMemory || !eligible || accountHeld || !pageLoader || pageLoader.visible){stoppingOwnedSession=false;return;}
            if(ownedSession && ownedSession.running)return;
            stoppingOwnedSession=false;
            Qt.callLater(()=>{
                if(drawer.lowMemory && eligible && !accountHeld && pageLoader && !pageLoader.visible && (!ownedSession || !ownedSession.running))pageLoader.source="";
            });
        }
        onTriggered:{
            if(!drawer.lowMemory || !eligible || accountHeld || !pageLoader || pageLoader.visible)return;
            // Keep the private Wayland compositor alive until the owned client
            // has handled its normal close and flushed its persistent profile.
            if(ownedSession && ownedSession.running && ownedSession.stop){
                stoppingOwnedSession=true;ownedSession.stop();completeRetirement();
            }else pageLoader.source="";
        }
        onAccountHeldChanged:completeRetirement()
        readonly property Connections sessionChanges: Connections {target:idleRelease.ownedSession;ignoreUnknownSignals:true;function onChanged(){idleRelease.completeRetirement();}}
        readonly property Connections loaderChanges: Connections {target:idleRelease.pageLoader;function onVisibleChanged(){idleRelease.completeRetirement();}}
        readonly property Connections memoryChanges: Connections {target:drawer;function onLowMemoryChanged(){idleRelease.completeRetirement();}}
    }
    // Keep an app's private compositor while switching tabs. Instantiate only
    // visited apps, and release their views when the shortcut changes target.
    ListModel { id: visitedApps }
    readonly property var appEntries: backend.entries.filter(entry => entry.kind === "embedded")
    function appPage(entry) {
        if (["org.telegram.desktop.desktop", "telegramdesktop.desktop"].includes(entry.target)) return "telegram";
        if (entry.target === "com.notion.app.desktop.notion.desktop") return "notion";
        return entry.kind === "embedded" ? "app-" + entry.id : "";
    }
    function addedSectionPage(desktopId) {
        const entry = appEntries.find(app => app.target === desktopId);
        return appPage(entry || {target: desktopId});
    }
    function updateAppPages() {
        for (let i = visitedApps.count - 1; i >= 0; --i) {
            const saved = visitedApps.get(i);
            if (!appEntries.some(entry => entry.id === saved.shortcutId && entry.target === saved.desktopId))
                visitedApps.remove(i);
        }
        if (!activeTab.startsWith("app-")) return;
        const entry = appEntries.find(app => appPage(app) === activeTab);
        if (!entry) { session.selectedTab = "shortcuts"; return; }
        for (let i = 0; i < visitedApps.count; ++i)
            if (visitedApps.get(i).shortcutId === entry.id) return;
        visitedApps.append({shortcutId: entry.id, desktopId: entry.target});
    }
    onAppEntriesChanged: Qt.callLater(updateAppPages)
    readonly property var currentAppView: {
        for (let i = 0; i < appPages.count; ++i) {
            const page = appPages.itemAt(i);
            if (page && page.pageSelected) return page.item;
        }
        return null;
    }
    component AppPageLoader: Loader {
        required property bool pageSelected
        anchors.fill: parent
        enabled: pageSelected
        z: pageSelected ? 1 : 0
        opacity: pageSelected ? 1 : 0
        visible: pageSelected || (drawer.coucouMotion && fade.running)
        Behavior on opacity {
            enabled: drawer.appearance.animationsEnabled
            NumberAnimation { id: fade; duration: 145; easing.type: Easing.OutCubic }
        }
    }
    component AccountLoader: AppPageLoader {
        id: accountLoader
        required property string service
        property string choice: ""
        property bool accountMode: false
        property string pendingJarvisRequest: ""
        property bool pendingLaunch: false
        function launchRequestedClient() {
            if (pendingLaunch && pageSelected && item) {
                pendingLaunch = false
                if (!accountMode && item.startNative) item.startNative()
            }
        }
        pageSelected: drawer.visible && !drawer.editing && drawer.activeTab === service
        asynchronous: true
        function acknowledgeAccount() {
            if (pendingJarvisRequest && pageSelected && accountMode && item) {
                drawer.backend.acknowledgeJarvisPage(pendingJarvisRequest, service, true, true)
                pendingJarvisRequest = ""
            }
        }
        function preparePage() {
            if (!pageSelected || !service) return
            const useAccount = choice ? choice === "account" : !!drawer.backend.accounts && drawer.backend.accounts.connected(service)
            if (source.toString() && useAccount === accountMode) return
            accountMode = useAccount
            if (useAccount) {
                setSource("AccountPage.qml", {controller: drawer.backend.accounts, service: service})
            } else {
                setSource("NativeAppPane.qml", {
                    session: service === "telegram" ? drawer.backend.nativeTelegram : drawer.backend.nativeNotion,
                    openOnVisit: service === "telegram" || choice === "app",
                    sessionActions: drawer.sessionActions,
                    resourceSettings: Qt.binding(() => drawer.appearance),
                    headerTrim: Qt.binding(() => service === "telegram" ? drawer.appearance.telegramHeaderTrim || 0 : 0)
                })
            }
        }
        onLoaded: { drawer.focusSelectedClient(); acknowledgeAccount(); launchRequestedClient() }
        onPageSelectedChanged: preparePage()
        Component.onCompleted: preparePage()
        Connections {
            target: accountLoader.item
            ignoreUnknownSignals: true
            function onActivationRequested() { drawer.keyboardActivationRequested() }
            function onAccountReturned() {
                if (drawer.session.open) drawer.session.open()
                drawer.selectPage(accountLoader.service)
                drawer.keyboardActivationRequested()
            }
            function onServiceModeRequested(page) {
                if (page === accountLoader.service + "-account" || (accountLoader.accountMode && page === accountLoader.service)) {
                    accountLoader.choice = page.endsWith("-account") ? "account" : "app"
                    accountLoader.pendingLaunch = accountLoader.choice === "app"
                    accountLoader.preparePage()
                    accountLoader.launchRequestedClient()
                } else drawer.setServiceMode(page)
            }
        }
    }
    readonly property bool terminalFocused: (drawer.activeTab === "terminal" && terminalPage.item ? terminalPage.item.focused : false) || assistantFocused || (jarvisPage.item && jarvisPage.visible ? jarvisPage.item.focused : false)
    readonly property bool containsPointer: pointerPresence.containsPointer || contentHover.hovered
    readonly property bool webFocused: (youtubePage.item && youtubePage.visible?youtubePage.item.focused:false) || (musicPage.item && drawer.activeTab==="music"?musicPage.item.webFocused:false) || (telegramPage.visible && telegramPage.item && telegramPage.item.focused) || (notionPage.visible && notionPage.item && notionPage.item.focused)
    readonly property bool nativeFocused: (currentAppView && currentAppView.focused) || (nativeTelegramPage.visible && nativeTelegramPage.item && nativeTelegramPage.item.focused) || (nativeNotionPage.visible && nativeNotionPage.item && nativeNotionPage.item.focused)
    readonly property bool servicePage: activeTab==="video" || activeTab.startsWith("app-") || activeTab==="jarvis" || activeTab==="home" || activeTab==="youtube" || activeTab==="telegram" || activeTab==="telegram-web" || activeTab==="notion" || activeTab==="notion-web" || activeTab.startsWith("assistant-")
    readonly property var pageNames: mainSections.map(s=>s.title)
    readonly property var pageValues: mainSections.map(s=>s.id)
    property var nativeAppletLayout:null
    readonly property var fileShelf: "fileShelf" in backend ? backend.fileShelf : null
    function showShelf() {
        if (!fileShelf) return
        fileShelf.refresh()
        session.shelfOpen = true
    }
    FileDropTarget {
        z: 26
        anchors.top: parent.top
        width: parent.width
        // Existing Music playlist and embedded app drop handlers own their body.
        height: drawer.session.shelfOpen || drawer.activeTab === "home" ? drawer.height : header.height
        enabled: drawer.visible && !drawer.editing
        shelf: drawer.fileShelf
        onShelfRequested: drawer.showShelf()
    }
    Loader {
        z: 25
        active: !!drawer.fileShelf && drawer.session.shelfOpen === true && drawer.visible
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.topMargin: Math.min(header.height, parent.height / 3)
        width: Math.min(310, parent.width)
        height: Math.min(parent.height - anchors.topMargin, item ? item.implicitHeight : 0)
        sourceComponent: FileShelfView {
            shelf: drawer.fileShelf
            colors: drawer.palette
            onCloseRequested: drawer.session.shelfOpen = false
        }
    }
    property string musicService:""
    property int pullHolds:0
    function holdPull(active){pullHolds=Math.max(0,pullHolds+(active?1:-1));}
    PanelTools {id:nativeToolsModel;layout:drawer.nativeAppletLayout}
    readonly property var mainSections: [{id:"home",title:"Main"},{id:"shortcuts",title:"Shortcuts"},{id:"music",title:"Music"},{id:"terminal",title:"Terminal"},{id:"telegram",title:"Telegram"},{id:"notion",title:"Notion"},{id:"youtube",title:"YouTube"},{id:"video",title:"Video"}].concat(jarvisEnabled?[{id:"jarvis",title:"Jarvis"}]:[]).concat(assistantController?assistantController.sections.map(s=>({id:s.id,title:s.title})):[])
        .concat(appEntries.filter(entry => appPage(entry).startsWith("app-")).map(entry => ({id:appPage(entry),title:entry.label})))
    readonly property var pageIcons: {
        const icons = {};
        for (const entry of appEntries) icons[appPage(entry)] = entry;
        return icons;
    }
    property string telegramSectionPage: "telegram"
    property string notionSectionPage: "notion"
    property string requestedClientFocus: ""
    function selectSection(page) {
        selectPage(page === "telegram" ? telegramSectionPage : page === "notion" ? notionSectionPage : page, true);
    }
    function setServiceMode(page) {
        if (page === "telegram" || page === "telegram-web") telegramSectionPage = page;
        else if (page === "notion" || page === "notion-web") notionSectionPage = page;
        else return;
        selectPage(page, true);
    }
    function focusSelectedClient() {
        if (!requestedClientFocus || requestedClientFocus !== activeTab) return;
        const view = activeTab === "telegram" ? nativeTelegramPage.item : activeTab === "notion" ? nativeNotionPage.item
            : activeTab === "telegram-web" ? telegramPage.item : activeTab === "notion-web" ? notionPage.item : currentAppView;
        if (view && view.requestClientFocus) {
            requestedClientFocus = "";
            view.requestClientFocus(topNavigation);
        }
    }
    function openOutside(page){if(backend.openSectionOutside)backend.openSectionOutside(page);}
    readonly property bool shortcutPopupOpen:{const count=entriesRepeater.count;for(let i=0;i<count;++i){const row=entriesRepeater.itemAt(i);if(row && row.popupOpen)return true;}return false;}
    readonly property bool assistantFocused: {
        for(let i=0;i<assistantPages.count;++i){const p=assistantPages.itemAt(i);if(p && p.visible && p.item && p.item.focused)return true;}return false;
    }
    readonly property bool assistantInteracting: {
        for(let i=0;i<assistantPages.count;++i){const p=assistantPages.itemAt(i);if(p && p.visible && p.item && p.item.interacting)return true;}return false;
    }
    readonly property bool assistantPopupOpen: {
        for(let i=0;i<assistantPages.count;++i){const p=assistantPages.itemAt(i);if(p && p.item && p.item.popupOpen)return true;}return false;
    }
    SectionManager {
        id:sectionManager;objectName:"sectionManager";controller:drawer.assistantController
        palette:drawer.palette
        x:Math.max(0,(drawer.width-width)/2);y:44;width:Math.min(480,drawer.width-24);height:Math.min(560,drawer.height-56)
        applicationSections: drawer.appEntries.filter(entry => drawer.appPage(entry).startsWith("app-"))
        onPageRequested:page=>drawer.selectSection(page)
        onEditApplicationRequested: entry => { drawer.editEntry(entry); editor.sectionEditor = true; }
        onAddApplicationRequested: { drawer.editEntry(null); editor.sectionEditor = true; editor.chooseApplications(true); }
    }
    Connections {
        target:drawer.assistantController
        function onChanged(){if(drawer.activeTab.startsWith("assistant-") && !drawer.assistantController.contains(drawer.activeTab))drawer.session.selectedTab="shortcuts";}
    }
    PointerPresence {id:pointerPresence;objectName:"drawerPointerPresence";anchors.fill:parent}
    HoverHandler { id: contentHover; blocking: false }
    property real nativeStripHeight: 0
    property alias nativeWidgetsSlot: nativeSlot
    // Native applets remain below this control in their real containment.
    // Leave their reserved row out of the control's mouse hit region.
    containmentMask: drawer.nativeStripHeight>0 ? nativeInputHole : null
    QtObject {
        id: nativeInputHole
        function contains(point: point): bool {
            const top=drawer.contentItem.y+nativeSlot.y;
            return point.y<top || point.y>=top+nativeSlot.height;
        }
    }
    property bool userSwiping: false
    readonly property bool swiping: pages.moving || bodyWheel.gesturing || headerWheel.gesturing
    function stepPage(direction) {
        if(editing || controlPopupOpen)return;
        const index=Math.max(0,pageValues.indexOf(activeTab==="telegram-web"?"telegram":activeTab==="notion-web"?"notion":activeTab));
        const next=Math.max(0,Math.min(pageValues.length-1,index+direction));
        if(next!==index)selectSection(pageValues[next]);
    }
    property bool managing: false
    property var pendingRemoval: null
    readonly property string activeGroup: session.selectedGroup
    property string editPage: "shortcut"
    property string groupBeforeManaging: ""
    readonly property var preferences: backend.preferences
    readonly property var appearance: preferences.values
    readonly property bool coucou:appearance.interfaceStyle === "coucou"
    readonly property bool coucouMotion:appearance.animationsEnabled && appearance.motionProfile === "coucou"
    readonly property color backgroundColor: colors.background
    readonly property var artworkModel: "artwork" in backend ? backend.artwork : null
    readonly property bool musicMode: !editing && activeTab === "music"
    Binding { target: drawer.artworkModel; property: "active"; value: drawer.visible && drawer.musicMode; when: drawer.artworkModel !== null; restoreMode: Binding.RestoreBindingOrValue }
    readonly property bool controlPopupOpen: (videoPage.item && videoPage.item.popupOpen) || drawer.shortcutPopupOpen || (homePage.item?homePage.item.popupOpen:false) || (youtubePage.item?youtubePage.item.popupOpen:false) || sectionManager.visible || (currentAppView && currentAppView.popupOpen) || assistantPopupOpen || (nativeTelegramPage.item ? nativeTelegramPage.item.popupOpen : false) || (nativeNotionPage.item ? nativeNotionPage.item.popupOpen : false) || (telegramPage.item ? telegramPage.item.popupOpen : false) || (notionPage.item ? notionPage.item.popupOpen : false) || groupSelector.popup.visible || editor.popupOpen || groupsPage.popupOpen || settingsPage.popupOpen || (sessionPage.item ? sessionPage.item.popupOpen : false) || (musicPage.item ? musicPage.item.popupOpen : false)
    readonly property var groupOptions: [{name: "All shortcuts", value: ""}].concat(
        Array.from(backend.groups).map(name => ({name: name, value: name})))
    readonly property bool editing: session.editing
    onEditingChanged: if(editing)pages.cancelGesture()
    readonly property var visibleEntries: {
        const query = searchField.text.trim().toLocaleLowerCase();
        return backend.entries.filter(entry => (!activeGroup || (entry.group || "General") === activeGroup)
            && (!query || (entry.label + " " + entry.target + " "
                + (entry.project ? entry.project.repositoryUrl + " " + entry.project.notesUrl : "")).toLocaleLowerCase().includes(query)));
    }
    signal launchRequested(string entryId)
    signal projectActionRequested(string entryId, string action)
    signal keyboardActivationRequested()
    Connections {
        target: drawer.session
        ignoreUnknownSignals: true
        function onJarvisTailRequested() { if (jarvisPage.item) jarvisPage.item.showLatestReply() }
    }
    readonly property bool keepWakeCompact: !session.opened && appearance.compactJarvis !== false
        && !!backend.media && backend.media.track.playing === true
    readonly property bool typingInPage: {
        const editor = drawer.Window.window ? drawer.Window.window.activeFocusItem : null
        return drawer.session.opened && (!!editor && ("cursorPosition" in editor || "inputMethodHints" in editor)
            || drawer.nativeFocused || drawer.webFocused || drawer.terminalFocused)
    }
    function summonJarvis(){
        if(!jarvisEnabled || keepWakeCompact || typingInPage)return;
        session.selectedTab="jarvis";session.pinned=true;if(session.open)session.open();
    }
    onJarvisEnabledChanged:if(!jarvisEnabled && activeTab==="jarvis")selectPage("home")
    Connections {target:drawer.jarvisController;ignoreUnknownSignals:true;function onWakeRequested(){drawer.summonJarvis();}}
    function selectPage(value, focusClient = false) {
        requestedClientFocus = "";
        for(let i=0;i<entriesRepeater.count;++i){const row=entriesRepeater.itemAt(i);if(row)row.closeMenu();}
        if(value==="spotify-web"){musicService=value;value="music";}

        if(value.startsWith("assistant-") && assistantController)assistantController.refreshExecutables();
        userSwiping=false;
        pages.cancelGesture();
        managing = false;
        session.editing = false;
        session.selectedTab = value;
        if(topNavigation)topNavigation.forceActiveFocus();
        if (focusClient && (value.startsWith("app-") || ["telegram","notion","telegram-web","notion-web"].includes(value))) {
            requestedClientFocus = value;
            Qt.callLater(focusSelectedClient);
        }
        if (drawer.Window.window) drawer.Window.window.requestActivate();
    }
    function embeddedShortcut(entry) { return entry.id === "terminal" && entry.kind === "command" && entry.target === "konsole" && (!entry.arguments || entry.arguments.length === 0); }
    function launchEntry(id) {
        const entry=backend.entries.find(value=>value.id===id);
        if (entry && (entry.kind === "embedded" || entry.kind === "desktop")) {
            const page = appPage(entry);
            if (page) { selectSection(page); return; }
        }
        // Route the originally shipped Notion homepage shortcut to its Island
        // session. Bookmarks to a specific workspace or document keep their URL.
        if (entry && entry.id === "notion" && entry.kind === "url"
                && /^https:\/\/(www\.)?notion\.so\/?$/i.test(entry.target)) {
            selectSection("notion");
            return;
        }
        if(entry && embeddedShortcut(entry)) {session.selectedTab="terminal";if(drawer.Window.window)drawer.Window.window.requestActivate();return;}
        launchRequested(id);
    }
    font.family: "sans-serif"
    font.pixelSize: 13
    property var platformPalette: null
    IslandColors { id: colors; platformPalette: drawer.platformPalette; settings: drawer.appearance; musicMode: drawer.musicMode; artworkAccent: drawer.artworkModel ? drawer.artworkModel.accent : "#356453" }
    palette.window: colors.background
    palette.active.windowText: colors.text
    palette.inactive.windowText: colors.text
    palette.base: colors.base
    palette.active.text: colors.text
    palette.inactive.text: colors.text
    palette.button: colors.button
    palette.active.buttonText: colors.text
    palette.inactive.buttonText: colors.text
    palette.highlight: colors.highlight
    palette.highlightedText: colors.accentText
    palette.brightText: colors.accentText
    palette.placeholderText: colors.muted
    palette.mid: colors.border
    palette.dark: colors.muted
    palette.light: colors.row
    palette.midlight: colors.border
    palette.alternateBase: colors.row
    palette.disabled.text: colors.disabledText
    palette.disabled.buttonText: colors.disabledText
    palette.disabled.windowText: colors.disabledText
    background:Item {
        id:wallpaperBackdrop;clip:true
        readonly property real holeTop:drawer.nativeStripHeight>0?Math.min(height,Math.max(0,drawer.contentItem.y+nativeSlot.y)):height
        readonly property real holeBottom:drawer.nativeStripHeight>0?Math.min(height,holeTop+nativeSlot.height):height
        // The real native row is visually below the drawer. Keep its reserved
        // strip transparent, just as the control's input mask does for clicks.
        Item {
            width:parent.width;height:parent.holeTop;clip:true
            Image {id:wallpaper;objectName:"islandWallpaperImage";width:parent.width;height:wallpaperBackdrop.height;source:drawer.appearance.wallpaperImage?(drawer.backend.localFileUrl?drawer.backend.localFileUrl(drawer.appearance.wallpaperImage):drawer.appearance.wallpaperImage):"";sourceSize.width:1600;sourceSize.height:1000;asynchronous:true;fillMode:Image.PreserveAspectCrop;visible:status===Image.Ready}
            Rectangle {anchors.fill:parent;color:colors.background;opacity:wallpaper.status===Image.Ready?1-(drawer.appearance.wallpaperOpacity || 0)/100:1}
        }
        Item {
            y:parent.holeBottom;width:parent.width;height:Math.max(0,parent.height-y);clip:true
            Image {y:-parent.y;width:parent.width;height:wallpaperBackdrop.height;source:wallpaper.source;sourceSize:wallpaper.sourceSize;asynchronous:true;fillMode:Image.PreserveAspectCrop;visible:status===Image.Ready}
            Rectangle {anchors.fill:parent;color:colors.background;opacity:wallpaper.status===Image.Ready?1-(drawer.appearance.wallpaperOpacity || 0)/100:1}
        }
    }
    Binding { target: drawer.session; property: "interacting"; value: drawer.visible && !drawer.editing && (drawer.pullHolds>0 || drawer.swiping || drawer.assistantInteracting || (drawer.currentAppView && drawer.currentAppView.interacting) || (jarvisPage.visible && jarvisPage.item ? jarvisPage.item.interacting : false) || drawer.activeTab === "terminal" || (musicPage.item ? musicPage.item.interacting : false) || drawer.webFocused || (nativeTelegramPage.visible && nativeTelegramPage.item ? nativeTelegramPage.item.interacting : false) || (nativeNotionPage.visible && nativeNotionPage.item ? nativeNotionPage.item.interacting : false)); restoreMode: Binding.RestoreBindingOrValue }
    Binding { target: drawer.session; property: "controlPopupOpen"; value: drawer.controlPopupOpen; restoreMode: Binding.RestoreBindingOrValue }
    Binding { target: drawer.session; property: "contentHovered"; value: drawer.visible && drawer.containsPointer; restoreMode: Binding.RestoreBindingOrValue }
    Connections {
        target:drawer.sessionActions
        function onPageRequested(page){
            const value=page==="telegram"?"telegram-web":page==="notion"?"notion-web":page;
            if(!["spotify-web","telegram-web","notion-web"].includes(value) && !(drawer.assistantController && drawer.assistantController.contains(value)))return;
            drawer.selectPage(value);drawer.session.pinned=true;
            if(drawer.session.open)drawer.session.open();
        }
    }
    Connections {
        target: "nativeNotion" in drawer.backend ? drawer.backend.nativeNotion : null
        function onLinkActivated(){drawer.session.selectedTab="notion";drawer.session.pinned=true;if(drawer.session.open)drawer.session.open();drawer.keyboardActivationRequested();}
    }
    Connections {
        target: drawer.backend
        ignoreUnknownSignals: true
        function onEmbeddedAppRequested(id) {
            const entry = drawer.appEntries.find(app => app.id === id);
            if (entry) drawer.selectSection(drawer.appPage(entry));
        }
        function onJarvisPageRequested(requestId,page) {
            const allowed=["telegram","youtube","notion","music","terminal","home","shortcuts"];
            if(!drawer.backend.acknowledgeJarvisPage)return;
            if(!allowed.includes(page)){drawer.backend.acknowledgeJarvisPage(requestId,page,false);return;}
            const accountLoader = page === "telegram" ? nativeTelegramPage : page === "notion" ? nativeNotionPage : null
            if (accountLoader && accountLoader.accountMode && !drawer.backend.accounts.connected(page)) {
                accountLoader.choice = "app"
                accountLoader.preparePage()
            }
            if (accountLoader) accountLoader.pendingLaunch = true
            if (page === "youtube") youtubePage.pendingLaunch = true
            drawer.selectPage(page);drawer.session.pinned=true;
            if(drawer.session.open)drawer.session.open();
            drawer.keyboardActivationRequested();
            Qt.callLater(() => {
                if (accountLoader) accountLoader.launchRequestedClient()
                if (page === "youtube") youtubePage.launchRequestedClient()
                const loader = page === "telegram" ? nativeTelegramPage : page === "notion" ? nativeNotionPage : null
                if (loader && loader.accountMode && drawer.activeTab === page) {
                    loader.pendingJarvisRequest = requestId
                    loader.acknowledgeAccount()
                } else drawer.backend.acknowledgeJarvisPage(requestId, page, drawer.activeTab === page)
            })
        }
        function onChanged() {
            if (drawer.activeGroup && drawer.backend.groups.indexOf(drawer.activeGroup) < 0) drawer.session.selectedGroup = "";
        }
    }

    function editEntry(entry, installedApp = false, project = false) {
        pendingRemoval = null;
        editPage = "shortcut";
        session.selectedTab = "shortcuts";
        session.editing = true;
        if (drawer.Window.window) drawer.Window.window.requestActivate();
        drawer.keyboardActivationRequested();
        editor.begin(entry, activeGroup || "General");
        if (installedApp) editor.chooseApplications();
        if (project) editor.chooseProject();
    }
    function stopEditing() { session.editing = false; }
    function manageGroups() {
        pendingRemoval = null;
        groupBeforeManaging = activeGroup;
        editPage = "groups";
        session.selectedTab = "shortcuts";
        session.editing = true;
        if (drawer.Window.window) drawer.Window.window.requestActivate();
        groupsPage.begin(activeGroup || "General");
    }
    function openSettings() {
        pendingRemoval = null;
        editPage = "settings";
        session.selectedTab = "shortcuts";
        session.editing = true;
        if (drawer.Window.window) drawer.Window.window.requestActivate();
        settingsPage.begin();
        settingsScroll.contentItem.contentY = 0;
    }
    function handleEscape() {
        if (editing) stopEditing();
        else if (pendingRemoval) pendingRemoval = null;
        else session.collapse();
    }
    function normalizeLegacyMusic(){if(activeTab==="spotify-web"){musicService="spotify-web";session.selectedTab="music";}}
    onActiveTabChanged: {
        if (activeTab === "spotify-web") Qt.callLater(normalizeLegacyMusic);
        if (activeTab.startsWith("app-")) Qt.callLater(updateAppPages);
    }
    Component.onCompleted:{if(activeGroup && backend.groups.indexOf(activeGroup)<0)session.selectedGroup="";Qt.callLater(normalizeLegacyMusic);}
    Component.onDestruction: session.editing = false
    Keys.onEscapePressed:event=>{if(webFocused || nativeFocused)event.accepted=false;else handleEscape();}

    contentItem: ColumnLayout {
        spacing: drawer.coucou ? 12 : 10
        GridLayout {
            id: header
            objectName:"islandHeader"
            Layout.fillWidth: true
            // Button text and style metrics differ between Qt/KDE builds.
            // Keep actions at their natural size and give navigation another
            // row when sharing would push Collapse/Close beyond the window.
            columns:drawer.availableWidth < Math.max(620,headerActions.implicitWidth+280) ? 1 : 2
            columnSpacing:8
            rowSpacing:6
            RowLayout {
                Layout.fillWidth:true
                Layout.minimumWidth:0
            PageNavigation {
                id: topNavigation
                Layout.fillWidth: true
                Layout.maximumWidth: Math.max(440,drawer.width-350)
                Layout.minimumWidth: 0
                currentIndex: Math.max(0,drawer.pageValues.indexOf(drawer.activeTab==="telegram-web"?"telegram":drawer.activeTab==="notion-web"?"notion":drawer.activeTab))
                pages: drawer.pageValues
                labels: drawer.pageNames
                pageIcons: drawer.pageIcons
                animationsEnabled: drawer.appearance.animationsEnabled
                motionStyle: drawer.appearance.motionStyle || "minimal"
                coucouMode:drawer.coucou
                coucouMotion:drawer.coucouMotion
                visible: !drawer.editing && !drawer.managing
                enabled: !drawer.controlPopupOpen
                onPageRequested: page => drawer.selectSection(page)
                onSwipeRequested: direction => drawer.stepPage(direction)
                WheelSwipe {id:headerWheel;anchors.fill:parent;enabled:!drawer.editing && !drawer.controlPopupOpen;onSwipeRequested:direction=>drawer.stepPage(direction)}
            }
            QQC2.Label {visible:drawer.editing || drawer.managing;text:drawer.editing?"Settings & tools":"Manage shortcuts";font.bold:true;color:colors.text;Layout.fillWidth:true;Layout.minimumWidth:0;elide:Text.ElideRight}
            }
            RowLayout {
                id:headerActions
                Layout.fillWidth:header.columns===1
                Layout.minimumWidth:Math.min(implicitWidth,drawer.availableWidth)
                Layout.maximumWidth:drawer.availableWidth
                Item {Layout.fillWidth:true;visible:header.columns===1}
            IslandToolButton {
                objectName: "fileShelfButton"
                visible: !!drawer.fileShelf && !drawer.editing && !drawer.managing
                icon.name: "folder-open"
                implicitWidth: 32
                implicitHeight: 30
                Accessible.name: qsTr("File shelf")
                QQC2.ToolTip.text: Accessible.name
                QQC2.ToolTip.visible: hovered
                onClicked: if (drawer.session.shelfOpen) drawer.session.shelfOpen = false; else drawer.showShelf()
            }
            IslandToolButton {
                objectName:"sectionManagerButton";text:"+";implicitWidth:32;implicitHeight:30
                visible:!!drawer.assistantController && !drawer.editing && !drawer.managing
                Accessible.name:"Add or manage sections"
                onClicked:sectionManager.open()
            }
            IslandToolButton {
                implicitHeight: 30
                objectName: "islandManageButton"
                text: drawer.managing ? "Done" : "Manage"
                visible: !drawer.editing && drawer.activeTab === "shortcuts"
                enabled: drawer.backend.canEdit
                onClicked: { drawer.managing = !drawer.managing; drawer.pendingRemoval = null; }
            }
            IslandToolButton {
                objectName: "islandGroupsButton"
                implicitHeight: 30
                text: "Groups"
                visible: drawer.managing && !drawer.editing
                enabled: drawer.backend.canEdit
                onClicked: drawer.manageGroups()
            }
            SectionPullHandle {
                onDraggingChanged:drawer.holdPull(dragging)
                visible:!drawer.editing && !drawer.managing && !["home","shortcuts"].includes(drawer.activeTab)
                onRequested:drawer.openOutside(drawer.activeTab==="music" && drawer.musicService?drawer.musicService:drawer.activeTab)
            }
            IslandToolButton {
                objectName: "islandSettingsButton"
                implicitHeight: 30
                implicitWidth: 32
                text: "⚙"
                visible: !drawer.editing && !drawer.managing
                Accessible.name: "Island settings"
                QQC2.ToolTip.text: "Settings"
                QQC2.ToolTip.visible: hovered
                onClicked: drawer.openSettings()
            }
            IslandToolButton {
                implicitHeight: 30
                objectName: "islandPinButton"
                text: drawer.session.pinned ? "Unpin" : "Pin"
                onClicked: drawer.session.pinned = !drawer.session.pinned
            }
            IslandToolButton {
                implicitHeight: 30
                visible: drawer.width >= 760
                text: "↻"
                Accessible.name: "Reload shortcuts"
                onClicked: drawer.backend.reload()
            }
            IslandToolButton {
                objectName: "islandCollapseButton"
                implicitHeight: 30
                text: "⌃"
                Accessible.name: "Collapse Island"
                onClicked: drawer.session.collapse()
            }
            IslandToolButton {
                implicitHeight: 30
                objectName: "islandCloseButton"
                text: "×"
                enabled:!drawer.presentationBusy
                Accessible.name: drawer.session.canDismiss ? "Close Floating and return to panel" : "Close panel Island and open Floating"
                QQC2.ToolTip.text:drawer.session.canDismiss ? "Return to panel" : "Switch to Floating"
                QQC2.ToolTip.visible:hovered
                onClicked: drawer.session.requestClose()
            }
            }
        }
        Item {
            id: nativeSlot
            objectName: "nativeWidgetsSlot"
            Layout.fillWidth: true
            Layout.preferredHeight: drawer.nativeStripHeight
            Layout.minimumHeight: drawer.nativeStripHeight
            Layout.maximumHeight: drawer.nativeStripHeight
            visible: drawer.nativeStripHeight>0
            Rectangle {anchors.fill:parent;radius:12;color:"transparent";border.color:colors.border}
        }
        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true
            PageDeck {
                id: pages
                coucouMotion:drawer.coucouMotion
                objectName: "islandSwipeView"
                anchors.fill: parent
                visible: !drawer.servicePage
                animationsEnabled: drawer.appearance.animationsEnabled
                motionStyle: drawer.appearance.motionStyle || "minimal"
                interactive: !drawer.editing && !drawer.controlPopupOpen && !searchField.activeFocus && drawer.activeTab!=="terminal"
                    && !(musicPage.item && drawer.activeTab==="music" && musicPage.item.interacting)
                currentIndex: drawer.editing ? 0 : Math.max(0,["shortcuts","music","terminal"].indexOf(drawer.activeTab))
                onSwipeRequested:direction=>drawer.stepPage(direction)
                PageFrame {
                    deck: pages; index: 0
                    objectName: "shortcutsPage"
ColumnLayout {
            id: shortcutArea
            anchors.fill: parent
            visible: true
            spacing: 6
        OverviewStrip {
            Layout.fillWidth:true;Layout.preferredHeight:drawer.coucou?98:84;Layout.minimumHeight:drawer.coucou?98:84;Layout.maximumHeight:drawer.coucou?98:84
            visible:drawer.dashboardLayout && drawer.nativeStripHeight<=0 && !drawer.editing
            backend:drawer.backend;colorSet:drawer.palette
            onPageRequested:page=>drawer.selectSection(page)
        }
        RowLayout {
            visible:drawer.coucou && !drawer.editing;Layout.fillWidth:true;Layout.topMargin:6;Layout.bottomMargin:6
            ColumnLayout {spacing:3;Layout.fillWidth:true
                QQC2.Label {text:"Your workspace";font.pixelSize:22;font.weight:Font.DemiBold;color:colors.text}
                QQC2.Label {text:"A little space for everything you do.";font.pixelSize:11;color:colors.muted}
            }
        }
        RowLayout {
            visible: !drawer.editing
            Layout.fillWidth: true
            IslandTextField {
                id: searchField
                objectName: "shortcutSearchField"
                implicitHeight: 32
                Layout.fillWidth: true
                placeholderText: "Search shortcuts…"
                selectByMouse: true
                Accessible.name: "Search shortcuts"
                onTextChanged: drawer.pendingRemoval = null
                onAccepted: if (drawer.visibleEntries.length > 0) drawer.launchEntry(drawer.visibleEntries[0].id)
            }
            IslandButton {
                objectName: "addInstalledAppButton"
                implicitHeight: 32
                text: "+ App"
                Accessible.name: "Add installed application"
                enabled: drawer.backend.canEdit && drawer.backend.entries.length < 64
                onClicked: drawer.editEntry(null, true)
            }
            IslandButton {
                objectName: "addProjectButton"
                implicitHeight: 32
                text: "+ Project"
                enabled: drawer.backend.canEdit && drawer.backend.entries.length < 64
                onClicked: drawer.editEntry(null, false, true)
            }
            IslandButton {
                objectName: "addShortcutButton"
                implicitHeight: 32
                text: "+ Add"
                enabled: drawer.backend.canEdit && drawer.backend.entries.length < 64
                onClicked: drawer.editEntry(null)
            }
        }
        RowLayout {
            visible: !drawer.editing
            Layout.fillWidth: true
            IslandComboBox {
                id: groupSelector
                objectName: "shortcutGroupFilter"
                Layout.fillWidth: true
                implicitHeight: 32
                model: drawer.groupOptions
                textRole: "name"
                valueRole: "value"
                currentIndex: Math.max(0, drawer.groupOptions.findIndex(group => group.value === drawer.activeGroup))
                popup.height: Math.min(180, popup.contentItem.implicitHeight)
                Accessible.name: "Filter shortcuts by group"
                onActivated: { drawer.session.selectedGroup = model[currentIndex].value; drawer.pendingRemoval = null; }
            }
            QQC2.Label { text: drawer.visibleEntries.length + " shortcuts"; color: palette.placeholderText }
        }
        QQC2.ScrollView {
            id: scroll
            visible: !drawer.editing
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: 0
            contentWidth: availableWidth
            clip: true
            GridLayout {
                id: shortcutGrid
                width: scroll.availableWidth
                columns:drawer.managing?1:Math.max(1,Math.min(drawer.appearance.shortcutColumns || 2,Math.floor(scroll.availableWidth/235)))
                uniformCellWidths:true
                readonly property real cellWidth:Math.max(1,Math.floor((width-(columns-1)*columnSpacing)/columns))
                columnSpacing: 10
                rowSpacing: 8
                Repeater {
                    id:entriesRepeater
                    model: drawer.visibleEntries
                    delegate: ColumnLayout {
                        id: entryRow
                        required property var modelData
                        readonly property bool popupOpen:projectMenu.visible
                        function closeMenu(){projectMenu.close();}
                        Layout.fillWidth: true
                        Layout.minimumWidth:shortcutGrid.cellWidth;Layout.preferredWidth:shortcutGrid.cellWidth;Layout.maximumWidth:shortcutGrid.cellWidth
                        Layout.alignment: Qt.AlignTop
                        spacing: 3
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 3
                        QQC2.ItemDelegate {
                            id: entry
                            objectName: "shortcut-" + entryRow.modelData.id
                            Layout.fillWidth: true
                            implicitWidth:0
                            implicitHeight:drawer.appearance.shortcutDensity==="comfortable"?72:58
                            Layout.preferredHeight:implicitHeight;Layout.minimumHeight:implicitHeight;Layout.maximumHeight:implicitHeight
                            Layout.minimumWidth:0
                            text: entryRow.modelData.label + "  ·  " + (drawer.embeddedShortcut(entryRow.modelData) ? "Embedded shell" : entryRow.modelData.target)
                                + (!drawer.activeGroup && entryRow.modelData.group ? "  ·  " + entryRow.modelData.group : "")
                            icon.name: entryRow.modelData.kind === "project" ? "folder-development" : entryRow.modelData.iconName || ""
                            icon.source: entryRow.modelData.iconSource || ""
                            icon.width: 22
                            icon.height: 22
                            onClicked: drawer.launchEntry(entryRow.modelData.id)
                            Accessible.name: text
                            contentItem: RowLayout {
                                spacing: 12
                                Rectangle {
                                    Layout.preferredWidth: 34
                                    Layout.preferredHeight: 34
                                    radius:10
                                    color: Qt.tint(colors.row, Qt.rgba(colors.accent.r, colors.accent.g, colors.accent.b, 0.10))
                                    QQC2.Label { anchors.centerIn: parent; visible: !appIcon.visible; text: entryRow.modelData.label.slice(0,1).toUpperCase(); color: colors.accent; font.pixelSize: 15; font.bold: true }
                                    QQC2.Button {
                                        id: appIcon
                                        objectName: "shortcut-icon-" + entryRow.modelData.id
                                        anchors.fill: parent
                                        visible: !!entryRow.modelData.iconName || !!entryRow.modelData.iconSource || entryRow.modelData.kind === "project"
                                        flat: true
                                        focusPolicy: Qt.NoFocus
                                        Accessible.ignored: true
                                        display: QQC2.AbstractButton.IconOnly
                                        icon.name: entryRow.modelData.kind === "project" ? "folder-development" : entryRow.modelData.iconName || ""
                                        icon.source: entryRow.modelData.iconSource || ""
                                        icon.color: "transparent"
                                        icon.width: 22; icon.height: 22
                                        background: null
                                        onClicked: drawer.launchEntry(entryRow.modelData.id)
                                    }
                                }
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 4
                                    QQC2.Label { Layout.fillWidth: true;Layout.minimumWidth:0; text: entryRow.modelData.label; font.pixelSize: 13; font.weight: Font.DemiBold; color: colors.text; elide: Text.ElideRight }
                                    QQC2.Label { visible:drawer.appearance.showShortcutDetails===true;Layout.fillWidth: true;Layout.minimumWidth:0; text: drawer.embeddedShortcut(entryRow.modelData) ? "Embedded shell" : entryRow.modelData.target; font.pixelSize: 11; color: colors.muted; elide: Text.ElideMiddle }
                                }
                                IslandToolButton {objectName:"project-tools-"+entryRow.modelData.id;text:"•••";visible:entryRow.modelData.kind==="project";implicitWidth:28;onClicked:projectMenu.open();Accessible.name:"Project actions"}
                                SectionPullHandle {onDraggingChanged:drawer.holdPull(dragging);implicitWidth:26;onRequested: {
                                    if (entryRow.modelData.kind === "embedded") drawer.openOutside("app-" + entryRow.modelData.id);
                                    else drawer.backend.activate(entryRow.modelData.id);
                                }}
                            }
                            background: Rectangle { color: entry.hovered ? colors.hover : colors.row; radius: 12; border.width:drawer.coucou?1:0;border.color:colors.border; Behavior on color { enabled: drawer.appearance.animationsEnabled; ColorAnimation { duration: 120 } } }
                        }
                        IslandToolButton {
                            implicitHeight: 30
                            objectName: "edit-" + entryRow.modelData.id
                            visible: drawer.managing
                            enabled: drawer.backend.canEdit
                            text: "Edit"
                            Accessible.name: "Edit " + entryRow.modelData.label
                            onClicked: drawer.editEntry(entryRow.modelData)
                        }
                        IslandToolButton {
                            implicitHeight: 30
                            visible: drawer.managing
                            enabled: drawer.backend.canEdit && !searchField.text.trim() && drawer.visibleEntries[0].id !== entryRow.modelData.id
                            objectName: "up-" + entryRow.modelData.id
                            text: "↑"
                            Accessible.name: "Move up " + entryRow.modelData.label
                            onClicked: drawer.activeGroup ? drawer.backend.moveItemInGroup(entryRow.modelData.id, -1, drawer.activeGroup)
                                : drawer.backend.moveItem(entryRow.modelData.id, -1)
                        }
                        IslandToolButton {
                            implicitHeight: 30
                            visible: drawer.managing
                            enabled: drawer.backend.canEdit && !searchField.text.trim()
                                && drawer.visibleEntries[drawer.visibleEntries.length - 1].id !== entryRow.modelData.id
                            objectName: "down-" + entryRow.modelData.id
                            text: "↓"
                            Accessible.name: "Move down " + entryRow.modelData.label
                            onClicked: drawer.activeGroup ? drawer.backend.moveItemInGroup(entryRow.modelData.id, 1, drawer.activeGroup)
                                : drawer.backend.moveItem(entryRow.modelData.id, 1)
                        }
                        IslandToolButton {
                            implicitHeight: 30
                            objectName: "remove-" + entryRow.modelData.id
                            visible: drawer.managing
                            enabled: drawer.backend.canEdit
                            text: "×"
                            Accessible.name: "Remove " + entryRow.modelData.label
                            onClicked: drawer.pendingRemoval = JSON.parse(JSON.stringify(entryRow.modelData))
                        }
                        }
                        QQC2.Popup {
                            id:projectMenu;objectName:"project-actions-"+entryRow.modelData.id
                            parent:QQC2.Overlay.overlay;modal:true;focus:true;padding:12
                            width:Math.min(440,parent?parent.width-24:400)
                            height:Math.min(parent ? parent.height : 400, Math.max(58, projectActionsLoader.item ? projectActionsLoader.item.implicitHeight + 24 : 70))
                            x:parent?(parent.width-width)/2:0;y:parent?(parent.height-height)/2:0
                            background:Rectangle {radius:12;color:colors.background;border.color:colors.border}
                            contentItem:Loader {
                                id:projectActionsLoader;active:entryRow.modelData.kind==="project" && (projectMenu.visible || !!item)
                                sourceComponent:ProjectActions {entry:entryRow.modelData;utilities:drawer.backend.utilities || null;onRequested:action=>{projectMenu.close();drawer.projectActionRequested(entryRow.modelData.id,action);}}
                            }
                        }
                    }
                }
                QQC2.Label {
                    visible: drawer.visibleEntries.length === 0
                    Layout.columnSpan: shortcutGrid.columns
                    text: drawer.backend.entries.length ? "No matching shortcuts" : "No shortcuts yet. Add your first one."
                    color: palette.placeholderText
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    padding: 12
                }
            }
        }
        RowLayout {
            visible: drawer.pendingRemoval !== null && !drawer.editing
            Layout.fillWidth: true
            QQC2.Label {
                Layout.fillWidth: true
                text: drawer.pendingRemoval ? "Remove “" + drawer.pendingRemoval.label + "”?" : ""
                color: palette.text
                elide: Text.ElideRight
            }
            IslandButton { text: "Cancel"; onClicked: drawer.pendingRemoval = null }
            IslandButton {
                objectName: "confirmRemoveButton"
                text: "Remove"
                onClicked: {
                    if (drawer.pendingRemoval && drawer.backend.removeItem(drawer.pendingRemoval.id, drawer.pendingRemoval))
                        drawer.pendingRemoval = null;
                }
            }
        }
        QQC2.ScrollView {
            id: editorScroll
            visible: drawer.editing && drawer.editPage === "shortcut"
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: 0
            contentWidth: availableWidth
            clip: true
            ShortcutEditor {
                colorSet:drawer.palette
                onActivationRequested:drawer.keyboardActivationRequested()
                id: editor
                width: editorScroll.availableWidth
                backend: drawer.backend
                existingSectionPage: editor.sectionEditor && !editor.original.id && editor.selectedDesktopId
                    ? drawer.addedSectionPage(editor.selectedDesktopId) : ""
                onOpenExisting: page => drawer.selectSection(page)
                onSaved: (groupName, embeddedId) => {
                    drawer.session.selectedGroup = groupName;
                    searchField.clear();
                    drawer.stopEditing();
                    if (embeddedId) drawer.launchEntry(embeddedId);
                }
                onCancelled: drawer.stopEditing()
            }
        }
        QQC2.ScrollView {
            id: groupsScroll
            visible: drawer.editing && drawer.editPage === "groups"
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: 0
            contentWidth: availableWidth
            clip: true
            GroupManager {
                id: groupsPage
                width: groupsScroll.availableWidth
                backend: drawer.backend
                onClosed: drawer.stopEditing()
                onGroupRenamed: (previous, replacement) => {
                    if (drawer.groupBeforeManaging === previous) drawer.session.selectedGroup = replacement;
                    drawer.groupBeforeManaging = drawer.activeGroup;
                }
                onGroupRemoved: name => {
                    if (drawer.groupBeforeManaging === name) drawer.session.selectedGroup = "General";
                    drawer.groupBeforeManaging = drawer.activeGroup;
                }
            }
        }
        QQC2.ScrollView {
            id: settingsScroll
            visible: drawer.editing && drawer.editPage === "settings"
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: 0
            contentWidth: availableWidth
            clip: true
            SettingsPane {
                id: settingsPage
                width: settingsScroll.availableWidth
                preferences: drawer.preferences
                jarvisController: drawer.jarvisController
                colorSet:drawer.palette
                onActivationRequested:drawer.keyboardActivationRequested()
                onSaved: drawer.stopEditing()
                onSessionRequested: drawer.editPage = "session"
            }
        }
        Loader {
            id: sessionPage
            Layout.fillWidth: true
            Layout.fillHeight: true
            active: drawer.editing && drawer.editPage === "session"
            visible: active
            sourceComponent: Component {
                QQC2.ScrollView {
                    id: sessionScroll
                    contentWidth: availableWidth
                    clip: true
                    readonly property bool popupOpen: page.popupOpen
                    SessionPane { id: page; width: sessionScroll.availableWidth; controller: drawer.backend.sessionControl; modeState: drawer.backend.modeState }
                }
            }
        }
        IslandButton {
            objectName: "backToAppearanceButton"
            visible: drawer.editing && drawer.editPage === "session"
            text: "Back to appearance"
            onClicked: drawer.editPage = "settings"
        }
        RowLayout {
            visible: drawer.editing && (drawer.editPage === "shortcut" || drawer.editPage === "settings")
            Layout.fillWidth: true
            IslandButton {
                objectName: "cancelShortcutButton"
                text: "Cancel"
                onClicked: drawer.stopEditing()
            }
            IslandButton {
                objectName: "settingsDefaultsButton"
                text: "Defaults"
                visible: drawer.editPage === "settings"
                onClicked: settingsPage.setDraft(drawer.preferences.defaults)
            }
            IslandButton {
                objectName: "settingsReloadButton"
                text: "Reload"
                visible: drawer.editPage === "settings"
                onClicked: settingsPage.begin()
            }
            Item { Layout.fillWidth: true }
            IslandButton {
                objectName: "saveShortcutButton"
                highlighted: true
                palette.buttonText: colors.accentText
                text: editor.existingSectionPage ? "Open section" : editor.sectionEditor ? (editor.original.id ? "Save" : "Add to Island") : "Save shortcut"
                enabled: editor.canSave
                onClicked: editor.save()
                visible: drawer.editPage === "shortcut"
            }
            IslandButton {
                objectName: "applySettingsButton"
                highlighted: true
                palette.buttonText: colors.accentText
                text: "Apply settings"
                visible: drawer.editPage === "settings"
                enabled: settingsPage.canSave
                onClicked: settingsPage.save()
            }
        }
        }
                }
                PageFrame {
                    deck: pages; index: 1
                    objectName: "musicSwipePage"
Loader {
            id: musicPage
            objectName: "musicPageLoader"
            asynchronous: true
            anchors.fill: parent
            // Retain once opened; hidden media controllers stop their timers.
            visible: drawer.visible && !drawer.editing && (drawer.activeTab === "music" || drawer.swiping)
            function preparePage() { if(!source.toString()) setSource("MediaPane.qml",{controller:drawer.backend.media,lyrics:drawer.backend.lyrics,spotify:drawer.backend.spotify,webSupported:!!drawer.backend.sessionControl.webSupported,assistantController:drawer.assistantController,sessionActions:drawer.sessionActions,resourceSettings:Qt.binding(()=>drawer.appearance),requestedService:Qt.binding(()=>drawer.musicService),animationsEnabled:Qt.binding(()=>drawer.appearance.animationsEnabled),pageActive:Qt.binding(()=>drawer.activeTab === "music"),artworkAccent:Qt.binding(()=>drawer.artworkModel ? drawer.artworkModel.accent : "#356453")}); }
            function ensureSource() {if(drawer.activeTab === "music" && visible && drawer.backend.media && drawer.sessionActions)preparePage();}
            onVisibleChanged: ensureSource()
            Component.onCompleted: ensureSource()
            Connections { target: drawer.session; function onSelectedTabChanged(){musicPage.ensureSource();} }
            Connections { target: musicPage.item; function onActivationRequested() { drawer.keyboardActivationRequested(); } function onWebRequested(){drawer.musicService="spotify-web";} function onServiceSelected(key){drawer.musicService=key;} }
        }
                }
                PageFrame {
                    deck: pages; index: 2
                    objectName: "terminalSwipePage"
Loader {
            id: terminalPage
            anchors.fill: parent
            asynchronous: true
            visible: drawer.visible && !drawer.editing && (drawer.activeTab === "terminal" || drawer.swiping)
            function preparePage() { if(!source.toString()) setSource("TerminalPane.qml",{pageActive:Qt.binding(()=>drawer.activeTab === "terminal"),terminal:drawer.backend.terminal,foregroundColor:Qt.binding(()=>colors.text),backgroundColor:Qt.binding(()=>colors.background)}); }
            function ensureSource() {if(drawer.activeTab === "terminal" && visible && drawer.backend.terminal)preparePage();}
            onVisibleChanged: ensureSource()
            Component.onCompleted: ensureSource()
            Connections {target:drawer.session;function onSelectedTabChanged(){terminalPage.ensureSource();}}
            Connections { target: terminalPage.item; function onActivationRequested() { drawer.keyboardActivationRequested(); } }
        }
                }
            }
            WheelSwipe {id:bodyWheel;anchors.fill:pages;enabled:pages.visible && pages.interactive;onSwipeRequested:direction=>drawer.stepPage(direction)}
            Loader {
                id:homePage;objectName:"mainMenuLoader";anchors.fill:parent
                visible:drawer.visible && !drawer.editing && drawer.activeTab==="home"
                active:visible || !!item
                sourceComponent:DashboardPane {
                    session:drawer.session;backend:drawer.backend;panelTools:nativeToolsModel;sections:drawer.mainSections;colorSet:drawer.palette
                    pageIcons: drawer.pageIcons
                    pageActive:homePage.visible
                    onPageRequested:page=>drawer.selectSection(page)
                    onLaunchRequested:id=>drawer.launchEntry(id)
                    onOutsideRequested:page=>drawer.openOutside(page)
                    onInteractionHeld:held=>drawer.holdPull(held)
                    onActivationRequested:drawer.keyboardActivationRequested()
                }
            }
            Loader {
                id:jarvisPage;objectName:"jarvisPageLoader";anchors.fill:parent
                active:drawer.jarvisEnabled
                visible:drawer.jarvisEnabled && drawer.visible && !drawer.editing && drawer.activeTab==="jarvis"
                function preparePage(){if(visible && !source.toString())setSource("JarvisPane.qml",{controller:drawer.jarvisController,resourceSettings:Qt.binding(()=>drawer.appearance)});}
                onVisibleChanged:preparePage()
                Component.onCompleted:preparePage()
                Connections {target:jarvisPage.item;function onActivationRequested(){drawer.keyboardActivationRequested();}}
            }
            Loader {
                id: videoPage
                anchors.fill: parent
                visible: drawer.visible && !drawer.editing && drawer.activeTab === "video"
                active: visible
                onActiveChanged: if (active && !source.toString()) setSource("VideoPane.qml", {backend: drawer.backend})
                Connections {
                    target: videoPage.item
                    function onActivationRequested() { drawer.keyboardActivationRequested() }
                }
            }
            Loader {
                id:youtubePage;objectName:"youtubePageLoader";anchors.fill:parent
                visible:drawer.visible && !drawer.editing && drawer.activeTab==="youtube"
                function preparePage(){if(visible && !source.toString() && drawer.assistantController)setSource("NativeAppPane.qml",{openOnVisit:false,session:drawer.assistantController.webFor("youtube"),sessionActions:drawer.sessionActions,resourceSettings:Qt.binding(()=>drawer.appearance)});}
                onVisibleChanged:preparePage();Component.onCompleted:preparePage()
                property bool pendingLaunch: false
                function launchRequestedClient() {
                    if (pendingLaunch && visible && item) { pendingLaunch = false; item.startNative() }
                }
                onLoaded: launchRequestedClient()
                Connections {
                    target:youtubePage.item
                    function onActivationRequested(){drawer.keyboardActivationRequested();}
                    function onAccountWindowShown(){drawer.session.opened=false;}
                    function onAccountReturned(){drawer.selectPage("youtube");if(drawer.session.open)drawer.session.open();drawer.keyboardActivationRequested();}
                }
            }
            Repeater {
                id:assistantPages
                model:drawer.assistantController ? drawer.assistantController.pageModel : 0
                delegate:AppPageLoader {
                    id:assistantLoader
                    required property string sectionKey
                    required property string provider
                    objectName:"assistantPage-"+sectionKey
                    anchors.fill:parent
                    pageSelected:drawer.visible && !drawer.editing && drawer.activeTab===sectionKey
                    property string loadedKind:""
                    IdleWebRelease {objectName:"idleWebRelease-"+assistantLoader.sectionKey;pageLoader:assistantLoader;eligible:assistantLoader.loadedKind==="web"}
                    function preparePage(){
                        const kind=drawer.assistantController.resolvedMode(sectionKey);
                        if(source.toString() && loadedKind!==kind){source="";loadedKind="";}
                        if(!visible || source.toString())return;
                        loadedKind=kind;
                        if(kind==="web")setSource("NativeAppPane.qml",{openOnVisit:false,session:drawer.assistantController.webFor(sectionKey),sessionActions:drawer.sessionActions,resourceSettings:Qt.binding(()=>drawer.appearance),assistantController:drawer.assistantController,sectionId:sectionKey});
                        else if(kind==="chat")setSource("AssistantChatPane.qml",{controller:drawer.assistantController,sectionId:sectionKey,colorSet:Qt.binding(()=>drawer.palette)});
                        else setSource("AssistantPane.qml",{controller:drawer.assistantController,sectionId:sectionKey,colorSet:Qt.binding(()=>drawer.palette),foregroundColor:Qt.binding(()=>colors.text),backgroundColor:Qt.binding(()=>colors.background),mutedColor:Qt.binding(()=>colors.muted)});
                    }
                    onVisibleChanged:preparePage()
                    Component.onCompleted:preparePage()
                    Connections {target:drawer.assistantController;function onChanged(){assistantLoader.preparePage();}}
                    Connections {target:assistantLoader.item;ignoreUnknownSignals:true
                        function onActivationRequested(){drawer.keyboardActivationRequested();}
                    }
                }
            }
            Repeater {
                id: appPages
                model: visitedApps
                delegate: AppPageLoader {
                    id: appLoader
                    required property string shortcutId
                    required property string desktopId
                    objectName: "embeddedPage-" + shortcutId
                    pageSelected: drawer.visible && !drawer.editing && drawer.activeTab === "app-" + shortcutId
                    asynchronous: true
                    function preparePage() {
                        if (!pageSelected || source.toString()) return;
                        const appSession = drawer.backend.embeddedAppFor(shortcutId);
                        if (appSession) setSource("NativeAppPane.qml", {
                            session: appSession, sessionActions: drawer.sessionActions,
                            resourceSettings: Qt.binding(() => drawer.appearance)
                        });
                    }
                    onLoaded: drawer.focusSelectedClient()
                    onPageSelectedChanged: preparePage()
                    Component.onCompleted: preparePage()
                    Connections {
                        target: appLoader.item
                        function onActivationRequested() { drawer.keyboardActivationRequested(); }
                    }
                }
            }
            AccountLoader {
                id: nativeTelegramPage
                objectName: "nativeTelegramPageLoader"
                service: "telegram"
            }
            AccountLoader {
                id: nativeNotionPage
                objectName: "nativeNotionPageLoader"
                service: "notion"
            }
            AppPageLoader {
                id:telegramPage
                onLoaded: drawer.focusSelectedClient()
                objectName:"telegramPageLoader"
                anchors.fill:parent
                asynchronous:true
                pageSelected:drawer.visible && !drawer.editing && drawer.activeTab==="telegram-web"
                function ensureSource(){if(visible && !source.toString())setSource("NativeAppPane.qml",{openOnVisit:false,session:drawer.assistantController.webFor("telegram-web"),sessionActions:drawer.sessionActions,resourceSettings:Qt.binding(()=>drawer.appearance)});}
                onVisibleChanged:ensureSource()
                Component.onCompleted:ensureSource()
                Connections {
                    target: telegramPage.item
                    ignoreUnknownSignals: true
                    function onActivationRequested() { drawer.keyboardActivationRequested(); }
                    function onServiceModeRequested(page) { drawer.setServiceMode(page); }
                }
            }
            AppPageLoader {
                id:notionPage
                onLoaded: drawer.focusSelectedClient()
                objectName:"notionPageLoader"
                IdleWebRelease {objectName:"idleWebRelease-notion";pageLoader:notionPage}
                anchors.fill:parent
                asynchronous:true
                pageSelected:drawer.visible && !drawer.editing && drawer.activeTab==="notion-web"
                function ensureSource(){if(visible && !source.toString())setSource("NativeAppPane.qml",{openOnVisit:false,session:drawer.assistantController.webFor("notion-web"),sessionActions:drawer.sessionActions,resourceSettings:Qt.binding(()=>drawer.appearance)});}
                onVisibleChanged:ensureSource()
                Component.onCompleted:ensureSource()
                Connections {
                    target: notionPage.item
                    ignoreUnknownSignals: true
                    function onActivationRequested() { drawer.keyboardActivationRequested(); }
                    function onServiceModeRequested(page) { drawer.setServiceMode(page); }
                    function onAccountWindowShown() { drawer.session.opened = false; }
                    function onAccountReturned() { drawer.selectPage("notion-web"); if (drawer.session.open) drawer.session.open(); drawer.keyboardActivationRequested(); }
                }
            }
        }
        QQC2.Label {
            Layout.fillWidth: true
            text: drawer.sessionActions && (drawer.sessionActions.busy || drawer.sessionActions.hasError) ? drawer.sessionActions.status : drawer.backend.status
            color: drawer.backend.hasError || (drawer.sessionActions && drawer.sessionActions.hasError) ? colors.error : colors.muted
            wrapMode: Text.Wrap
            maximumLineCount: 2
            elide: Text.ElideRight
        }
    }
}
