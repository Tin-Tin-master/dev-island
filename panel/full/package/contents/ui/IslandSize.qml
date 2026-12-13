import QtQuick

QtObject {
    required property var settings
    required property real availableWidth
    required property real availableHeight
    property real screenHeight: availableHeight
    property real topGap: settings.floatingTopGap || 0
    property real previewWidth: 0
    property real previewHeight: 0
    readonly property int width: bounded(previewWidth || (settings.floatingCustomSize ? settings.floatingExpandedWidth : settings.expandedWidth) || 560, availableWidth - 24)
    readonly property int height: bounded(previewHeight || (settings.floatingCustomSize ? settings.floatingExpandedHeight : 700), Math.min(availableHeight, screenHeight - topGap) - 24)
    function bounded(value, available) { return Math.max(1, Math.round(Math.min(value, available))) }
}
