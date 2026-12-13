import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic as QQC2
import DevIslandFeaturesV0350 1.0

QQC2.Control {
    id:home;objectName:"mainMenuPage"
    required property var session
    required property var backend
    required property var panelTools
    required property var sections
    property var pageIcons: ({})
    readonly property var sectionIcons: ({
        shortcuts: "bookmarks", music: "audio-x-generic", terminal: "utilities-terminal",
        telegram: "internet-chat", notion: "accessories-text-editor", youtube: "internet-services",
        video: "video-x-generic", jarvis: "audio-input-microphone"
    })
    required property var colorSet
    property bool pageActive:false
    property bool waitingForSessionPrompt:false
    readonly property bool popupOpen:customize.visible || utilityPopup.visible
    readonly property bool wide:width >= 470
    readonly property var prefs:backend.preferences
    readonly property var appearance:prefs.values
    readonly property var desktopActions:"desktopActions" in panelTools ? panelTools.desktopActions : null
    readonly property var controls: "quickControls" in panelTools ? panelTools.quickControls : null
    readonly property int tileHeight: 48
    readonly property string query: searchBox.visible ? searchBox.text.trim().toLocaleLowerCase() : ""
    function matches(row) {
        return !query || [row.title, row.label, row.key, row.id, row.target]
            .some(value => value && String(value).toLocaleLowerCase().includes(query))
    }
    function toggleSearch() {
        if (searchBox.visible) {
            searchBox.clear()
            searchBox.visible = false
            searchButton.forceActiveFocus()
        } else {
            activationRequested()
            searchBox.visible = true
            searchBox.forceActiveFocus()
        }
    }
    Shortcut {
        sequence: "Ctrl+K"
        enabled: home.pageActive && home.visible && !home.popupOpen
        onActivated: home.toggleSearch()
    }
    readonly property var quickCatalog: [
        {id:"settings", title:qsTr("Quick settings"), shortTitle:qsTr("Settings"), iconName:"preferences-system"},
        {id:"tools", title:qsTr("Tools"), iconName:"applications-utilities"},
        {id:"clipboard", title:qsTr("Clipboard"), iconName:"edit-paste"},
        {id:"calendar", title:qsTr("Calendar"), iconName:"view-calendar-month"},
        {id:"search", title:qsTr("KRunner"), iconName:"system-search"},
        {id:"camera", title:qsTr("Camera mirror"), shortTitle:qsTr("Mirror"), iconName:"camera-web"},
        {id:"qr", title:qsTr("QR code"), iconName:"view-barcode-qr"}
    ]
    readonly property var pinnedIds: appearance.mainPinnedItems || []
    readonly property var quickItems: ordered(quickCatalog, appearance.mainQuickOrder || [])
    readonly property var visibleQuick: quickItems.filter(v => !(appearance.mainHiddenQuick || []).includes(v.id) && !pinnedIds.includes("quick/" + v.id) && matches(v))
    readonly property var allPinChoices: pinChoices("quick", quickCatalog).concat(pinChoices("space", sectionItems.filter(v => v.id !== "home")), pinChoices("shortcut", shortcuts), pinChoices("widget", nativeItems))
    readonly property var pinnedItems: pinnedIds.map(id => allPinChoices.find(v => v.id === id)).filter(v => v && !(appearance[v.hiddenField] || []).includes(v.key) && matches(v))
    function pinChoices(group, items) {
        const hiddenField = ({quick:"mainHiddenQuick", space:"mainHiddenSections", shortcut:"mainHiddenShortcuts", widget:"mainHiddenWidgets"})[group]
        return items.map(row => ({id:group + "/" + row.id, key:row.id, group:group, hiddenField:hiddenField, title:row.title || row.label, iconName:row.iconName || (group === "space" ? (pageIcons[row.id] || {}).iconName || sectionIcons[row.id] : ""), iconSource:row.iconSource || (group === "space" ? (pageIcons[row.id] || {}).iconSource : "") || "", available:group !== "widget" || row.canActivate}))
    }
    function openQuick(id) {
        if (id === "clipboard") { if (controls) controls.showClipboard(); return }
        if (id === "search") { if (controls) controls.showLauncher(); return }
        activationRequested()
        const file = ({settings:"DashboardQuickSettings.qml", calendar:"DashboardCalendar.qml", camera:"DashboardCamera.qml", qr:"DashboardQrCode.qml", tools:"IslandUtilities.qml"})[id]
        if (!file) return
        const props = { colorSet: home.colorSet }
        if (id === "settings" || id === "calendar") props.controls = controls
        if (id === "tools") props.store = backend.utilities
        if (id === "calendar") { props.panelTools = panelTools; props.preferences = prefs }
        utilityPopup.page = id
        utilityContent.setSource(Qt.resolvedUrl(file), props)
        utilityPopup.open()
    }
    function openPinned(row) {
        if (row.group === "quick") openQuick(row.key)
        else if (row.group === "space") pageRequested(row.key)
        else if (row.group === "shortcut") launchRequested(row.key)
        else panelTools.activate(row.key)
    }
    readonly property var nativeItems:ordered(panelTools.items.filter(v=>!desktopActions || v.plugin!=="org.kde.plasma.lock_logout"),appearance.mainWidgetOrder || [])
    readonly property var visibleNative:nativeItems.filter(v=>!(appearance.mainHiddenWidgets || []).includes(v.id) && !pinnedIds.includes("widget/" + v.id) && matches(v))
    readonly property var sectionItems:ordered(sections,appearance.mainSectionOrder || [])
    readonly property var visibleSections:sectionItems.filter(v=>v.id!=="home" && !(appearance.mainHiddenSections || []).includes(v.id) && !pinnedIds.includes("space/" + v.id) && matches(v))
    signal activationRequested()
    signal interactionHeld(bool held)
    signal pageRequested(string page)
    signal launchRequested(string id)
    signal outsideRequested(string page)
    readonly property var metricCatalog: [
        {id: "memory", name: "RAM"}, {id: "storage", name: "Storage"},
        {id: "network", name: "Network"}, {id: "battery", name: "Battery"},
        {id: "cpu", name: "CPU"}, {id: "gpu", name: "GPU"}, {id: "temperature", name: qsTr("Temperature")}
    ]
    readonly property var shortcuts: ordered(backend.entries, appearance.mainShortcutOrder || [])
    readonly property var visibleShortcuts: shortcuts.filter(item => !(appearance.mainHiddenShortcuts || []).includes(item.id) && !pinnedIds.includes("shortcut/" + item.id) && matches(item))
    function moved(order, source, target) {
        const result = order.slice()
        const from = result.indexOf(source), to = result.indexOf(target)
        if (from >= 0 && to >= 0) result.splice(to, 0, result.splice(from, 1)[0])
        return result
    }
    function moveShortcut(source, target) {
        const original = prefs.values
        const order = moved(shortcuts.map(item => item.id), source, target)
        const draft = Object.assign({}, original, { mainShortcutOrder: order })
        if (!prefs.save(draft, original)) home.beginCustomize()
    }
    SystemMonitor {
        id: monitor
        objectName: "dashboardMonitor"
        active: home.pageActive && home.visible && !home.popupOpen && enabledMetrics.length > 0
        enabledMetrics: home.metricIds.filter((id, i) => {
            const top = metricScroll.contentItem ? metricScroll.contentItem.contentY : 0
            const cardTop = i * (metricColumn.cardHeight + metricColumn.spacing)
            return cardTop < top + metricScroll.availableHeight && cardTop + metricColumn.cardHeight > top
        })
    }
    Binding {target:home.panelTools;property:"active";value:home.pageActive && home.visible;restoreMode:Binding.RestoreBindingOrValue}
    readonly property var metrics: metricIds.map(id => monitor.metrics.find(item => item.id === id)).filter(item => item)
    readonly property var metricIds: appearance.mainMetrics || ["memory","storage","network","battery"]
    function ordered(items,order){return order.map(id=>items.find(v=>v.id===id)).filter(v=>v).concat(items.filter(v=>!order.includes(v.id)));}
    onPageActiveChanged: {
        if (pageActive && desktopActions) desktopActions.refresh()
        if (!pageActive) {
            if (utilityPopup.visible) utilityPopup.close()
            searchBox.clear()
            searchBox.visible = false
        }
    }
    function requestSessionPrompt(action){
        if(!desktopActions)return;
        waitingForSessionPrompt=true;
        const accepted=action==="logout"?desktopActions.requestLogout():desktopActions.requestHibernate();
        if(accepted)session.collapse();else waitingForSessionPrompt=false;
    }
    Connections {
        target:home.desktopActions
        function onChanged(){
            if(!home.waitingForSessionPrompt || home.desktopActions.busy)return;
            home.waitingForSessionPrompt=false;
            if(home.desktopActions.hasError){home.session.pinned=true;if(home.session.open)home.session.open();}
        }
    }
    function beginCustomize(){activationRequested();prefs.reload();customize.original=JSON.parse(JSON.stringify(prefs.values));customize.draft=JSON.parse(JSON.stringify(prefs.values));customize.open();}
    contentItem:ColumnLayout {
        spacing:12
        RowLayout {
            Layout.fillWidth:true
            ColumnLayout {
                Layout.fillWidth:true;Layout.minimumWidth:0;spacing:3
                QQC2.Label {text:"Main";font.pixelSize:23;font.weight:Font.DemiBold;color:home.colorSet.text;Layout.fillWidth:true;elide:Text.ElideRight}
            }
            DashboardClock {
                appearance:home.appearance;colorSet:home.colorSet
                active:home.pageActive && home.visible && !home.popupOpen
                onCalendarRequested:home.openQuick("calendar")
                Layout.preferredWidth:home.wide?(clockStyle==="analog"?260:250):180
                Layout.maximumWidth:home.width*0.47
                Layout.minimumWidth:0
            }
            IslandToolButton {
                id: searchButton
                objectName: "mainSearchButton"
                icon.name: "edit-find"
                Accessible.name: qsTr("Search Island")
                QQC2.ToolTip.visible: hovered
                QQC2.ToolTip.text: qsTr("Search Island (Ctrl+K)")
                onClicked: home.toggleSearch()
            }
            IslandButton {objectName:"customizeMainButton";text:"Customize";onClicked:home.beginCustomize()}
        }
        IslandTextField {
            id: searchBox
            objectName: "mainSearchField"
            visible: false
            Layout.fillWidth: true
            placeholderText: qsTr("Search apps, shortcuts and panel actions…")
            Accessible.name: qsTr("Search Island")
            Keys.onEscapePressed: home.toggleSearch()
            onAccepted: {
                const rows = home.pinnedItems.concat(home.visibleQuick, home.visibleSections, home.visibleShortcuts, home.visibleNative)
                if (rows.length !== 1) return
                const row = rows[0]
                if (home.pinnedItems.includes(row)) home.openPinned(row)
                else if (home.visibleQuick.includes(row)) home.openQuick(row.id)
                else if (home.visibleSections.includes(row)) home.pageRequested(row.id)
                else if (home.visibleShortcuts.includes(row)) home.launchRequested(row.id)
                else if (row.canActivate) home.panelTools.activate(row.id)
            }
        }
        GridLayout {
            columns:home.wide?2:1;columnSpacing:16;rowSpacing:12
            Layout.fillWidth:true;Layout.fillHeight:true
            QQC2.ScrollView {
                id:metricScroll;visible:home.metricIds.length>0
                Layout.preferredWidth:home.wide?Math.min(190,home.width*0.30):-1;Layout.minimumWidth:home.wide?120:0
                Layout.maximumWidth:home.wide?230:10000;Layout.fillWidth:!home.wide
                Layout.fillHeight:home.wide;Layout.preferredHeight:home.wide?-1:128
                contentWidth:availableWidth;clip:true
                ColumnLayout {id:metricColumn;readonly property int cardHeight:68;width:metricScroll.availableWidth;spacing:8
                    Repeater {model:home.metricIds;MetricCard {
                        required property string modelData
                        Layout.preferredHeight: metricColumn.cardHeight
                        metric: monitor.metrics.find(item => item.id === modelData) || {id: modelData, name: modelData, text: "…", history: []}
                        colorSet: home.colorSet
                        Layout.fillWidth: true
                    }}
                }
            }
            QQC2.ScrollView {
                id:appScroll;Layout.fillWidth:true;Layout.fillHeight:true;Layout.minimumWidth:0
                contentWidth:availableWidth;clip:true
                ColumnLayout {
                    width:appScroll.availableWidth;spacing:12
                    QQC2.Label {
                        visible: !!home.query && !(home.pinnedItems.length + home.visibleQuick.length + home.visibleSections.length
                                  + home.visibleShortcuts.length + home.visibleNative.length)
                        text: qsTr("No matching items")
                        color: home.colorSet.placeholderText
                    }
                    QQC2.Label { visible: home.pinnedItems.length > 0; text: qsTr("Pinned"); font.pixelSize: 12; font.weight: Font.DemiBold; color: home.colorSet.placeholderText }
                    GridLayout {
                        visible: home.pinnedItems.length > 0; columns: appScroll.availableWidth >= 450 ? 3 : 2; uniformCellWidths:true
                        columnSpacing:8; rowSpacing:8; Layout.fillWidth:true
                        Repeater {
                            model: home.pinnedItems
                            IslandButton {
                                required property var modelData
                                objectName: "mainPin-" + modelData.id
                                text: modelData.title
                                enabled: modelData.available
                                icon.name: modelData.iconName || (modelData.iconSource ? "" : "bookmarks")
                                icon.source: modelData.iconSource
                                icon.color: "transparent"
                                Layout.fillWidth:true; Layout.minimumWidth:0; Layout.preferredWidth:1; Layout.preferredHeight:home.tileHeight
                                onClicked:home.openPinned(modelData)
                            }
                        }
                    }
                    QQC2.Label {visible:home.visibleQuick.length>0;text:qsTr("Quick actions");font.pixelSize:12;font.weight:Font.DemiBold;color:home.colorSet.placeholderText}
                    GridLayout {
                        visible:home.visibleQuick.length>0
                        columns:Math.max(1,Math.min(home.visibleQuick.length,Math.floor(appScroll.availableWidth/66))); uniformCellWidths:true;columnSpacing:8;rowSpacing:8;Layout.fillWidth:true
                        Repeater {
                            model:home.visibleQuick
                            IslandButton {
                                required property var modelData
                                objectName:"mainQuick-"+modelData.id
                                text:modelData.shortTitle || modelData.title
                                icon.name:modelData.iconName
                                icon.width:18;icon.height:18
                                display:QQC2.AbstractButton.TextUnderIcon
                                leftPadding:2;rightPadding:2;topPadding:2;bottomPadding:2
                                font.pixelSize:11
                                Accessible.name:modelData.title
                                QQC2.ToolTip.visible:hovered
                                QQC2.ToolTip.text:modelData.title
                                Layout.fillWidth:true;Layout.minimumWidth:0;Layout.preferredWidth:1;Layout.preferredHeight:home.tileHeight
                                onClicked:home.openQuick(modelData.id)
                            }
                        }
                    }
                    QQC2.Label {visible:!!text;text:home.controls?home.controls.status:""; Layout.fillWidth:true;wrapMode:Text.Wrap;color:home.colorSet.placeholderText}
                    QQC2.Label {visible:home.visibleSections.length>0;text:"Apps & spaces";font.pixelSize:12;font.weight:Font.DemiBold;color:home.colorSet.placeholderText}
                    GridLayout {
                        columns:appScroll.availableWidth>=520?3:2;uniformCellWidths:true;columnSpacing:8;rowSpacing:8;Layout.fillWidth:true
                        Repeater {
                            model:home.visibleSections
                            Rectangle {
                                required property var modelData
                                Layout.fillWidth:true;Layout.minimumWidth:0;Layout.preferredWidth:1;Layout.preferredHeight:home.tileHeight
                                radius:12;color:home.colorSet.base;border.color:home.colorSet.mid
                                RowLayout {anchors.fill:parent;anchors.margins:8
                                    IslandToolButton {
                                        id:spaceButton;text:modelData.title;Layout.fillWidth:true;Layout.minimumWidth:0;implicitWidth:1
                                        Accessible.name:"Open "+modelData.title+" in Island";onClicked:home.pageRequested(modelData.id)
                                        readonly property var applicationIcon: home.pageIcons[modelData.id] || ({})
                                        icon.name: applicationIcon.iconName || (applicationIcon.iconSource ? "" : home.sectionIcons[modelData.id] || "applications-development")
                                        icon.source: applicationIcon.iconSource || ""
                                        icon.color: "transparent"
                                        icon.width: 22
                                        icon.height: 22
                                        display: QQC2.AbstractButton.TextBesideIcon
                                        spacing: 8
                                    }
                                    SectionPullHandle {onDraggingChanged:home.interactionHeld(dragging);visible:modelData.id!=="shortcuts" && modelData.id!=="jarvis";onRequested:home.outsideRequested(modelData.id)}
                                }
                            }
                        }
                    }
                    QQC2.Label {visible:home.visibleShortcuts.length>0;text:"Your shortcuts";font.pixelSize:12;font.weight:Font.DemiBold;color:home.colorSet.placeholderText;Layout.topMargin:4}
                    GridLayout {
                        columns:appScroll.availableWidth>=340?2:1;uniformCellWidths:true;columnSpacing:8;rowSpacing:8;Layout.fillWidth:true
                        Repeater {model:home.visibleShortcuts
                            IslandButton {
                                required property var modelData
                                text:modelData.label;Layout.fillWidth:true;Layout.minimumWidth:0;Layout.preferredWidth:1;Layout.preferredHeight:home.tileHeight
                                rightPadding: 30
                                icon.name: modelData.iconName || (modelData.iconSource ? "" : modelData.kind === "project" ? "folder" : modelData.kind === "url" ? "internet-web-browser" : "system-run")
                                icon.source: modelData.iconSource || ""
                                icon.color: "transparent"
                                DashboardDragTarget {
                                    group: "mainShortcuts"
                                    entryId: modelData.id
                                    onReorder: (sourceId, targetId) => home.moveShortcut(sourceId, targetId)
                                }
                                onClicked:home.launchRequested(modelData.id)
                            }
                        }
                    }
                    IslandButton {visible:!home.query;text:"Edit shortcuts";onClicked:home.pageRequested("shortcuts")}
                    QQC2.Label {visible:home.visibleNative.length>0;text:"Your panel";font.pixelSize:12;font.weight:Font.DemiBold;color:home.colorSet.placeholderText;Layout.topMargin:4}
                    GridLayout {
                        visible:home.visibleNative.length>0;columns:appScroll.availableWidth>=520?3:2;uniformCellWidths:true;columnSpacing:8;rowSpacing:8;Layout.fillWidth:true
                        Repeater {model:home.visibleNative
                            IslandButton {
                                required property var modelData
                                objectName:"main-panel-"+modelData.id
                                enabled:modelData.canActivate
                                text:modelData.title;icon.name:modelData.iconName || "preferences-system"
                                Layout.fillWidth:true;Layout.minimumWidth:0;Layout.preferredWidth:1;Layout.preferredHeight:home.tileHeight
                                Accessible.name:"Open native panel widget "+modelData.title
                                onClicked:home.panelTools.activate(modelData.id)
                            }
                        }
                    }
                    QQC2.Label {visible:!!home.desktopActions && !home.query;text:"Session";font.pixelSize:12;font.weight:Font.DemiBold;color:home.colorSet.placeholderText;Layout.topMargin:4}
                    GridLayout {
                        visible:!!home.desktopActions && !home.query;columns:appScroll.availableWidth>=380?3:1
                        columnSpacing:8;rowSpacing:8;Layout.fillWidth:true
                        IslandButton {
                            objectName:"mainSessionLock";text:"Lock";icon.name:"system-lock-screen"
                            Layout.fillWidth:true;Layout.minimumWidth:0;Layout.preferredWidth:1;Layout.preferredHeight:home.tileHeight
                            enabled:!!home.desktopActions && !home.desktopActions.busy
                            onClicked:home.desktopActions.requestLock()
                        }
                        IslandButton {
                            objectName:"mainSessionLogout";text:"Log out…";icon.name:"system-log-out"
                            Layout.fillWidth:true;Layout.minimumWidth:0;Layout.preferredWidth:1;Layout.preferredHeight:home.tileHeight
                            enabled:!!home.desktopActions && !home.desktopActions.busy
                            onClicked:home.requestSessionPrompt("logout")
                        }
                        IslandButton {
                            objectName:"mainSessionHibernate";text:"Hibernate";icon.name:"system-suspend-hibernate"
                            Layout.fillWidth:true;Layout.minimumWidth:0;Layout.preferredWidth:1;Layout.preferredHeight:home.tileHeight
                            enabled:!!home.desktopActions && home.desktopActions.canHibernate && !home.desktopActions.busy
                            QQC2.ToolTip.visible:hovered && !enabled
                            QQC2.ToolTip.text:home.desktopActions?home.desktopActions.hibernateReason:"Unavailable"
                            onClicked:home.requestSessionPrompt("hibernate")
                        }
                    }
                    QQC2.Label {
                        objectName:"mainSessionStatus"
                        textFormat:Text.PlainText
                        text:home.desktopActions?home.desktopActions.status:""
                        visible:!!text;Layout.fillWidth:true;wrapMode:Text.Wrap
                        color:home.desktopActions && home.desktopActions.hasError?"#e2988f":home.colorSet.placeholderText
                    }

                }
            }
        }
    }
    QQC2.Popup {
        id:utilityPopup
        objectName:"dashboardUtilityPopup"
        property string page:""
        parent:QQC2.Overlay.overlay; modal:true; focus:true; padding:12
        width: Math.max(1, Math.min(page === "tools" ? 580 : 450, parent ? parent.width-12 : 430))
        height: Math.max(1, Math.min(page === "tools" ? 520 : 390, parent ? parent.height-12 : 370))
        x:parent?(parent.width-width)/2:0; y:parent?(parent.height-height)/2:0
        background:Rectangle {radius:12;color:home.colorSet.window;border.color:home.colorSet.mid}
        contentItem:ColumnLayout {
            RowLayout {
                visible:utilityPopup.page !== "tools"
                Layout.fillWidth:true
                QQC2.Label {Layout.fillWidth:true; font.bold:true; text:(home.quickCatalog.find(row => row.id === utilityPopup.page) || {}).title || ""}
                IslandToolButton {objectName:"closeDashboardUtility"; icon.name:"window-close"; Accessible.name:qsTr("Close"); onClicked:utilityPopup.close()}
            }
            Loader {
                id: utilityContent
                objectName:"dashboardUtilityContent"
                Layout.fillWidth:true; Layout.fillHeight:true
                active: utilityPopup.visible && home.pageActive
                Connections {target: utilityContent.item; ignoreUnknownSignals:true; function onCloseRequested(){ utilityPopup.close() }}
            }
            QQC2.Label {
                visible:utilityContent.status === Loader.Error
                Layout.fillWidth:true;wrapMode:Text.Wrap
                text:utilityPopup.page === "qr" ? qsTr("The KDE Prison QR component is unavailable.") : qsTr("Could not load this tool.")
            }
        }
    }
    QQC2.Popup {
        id:customize;objectName:"customizeMainPopup"
        property var original:({});property var draft:({})
        parent:QQC2.Overlay.overlay;modal:true;focus:true;padding:16
        width:Math.min(560,parent?parent.width-24:520);height:Math.min(560,parent?parent.height-24:520)
        x:parent?(parent.width-width)/2:0;y:parent?(parent.height-height)/2:0
        closePolicy:QQC2.Popup.CloseOnEscape
        background:Rectangle {radius:16;color:home.colorSet.window;border.color:home.colorSet.mid}
        function change(field,value){const next=JSON.parse(JSON.stringify(draft));next[field]=value;draft=next;}
        function toggle(field,id){const next=JSON.parse(JSON.stringify(draft));let list=(next[field] || []).slice();const index=list.indexOf(id);if(index>=0)list.splice(index,1);else list.push(id);next[field]=list;draft=next;}
        function move(field,id,direction,available){const next=JSON.parse(JSON.stringify(draft));const order=home.ordered(available.map(v=>typeof v==="string"?{id:v}:v),next[field] || []).map(v=>v.id);const a=order.indexOf(id),b=a+direction;if(a<0 || b<0 || b>=order.length)return;[order[a],order[b]]=[order[b],order[a]];next[field]=order;draft=next;}
        function reorder(field, source, target, available) {
            const order = home.ordered(available, draft[field] || []).map(item => item.id)
            if (field === "mainMetrics" && (!draft.mainMetrics.includes(source) || !draft.mainMetrics.includes(target))) return
            change(field, home.moved(order, source, target).filter(id => field !== "mainMetrics" || draft.mainMetrics.includes(id)))
        }
        contentItem:ColumnLayout {
            spacing:10
            QQC2.Label {text:"Make it yours";font.bold:true;font.pixelSize:18}
            QQC2.Label {text:"Choose your clock, then show, hide and arrange dashboard cards.";Layout.fillWidth:true;wrapMode:Text.Wrap;color:home.colorSet.placeholderText}
            QQC2.ScrollView {
                id:customScroll;Layout.fillWidth:true;Layout.fillHeight:true;contentWidth:availableWidth;clip:true
                ColumnLayout {width:customScroll.availableWidth;spacing:6
                    QQC2.Label {text:"Clock";font.bold:true}
                    IslandSwitch {objectName:"mainClockVisibleField";text:"Show clock";checked:customize.draft.mainClockVisible !== false;onToggled:customize.change("mainClockVisible",checked)}
                    IslandComboBox {
                        objectName:"mainClockStyleField";Layout.fillWidth:true;model:["Digital","Analog","Compact"]
                        currentIndex:Math.max(0,["digital","analog","compact"].indexOf(customize.draft.mainClockStyle || "digital"))
                        enabled:customize.draft.mainClockVisible !== false
                        onActivated:customize.change("mainClockStyle",["digital","analog","compact"][currentIndex])
                    }
                    RowLayout {
                        Layout.fillWidth:true
                        IslandSwitch {objectName:"mainClock24HourField";text:"24-hour";checked:customize.draft.mainClock24Hour !== false;onToggled:customize.change("mainClock24Hour",checked)}
                        IslandSwitch {objectName:"mainClockSecondsField";text:"Seconds";checked:customize.draft.mainClockSeconds === true;onToggled:customize.change("mainClockSeconds",checked)}
                        IslandSwitch {objectName:"mainClockDateField";text:"Date";checked:customize.draft.mainClockDate !== false;onToggled:customize.change("mainClockDate",checked)}
                    }
                    QQC2.Label {text:qsTr("Pinned");font.bold:true;Layout.topMargin:8;visible:(customize.draft.mainPinnedItems || []).length>0}
                    Repeater {
                        model:(customize.draft.mainPinnedItems || []).map(id => home.allPinChoices.find(v=>v.id === id)).filter(v=>v)
                        DashboardOrderRow {
                            group:"mainPinnedItems"
                            shown:true
                            onToggled:customize.toggle(group,modelData.id)
                            onStep:direction=>customize.move(group,modelData.id,direction,customize.draft.mainPinnedItems)
                            onReorder:(source,target)=>customize.change(group,home.moved(customize.draft.mainPinnedItems,source,target))
                        }
                    }
                    QQC2.Label {text:qsTr("Quick actions");font.bold:true;Layout.topMargin:8}
                    Repeater {
                        model:home.ordered(home.quickCatalog,customize.draft.mainQuickOrder || [])
                        DashboardOrderRow {
                            group:"mainQuickOrder"
                            pinKey:"quick/"+modelData.id
                            pinned:(customize.draft.mainPinnedItems || []).includes(pinKey)
                            onPinRequested:customize.toggle("mainPinnedItems",pinKey)
                            shown:!(customize.draft.mainHiddenQuick || []).includes(modelData.id)
                            onToggled:customize.toggle("mainHiddenQuick",modelData.id)
                            onStep:direction=>customize.move(group,modelData.id,direction,home.quickCatalog)
                            onReorder:(source,target)=>customize.reorder(group,source,target,home.quickCatalog)
                        }
                    }
                    QQC2.Label {text:"System graphs";font.bold:true;Layout.topMargin:8}
                    Repeater {
                        model: home.ordered(home.metricCatalog, customize.draft.mainMetrics || [])
                        DashboardOrderRow {
                            group: "mainMetrics"
                            shown: (customize.draft.mainMetrics || []).includes(modelData.id)
                            onToggled: customize.toggle("mainMetrics", modelData.id)
                            onStep: direction => customize.move(group, modelData.id, direction, customize.draft.mainMetrics)
                            onReorder: (source, target) => customize.reorder(group, source, target, home.metricCatalog)
                        }
                    }
                    QQC2.Label {visible:home.visibleSections.length>0;text:"Apps & spaces";font.bold:true;Layout.topMargin:8}
                    Repeater {
                        model: home.ordered(home.sections.filter(item => item.id !== "home"), customize.draft.mainSectionOrder || [])
                        DashboardOrderRow {
                            group: "mainSectionOrder"
                            pinKey:"space/"+modelData.id
                            pinned:(customize.draft.mainPinnedItems || []).includes(pinKey)
                            onPinRequested:customize.toggle("mainPinnedItems",pinKey)
                            shown: !(customize.draft.mainHiddenSections || []).includes(modelData.id)
                            onToggled: customize.toggle("mainHiddenSections", modelData.id)
                            onStep: direction => customize.move(group, modelData.id, direction, home.sections.filter(item => item.id !== "home"))
                            onReorder: (source, target) => customize.reorder(group, source, target, home.sections.filter(item => item.id !== "home"))
                        }
                    }
                    QQC2.Label {text:"Native panel cards";font.bold:true;Layout.topMargin:8}
                    Repeater {
                        model: home.ordered(home.nativeItems, customize.draft.mainWidgetOrder || [])
                        DashboardOrderRow {
                            group: "mainWidgetOrder"
                            pinKey:"widget/"+modelData.id
                            pinned:(customize.draft.mainPinnedItems || []).includes(pinKey)
                            onPinRequested:customize.toggle("mainPinnedItems",pinKey)
                            shown: !(customize.draft.mainHiddenWidgets || []).includes(modelData.id)
                            onToggled: customize.toggle("mainHiddenWidgets", modelData.id)
                            onStep: direction => customize.move(group, modelData.id, direction, home.nativeItems)
                            onReorder: (source, target) => customize.reorder(group, source, target, home.nativeItems)
                        }
                    }
                    QQC2.Label {text:"Shortcuts";font.bold:true;Layout.topMargin:8}
                    Repeater {
                        model: home.ordered(home.shortcuts, customize.draft.mainShortcutOrder || [])
                        DashboardOrderRow {
                            group: "mainShortcutOrder"
                            pinKey:"shortcut/"+modelData.id
                            pinned:(customize.draft.mainPinnedItems || []).includes(pinKey)
                            onPinRequested:customize.toggle("mainPinnedItems",pinKey)
                            shown: !(customize.draft.mainHiddenShortcuts || []).includes(modelData.id)
                            onToggled: customize.toggle("mainHiddenShortcuts", modelData.id)
                            onStep: direction => customize.move(group, modelData.id, direction, home.shortcuts)
                            onReorder: (source, target) => customize.reorder(group, source, target, home.shortcuts)
                        }
                    }
                }
            }
            QQC2.Label {text:home.prefs.status;visible:!!text;Layout.fillWidth:true;wrapMode:Text.Wrap;color:home.colorSet.placeholderText}
            RowLayout {
                Item {Layout.fillWidth:true}
                IslandButton {text:"Cancel";onClicked:customize.close()}
                IslandButton {objectName:"applyMainLayout";text:"Apply layout";onClicked:if(home.prefs.save(customize.draft,customize.original))customize.close()}
            }
        }
    }
}
