import QtQuick
import QtQuick.Layouts
import DevIslandTests 1.0
import "../panel/full/package/contents/ui" as Island
import "../panel/full/package/contents/ui/PanelDiscovery.js" as Discovery

PanelInputWindow {
    id: scene
    width: emulatePanelLength && !requestedPanelFill ? requestedPanelWidth : nativePreferredWidth
    height: committedThickness + surfaceInset
    property bool holdSurfaceConfigure:false
    property int committedThickness:44
    property int surfaceInset:0
    property bool emulateNativeBackground:false
    color:emulateNativeBackground?"transparent":"white"
    onHoldSurfaceConfigureChanged:if(!holdSurfaceConfigure)committedThickness=view.thickness
    function commitSurfaceSize(){committedThickness=view.thickness;}
    visible: true
    inputContainment: row
    panelShell: shellRoot
    enforceInputRegion: true
    property bool emulateAutoHide: false
    property bool nativeContainsMouse: true
    property alias visibilityLease: panelLease
    property real secondOpacity: 0.72
    property real nativeGridOpacity:1
    property bool emulateFocusIndicator:false
    property bool emulatePanelLength: false
    property real nativePreferredWidth: 900
    readonly property real requestedPanelWidth: row.Layout.preferredWidth
    readonly property bool requestedPanelFill: row.Layout.fillWidth
    property real nativeFocusOpacity:0.76
    property alias nativeFocusIndicator:nativeFocusFrame
    property int secondClicks: 0
    property int nativeClicks: 0
    property string lastActivatedId: ""
    property string lastProjectAction: ""
    property string lastProjectId: ""
    property alias backendObject: fixtureBackend
    property alias nativeRow: row
    property alias nativeWidget: widget
    property alias nativeSecondWidget: secondWidget
    property alias nativeOriginalTransform: originalGridShift
    property alias nativeGrid: grid
    property alias nativeDropArea: dropArea
    property alias nativeShell: shellRoot
    property alias fakeView: view
    property alias sessionObject: drawerState
    property var hostObject: null
    QtObject { id: view; property int thickness: 44;onThicknessChanged:if(!scene.holdSurfaceConfigure)scene.committedThickness=thickness }
    QtObject {
        id: fixtureBackend
        property var entries: [
            {id: "github", label: "GitHub", target: "https://github.com"},
            {id: "notion", label: "Notion", target: "https://www.notion.so"},
            {id: "clion", label: "CLion", target: "clion"},
            {id: "terminal", label: "Terminal", target: "konsole"}
        ]
        property bool canEdit: true
        property QtObject preferences: QtObject {
            signal changed()
            property var values: ({theme: "dark", accent: "mint", hoverEnabled: true,
                openDelayMs: 200, closeDelayMs: 700, floatingTopGap: 56,
                floatingAlignment: "center", expandedWidth: 560, animationsEnabled: true})
            readonly property var defaults: values
            property string status: ""
            property bool canEdit: true
            function reload() { return true; }
            function save(draft, original) { return false; }
        }
        property var groups: ["General"]
        signal changed()
        property string status: "Ready"
        property bool hasError: false
        function reload() { return true; }
    }
    Island.DrawerState {
        id: drawerState
        closeDelay: 40
        hovered: scene.hostObject ? scene.hostObject.hovered : false
    }
    Island.PanelVisibilityLease {
        id: panelLease
        containment: row.plasmoid
        holdStatus: 3
        active: scene.hostObject ? scene.hostObject.visibilityLeaseActive : drawerState.opened
        restoreAllowed: !drawerState.popupOpen
    }
    Timer {
        interval: 40
        running: scene.emulateAutoHide && !scene.nativeContainsMouse && row.plasmoid.status < 3
        onTriggered: scene.hide()
    }
    Item {
        id: shellRoot
        anchors.fill: parent
        // Panel.qml's independently owned SVG mask can remain bar-sized even
        // after the native window/containment has expanded.
        property Item containment: row
        property var panelMask: scene.nativePanelMask
        onPanelMaskChanged: scene.refreshInputRegion()
        readonly property point floatingTranslucentItemOffset: Qt.point(0,0)
        // Panel.qml draws this independently of containment backgroundHints.
        Rectangle {
            id:nativeFocusFrame
            anchors.fill:parent
            z:4
            property string imagePath:"widgets/tabbar"
            property string prefix:"north-active-tab"
            visible:scene.emulateFocusIndicator
            opacity:scene.nativeFocusOpacity
            color:"transparent";border.width:8;border.color:"#909c99";radius:14
        }
        Item {
            id: nativeParent
            width: scene.width
            height: scene.committedThickness
            Rectangle {
                anchors.fill:parent;z:-.5;color:"#909c99"
                visible:scene.emulateNativeBackground && row.plasmoid.backgroundHints!==0
            }
            Item {
                id: row
                Layout.fillWidth: true
                Layout.preferredWidth: scene.nativePreferredWidth
                anchors.fill: parent
                property QtObject plasmoid: QtObject {
                    property int backgroundHints: 7
                    property int status: 1
                    readonly property string pluginName: "org.kde.panel"
                }
                function itemFor(applet) { return widget; }
                Item {
                    id: dropArea
                    anchors.fill: parent
                    anchors.bottomMargin: 0
                    GridLayout {
                        id: grid
                        opacity:scene.nativeGridOpacity
                        transform: Translate {id:originalGridShift;x:0}
                        rows: 1
                        columns: 3
                        width: row.width
                        height: row.height - dropArea.anchors.topMargin - dropArea.anchors.bottomMargin
                        rowSpacing: 0
                        columnSpacing: 0
                        Item {
                            id: wrapper
                            property QtObject plasmoid:QtObject {property string title:"Fixture first native";property string pluginName:"fixture.first";signal activated();onActivated:scene.nativeClicks++}
                            property bool isAppletContainer: true
                            property int availHeight: row.height - Layout.topMargin - Layout.bottomMargin
                            Layout.minimumHeight: availHeight
                            Layout.preferredHeight: availHeight
                            Layout.maximumHeight: availHeight
                            Layout.minimumWidth: 200
                            Layout.preferredWidth: 200
                            Layout.maximumWidth: 200
                            Rectangle {
                                id: widget
                                anchors.fill: parent
                                color: "#274958"
                                property string retainedConfig: "original-calendar-config"
                                MouseArea { anchors.fill: parent; onClicked: scene.nativeClicks++ }
                            }
                        }
                        Item {
                            property QtObject plasmoid:QtObject {property string title:"Fixture second native";property string pluginName:"fixture.second";signal activated();onActivated:scene.secondClicks++}
                            property bool isAppletContainer: true
                            property int availHeight: row.height
                            opacity: scene.secondOpacity
                            Layout.minimumHeight:availHeight;Layout.preferredHeight:availHeight;Layout.maximumHeight:availHeight
                            Layout.preferredWidth:70;Layout.minimumWidth:70;Layout.maximumWidth:70
                            Rectangle {id:secondWidget;anchors.fill:parent;color:"#446633";MouseArea{anchors.fill:parent;onClicked:scene.secondClicks++}}
                        }
                        Item { Layout.fillWidth: true; Layout.fillHeight: true }
                    }
                }
            }
        }
    }
    Component {
        id: factory
        Island.PanelHost {
            motionStyle:"slide"
            containment: row
            appletLayout: grid
            panelWindow: view
            barHeight: 44
            targetWidth: scene.emulatePanelLength ? 720 : (parent ? parent.width : 0)
            onCompactBackgroundTapped: drawerState.open()
            onCompactThicknessChangedByPlasma: value => barHeight = value
            animationsEnabled: false
            targetDrawerHeight: 240
            attached: true
            opened: drawerState.opened
            drawer: Component {
                Island.ShortcutDrawer {
                    nativeStripHeight: 56
                    backend: fixtureBackend
                    session: drawerState
                    onLaunchRequested: entryId => { scene.lastActivatedId = entryId; drawerState.pendingActivation = true; }
                    onProjectActionRequested: (entryId, action) => { scene.lastProjectId = entryId; scene.lastProjectAction = action; }
                }
            }
        }
    }
    function createHost() { hostObject = factory.createObject(scene); return hostObject; }
    function discoverFromNativeWidget() { return Discovery.findNativeRow(widget, row.plasmoid); }
    function discoverLayout() { return Discovery.findNativeLayout(widget, row); }
}
