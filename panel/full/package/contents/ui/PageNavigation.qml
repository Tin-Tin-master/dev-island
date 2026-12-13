import QtQuick
import QtQuick.Window
import QtQuick.Layouts
import QtQuick.Controls.Basic as QQC2
import DevIslandFeaturesV0350 1.0

QQC2.Control {
    id:nav;objectName:"pageNavigation"
    property var pages:["shortcuts","music","terminal"]
    property var labels:["Shortcuts","Music","Terminal"]
    property var pageIcons: ({})
    property int currentIndex:0
    property bool animationsEnabled:true
    property bool coucouMode:false
    property bool coucouMotion:false
    property string motionStyle:"minimal"
    property real dragDistance:0
    property int revision:0
    readonly property var currentButton:{const r=revision;return tabs.itemAt(Math.max(0,currentIndex));}
    readonly property real selectedX:currentButton?currentButton.x:0
    readonly property real selectedWidth:currentButton?currentButton.width:36
    signal pageRequested(string page)
    signal swipeRequested(int direction)
    implicitWidth:336;implicitHeight:coucouMode?36:38;padding:4
    Accessible.name:"Island pages; drag left or right to switch"
    background:Rectangle {radius:16;color:nav.coucouMode?"transparent":nav.palette.base;border.width:nav.coucouMode?0:1;border.color:nav.palette.mid}
    function glyph(page){if (page === "video") return "▶";return page==="jarvis"?"◎":page==="home"?"⌂":page==="youtube"?"▷":page==="shortcuts"?"⌘":page==="music"?"♫":page==="terminal"?">_":page==="telegram"?"↗":page==="notion"?"N":page==="spotify-web"?"≋":page==="assistant-codex"?"{}":page==="assistant-claude-code"?"✳":page==="assistant-openrouter"?"⇄":"✦";}
    Timer {id:ensure;interval:0;onTriggered:{if(!nav.currentButton)return;const x=nav.currentButton.x;if(x<strip.contentX)strip.contentX=x;else if(x+nav.currentButton.width>strip.contentX+strip.width)strip.contentX=x+nav.currentButton.width-strip.width;}}
    onCurrentIndexChanged:ensure.restart()
    onSelectedXChanged:ensure.restart()
    onSelectedWidthChanged:ensure.restart()
    onWidthChanged:ensure.restart()
    contentItem:Flickable {
        id:strip;clip:true;contentWidth:row.width;contentHeight:height;interactive:contentWidth>width+1;boundsBehavior:Flickable.StopAtBounds
        CoucouMotion {id:position;window:nav.Window.window;enabled:nav.coucouMotion&&nav.animationsEnabled;target:nav.selectedX;response:.3;damping:.8;springOnly:true}
        CoucouMotion {id:extent;window:nav.Window.window;enabled:nav.coucouMotion&&nav.animationsEnabled;target:nav.selectedWidth;response:.3;damping:.8;springOnly:true}
        Rectangle {
            id:selection
            x:nav.coucouMode?position.value:nav.selectedX
            width:nav.coucouMode?Math.max(1,extent.value):nav.selectedWidth;height:strip.height;radius:nav.coucouMode?14:10
            color:nav.coucouMode?nav.palette.alternateBase:nav.palette.highlight
            Behavior on x {enabled:!nav.coucouMode&&nav.animationsEnabled;XAnimator {duration:180;easing.type:Easing.OutCubic}}
        }
        Row {
            id:row;spacing:nav.coucouMode?5:0;height:strip.height;width:implicitWidth
            Repeater {
                id:tabs;model:nav.pages.length
                onItemAdded:{nav.revision++;ensure.restart();}
                onItemRemoved:nav.revision++
                IslandToolButton {
                    required property int index
                    readonly property string page: nav.pages[index] || ""
                    objectName:"nav-"+page
                    width:nav.coucouMode?(checked?Math.min(142,Math.max(88,fullLabel.length*6.4+43)):34):Math.max(56,nav.availableWidth/Math.max(1,nav.pages.length))
                    height:nav.availableHeight
                    readonly property string fullLabel:nav.labels[index]||nav.pages[index]||""
                    readonly property var applicationIcon: nav.pageIcons[page]
                    readonly property bool showIcon: nav.coucouMode && !!applicationIcon && !!(applicationIcon.iconName || applicationIcon.iconSource)
                    icon.name: showIcon ? applicationIcon.iconName || "" : ""
                    icon.source: showIcon ? applicationIcon.iconSource || "" : ""
                    icon.color: "transparent"
                    icon.width: 18
                    icon.height: 18
                    spacing: 5
                    display: showIcon ? (checked ? QQC2.AbstractButton.TextBesideIcon : QQC2.AbstractButton.IconOnly) : QQC2.AbstractButton.TextOnly
                    text:showIcon?fullLabel:nav.coucouMode?nav.glyph(page)+(checked?"  "+fullLabel:""):nav.width/nav.pages.length<70?(fullLabel==="Shortcuts"?"Links":fullLabel==="Terminal"?"Term":fullLabel==="Telegram"?"Tg":fullLabel):fullLabel
                    font.pixelSize:nav.coucouMode?(checked?12:16):nav.width<420?11:13
                    Accessible.name:fullLabel
                    QQC2.ToolTip.text:fullLabel;QQC2.ToolTip.visible:hovered&&(nav.coucouMode||text!==fullLabel)
                    checked:nav.currentIndex===index
                    palette.buttonText:nav.coucouMode?(checked?nav.palette.text:nav.palette.placeholderText):checked?nav.palette.highlightedText:nav.palette.text
                    background:Rectangle {radius:14;color:nav.coucouMode&&parent.hovered&&!parent.checked?nav.palette.button:"transparent"}
                    onClicked:nav.pageRequested(page)
                }
            }
        }
    }
    DragHandler {enabled:!strip.interactive;target:null;acceptedButtons:Qt.LeftButton;yAxis.enabled:false;onActiveTranslationChanged:if(active)nav.dragDistance=activeTranslation.x;onActiveChanged:{if(active)nav.dragDistance=0;else if(Math.abs(nav.dragDistance)>Math.max(42,nav.width*.14))nav.swipeRequested(nav.dragDistance<0?1:-1);}}
}
