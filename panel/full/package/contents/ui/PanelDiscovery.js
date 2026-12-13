// Match the actual containment object, not a helper implemented by one QML
// revision. In particular, Plasma 6.6.6 has itemFor() but no reorderApplets().
function findNativeRow(start, expectedContainment) {
    if (!expectedContainment || expectedContainment.pluginName !== "org.kde.panel") return null;
    let item = start;
    for (let depth = 0; item && depth < 64; ++depth, item = item.parent) {
        if (item.plasmoid === expectedContainment && typeof item.itemFor === "function") return item;
    }
    return null;
}

function findNativeLayout(start, containmentItem) {
    let item = start;
    for (let depth = 0; item && item !== containmentItem && depth < 64; item = item.parent, ++depth) {
        if (typeof item.rows === "number" && typeof item.columns === "number"
                && typeof item.rowSpacing === "number" && item.parent
                && item.parent.parent === containmentItem) return item;
    }
    return null;
}

function isExpandedPopup(item) {
    // Full representations displayed inline can report expanded permanently.
    // A popup keeps its compact control visible in the panel.
    return !!(item && item.expanded && item.compactRepresentationItem
        && item.compactRepresentationItem.visible);
}
