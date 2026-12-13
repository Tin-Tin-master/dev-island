import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic as QQC2

Rectangle {
    id:card
    required property var metric
    required property var colorSet
    implicitHeight:68;implicitWidth:160
    radius:14;color:colorSet.base;border.color:colorSet.mid
    onMetricChanged:graph.requestPaint()
    ColumnLayout {
        anchors.fill:parent;anchors.margins:7;spacing:2
        QQC2.Label {text:card.metric.name;font.pixelSize:11;color:card.colorSet.placeholderText;Layout.fillWidth:true}
        QQC2.Label {text:card.metric.text;textFormat:Text.PlainText;font.pixelSize:12;font.weight:Font.DemiBold;Layout.fillWidth:true;elide:Text.ElideRight;color:card.colorSet.text}
        Canvas {
            id:graph;Layout.fillWidth:true;Layout.fillHeight:true
            onWidthChanged:requestPaint()
            onHeightChanged:requestPaint()
            onPaint:{
                const c=getContext("2d");c.reset();c.clearRect(0,0,width,height);
                const data=card.metric.history || [];if(!data.length)return;
                const percent=["memory","battery","cpu","gpu","temperature"].includes(card.metric.id);
                let maximum=1;if(!percent){maximum=1024;for(let i=0;i<data.length;++i)maximum=Math.max(maximum,data[i]);maximum*=1.15;}
                c.strokeStyle=card.colorSet.highlight;c.lineWidth=1.7;c.lineJoin="round";c.beginPath();
                for(let i=0;i<data.length;++i){const x=width*(i/Math.max(1,data.length-1)),y=height-2-Math.max(0,Math.min(1,data[i]/maximum))*(height-4);if(i)c.lineTo(x,y);else c.moveTo(x,y);}
                if(data.length===1)c.lineTo(width,height-2-Math.max(0,Math.min(1,data[0]/maximum))*(height-4));
                c.stroke();
            }
        }
    }
}
