import QtQuick

QtObject {
    id: colors
    property var settings: ({theme: "dark", accent: "amber"})
    property bool musicMode: false
    property color artworkAccent: "#356453"
    property color musicTone: artworkAccent
    property real musicMix: musicMode ? 1 : 0
    Behavior on musicTone { enabled: colors.musicMode && colors.settings.animationsEnabled !== false && (colors.settings.motionProfile==="coucou" || colors.settings.motionStyle!=="minimal"); ColorAnimation { duration: 600; easing.type: Easing.InOutSine } }
    Behavior on musicMix { enabled: colors.settings.animationsEnabled !== false && (colors.settings.motionProfile==="coucou" || colors.settings.motionStyle!=="minimal"); NumberAnimation { duration: 320; easing.type: Easing.InOutCubic } }
    function mix(a: color,b: color,t: real): color { return Qt.rgba(a.r+(b.r-a.r)*t,a.g+(b.g-a.g)*t,a.b+(b.b-a.b)*t,1); }
    readonly property color musicBackground: Qt.tint("#101113",Qt.rgba(musicTone.r,musicTone.g,musicTone.b,0.24))
    property SystemPalette system: SystemPalette { colorGroup: SystemPalette.Active }
    property var platformPalette: null
    readonly property var desktop: platformPalette || system
    readonly property bool coucou: settings.interfaceStyle === "coucou"
    readonly property bool nativeTheme: settings.theme === "system"
    readonly property bool light: settings.theme === "light" || (nativeTheme && desktop.window.r + desktop.window.g + desktop.window.b > 1.5)
    readonly property color background: mix(nativeTheme ? desktop.window : light ? "#f3f6f7" : coucou ? "#000000" : "#0d0e10",musicBackground,musicMix)
    readonly property color text: mix(nativeTheme ? desktop.windowText : light ? "#182b34" : coucou ? "#f5f6f8" : "#f0f1ed","#f5f5f5",musicMix)
    readonly property color muted: coucou && !light && musicMix===0 ? "#9398a1" : Qt.tint(background, Qt.rgba(text.r, text.g, text.b, 0.68))
    readonly property color base: mix(nativeTheme ? desktop.base : light ? "#ffffff" : Qt.tint(background, Qt.rgba(text.r,text.g,text.b,0.025)),Qt.tint(musicBackground,"#0cffffff"),musicMix)
    readonly property color row: coucou && !light && musicMix===0 ? "#141518" : Qt.tint(Qt.tint(background, Qt.rgba(text.r, text.g, text.b, light ? 0.04 : 0.045)), Qt.rgba(accent.r, accent.g, accent.b, 0.025))
    readonly property color accent: settings.accent === "amber" ? (light ? "#8e6c00" : "#eed05c") : settings.accent === "blue" ? (light ? "#235fad" : "#8bbdff")
        : settings.accent === "violet" ? (light ? "#7345aa" : "#c9a8ff") : (light ? "#166d56" : "#75e0bd")
    readonly property color userHighlight: settings.accent === "amber" ? (light ? "#9c7700" : "#ddbd46") : settings.accent === "blue" ? "#315f99" : settings.accent === "violet" ? "#73509c" : "#316b58"
    readonly property color highlight: mix(userHighlight,"#1ed760",musicMix)
    readonly property color button: coucou && !light && musicMix===0 ? "#0e0f11" : Qt.tint(background, Qt.rgba(text.r, text.g, text.b, 0.055))
    readonly property color hover: coucou && !light && musicMix===0 ? "#1d1f23" : Qt.tint(background, Qt.rgba(accent.r, accent.g, accent.b, 0.13))
    readonly property color border: coucou && !light && musicMix===0 ? "#191a1d" : Qt.tint(background, Qt.rgba(text.r, text.g, text.b, light ? 0.18 : 0.10))
    readonly property color accentText: mix(settings.accent === "amber" && !light ? "#19170d" : "#ffffff","#08140c",musicMix)
    readonly property color error: light ? "#9b2525" : "#ffa9a9"
    readonly property color disabledText: Qt.tint(background, Qt.rgba(text.r, text.g, text.b, 0.38))
}
