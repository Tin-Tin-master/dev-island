import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic as QQC2

ColumnLayout {
    id: settings
    required property var preferences
    property var jarvisController:null
    property var colorSet:null
    property var original: ({})
    property var sizeDraft: ({})
    readonly property bool popupOpen: jarvisSettings.popupOpen || wallpaperPicker.visible || clockStyle.popup.visible || cardDensity.popup.visible || webMemory.popup.visible || webGraphics.popup.visible || theme.popup.visible || accent.popup.visible || alignment.popup.visible || motion.popup.visible || floatingMotion.popup.visible || interfaceStyle.popup.visible || motionProfile.popup.visible
    readonly property bool canSave: preferences.canEdit
    signal activationRequested()
    signal saved()
    signal sessionRequested()
    spacing: 8
    function setDraft(values) {
        jarvisSettings.setDraft(values);
        compactMusic.checked = values.compactMusic !== false
        compactJarvis.checked = values.compactJarvis !== false
        compactVolume.checked = values.compactVolume !== false
        compactJobs.checked = values.compactJobs !== false
        compactTransport.checked = values.compactTransport !== false
        compactBrightness.checked = values.compactBrightness !== false
        compactPower.checked = values.compactPower !== false
        compactHardware.checked = values.compactHardware !== false
        compactHeadphones.checked = values.compactHeadphones !== false
        compactNotifications.checked = values.compactNotifications !== false
        clockVisible.checked=values.mainClockVisible !== false;
        clockStyle.currentIndex=Math.max(0,["digital","analog","compact"].indexOf(values.mainClockStyle || "digital"));
        clock24Hour.checked=values.mainClock24Hour !== false;clockSeconds.checked=values.mainClockSeconds === true;clockDate.checked=values.mainClockDate !== false;
        hideNativePanel.checked=values.mainHideNativePanel !== false;startupOpenMain.checked=values.startupOpenMain !== false;
        webMemory.currentIndex=values.webMemoryMode==="low-memory"?1:0;webGraphics.currentIndex=values.webGraphicsMode==="power-saving"?1:0;
        wallpaperPath.text=values.wallpaperImage || "";wallpaperOpacity.value=values.wallpaperOpacity===undefined?25:values.wallpaperOpacity;
        cardColumns.value=values.shortcutColumns || 2;cardDensity.currentIndex=values.shortcutDensity==="comfortable"?1:0;details.checked=values.showShortcutDetails===true;telegramTrim.value=values.telegramHeaderTrim || 0;
        interfaceStyle.currentIndex=values.interfaceStyle==="coucou"?1:0;motionProfile.currentIndex=values.motionProfile==="coucou"?1:0;
        theme.currentIndex = ["dark", "light", "system"].indexOf(values.theme);
        accent.currentIndex = ["mint", "blue", "violet", "amber"].indexOf(values.accent);
        hover.checked = values.hoverEnabled;
        openDelay.value = values.openDelayMs; closeDelay.value = values.closeDelayMs;
        alignment.currentIndex = ["left", "center", "right"].indexOf(values.floatingAlignment);
        topGap.value = values.floatingTopGap
        sizeDraft = values
        expandedWidth.value = values.floatingCustomSize ? values.floatingExpandedWidth : values.expandedWidth
        expandedHeight.value = values.floatingCustomSize ? values.floatingExpandedHeight : 700
        animations.checked = values.animationsEnabled;
        floatingMotion.currentIndex=Math.max(0,["instant","soft"].indexOf(values.floatingMotion));
        motion.currentIndex = Math.max(0,["minimal","fade","slide"].indexOf(values.motionStyle));
    }
    function begin() {
        preferences.reload();
        original = JSON.parse(JSON.stringify(preferences.values));
        setDraft(original);
    }
    function save() {
        const draft = Object.assign({},original,{mainClockVisible:clockVisible.checked,mainClockStyle:["digital","analog","compact"][clockStyle.currentIndex],mainClock24Hour:clock24Hour.checked,mainClockSeconds:clockSeconds.checked,mainClockDate:clockDate.checked,mainHideNativePanel:hideNativePanel.checked,startupOpenMain:startupOpenMain.checked,wallpaperImage:wallpaperPath.text.trim(),wallpaperOpacity:wallpaperOpacity.value,shortcutColumns:cardColumns.value,shortcutDensity:["compact","comfortable"][cardDensity.currentIndex],showShortcutDetails:details.checked,telegramHeaderTrim:telegramTrim.value,interfaceStyle:["classic","coucou"][interfaceStyle.currentIndex],motionProfile:["classic","coucou"][motionProfile.currentIndex],theme: ["dark", "light", "system"][theme.currentIndex],
            accent: ["mint", "blue", "violet", "amber"][accent.currentIndex],
            hoverEnabled: hover.checked, openDelayMs: openDelay.value, closeDelayMs: closeDelay.value,
            floatingAlignment: ["left", "center", "right"][alignment.currentIndex],
            floatingTopGap: topGap.value, animationsEnabled: animations.checked,
            motionStyle:["minimal","fade","slide"][motion.currentIndex],
            floatingMotion:["instant","soft"][floatingMotion.currentIndex]});
        draft.floatingCustomSize = sizeDraft.floatingCustomSize === true || expandedWidth.value > 1000 || expandedHeight.value !== 700
        draft.expandedWidth = draft.floatingCustomSize ? sizeDraft.expandedWidth : expandedWidth.value
        draft.floatingExpandedWidth = draft.floatingCustomSize ? expandedWidth.value : sizeDraft.floatingExpandedWidth
        draft.floatingExpandedHeight = draft.floatingCustomSize ? expandedHeight.value : sizeDraft.floatingExpandedHeight
        draft.compactMusic = compactMusic.checked
        draft.compactJarvis = compactJarvis.checked
        draft.compactVolume = compactVolume.checked
        draft.compactJobs = compactJobs.checked
        draft.compactTransport = compactTransport.checked
        draft.compactBrightness = compactBrightness.checked
        draft.compactPower = compactPower.checked
        draft.compactHardware = compactHardware.checked
        draft.compactHeadphones = compactHeadphones.checked
        draft.compactNotifications = compactNotifications.checked
        draft.webMemoryMode=["balanced","low-memory"][webMemory.currentIndex];
        draft.webGraphicsMode=["system","power-saving"][webGraphics.currentIndex];
        jarvisSettings.appendDraft(draft);
        if (preferences.save(draft, original)) saved();
    }
    QQC2.Label { text: "Island settings"; font.bold: true }
    RowLayout {
        Layout.fillWidth:true
        IslandComboBox {id:interfaceStyle;objectName:"settingsInterfaceStyleField";Layout.fillWidth:true;model:["Classic interface","Coucou interface · no character"];Accessible.name:"Interface comparison"}
        IslandComboBox {id:motionProfile;objectName:"settingsMotionProfileField";Layout.fillWidth:true;model:["Classic motion","Coucou spring motion"];Accessible.name:"Animation engine comparison"}
    }
    IslandButton { objectName: "sessionSettingsButton"; text: "Modes & startup…"; onClicked: settings.sessionRequested() }
    QQC2.Label {
        Layout.fillWidth: true
        text: "Apply saves these settings for both modes. Cancel keeps the current settings."
        color: palette.placeholderText; wrapMode: Text.Wrap
    }
    RowLayout {
        Layout.fillWidth: true
        IslandComboBox {
            id: theme; objectName: "settingsThemeField"
            Layout.fillWidth: true
            model: ["Dark", "Light", "System"]
            Accessible.name: "Island theme"
        }
        IslandComboBox {
            id: accent; objectName: "settingsAccentField"
            Layout.fillWidth: true
            model: ["Mint", "Blue", "Violet", "Amber"]
            Accessible.name: "Island accent color"
        }
    }
    QQC2.Label {text:"Main menu";font.bold:true;Layout.topMargin:6}
    IslandSwitch {id:hideNativePanel;objectName:"settingsHideNativePanel";text:"Hide native panel row while Island is expanded"}
    QQC2.Label {text:"The original panel row returns when Island collapses. Its dashboard cards stay available.";Layout.fillWidth:true;wrapMode:Text.Wrap;color:palette.placeholderText}
    IslandSwitch {id:startupOpenMain;objectName:"settingsStartupOpenMain";text:"Open main menu at login"}
    QQC2.Label {text:"Applies to the enabled Dev Island login startup entry.";Layout.fillWidth:true;wrapMode:Text.Wrap;color:palette.placeholderText}
    QQC2.Label {text:"Performance";font.bold:true;Layout.topMargin:6}
    IslandComboBox {id:webMemory;objectName:"settingsWebMemoryMode";Layout.fillWidth:true;model:["Balanced · keep opened web pages ready","Low memory · close idle web pages after 60 s"];Accessible.name:"Web page memory use"}
    QQC2.Label {text:"Low memory keeps sign-in, but idle web pages reload when reopened; unsent text may be lost. Music, YouTube and Telegram stay open.";Layout.fillWidth:true;wrapMode:Text.Wrap;color:palette.placeholderText}
    IslandComboBox {id:webGraphics;objectName:"settingsWebGraphicsMode";Layout.fillWidth:true;model:["System graphics","Power saving · avoid discrete GPU offload"];Accessible.name:"Embedded app graphics preference"}
    QQC2.Label {text:"Applies when an embedded app next starts. Power saving prefers the system's default GPU; the panel itself uses Plasma's GPU. Hardware acceleration stays enabled.";Layout.fillWidth:true;wrapMode:Text.Wrap;color:palette.placeholderText}
    JarvisSettings {id:jarvisSettings;controller:settings.jarvisController;Layout.fillWidth:true;onActivationRequested:settings.activationRequested()}
    QQC2.Label { text: "Closed Island"; font.bold: true; Layout.topMargin: 6 }
    IslandSwitch { id: compactMusic; text: "Current track" }
    IslandSwitch { id: compactJarvis; text: "Jarvis activity" }
    IslandSwitch { id: compactVolume; text: "Volume changes" }
    IslandSwitch { id: compactJobs; text: "File transfer progress" }
    IslandSwitch { id: compactTransport; text: "Playback controls on the compact cover" }
    IslandSwitch { id: compactBrightness; text: "Screen and keyboard brightness" }
    IslandSwitch { id: compactPower; text: "Charging, battery and power profile" }
    IslandSwitch { id: compactHardware; text: "Microphone, keyboard and wireless changes" }
    IslandSwitch { id: compactHeadphones; text: "Bluetooth headphone connection and low charge" }
    IslandSwitch { id: compactNotifications; text: "Active notifications" }
    QQC2.Label {text:"Clock";font.bold:true;Layout.topMargin:6}
    IslandSwitch {id:clockVisible;objectName:"settingsClockVisible";text:"Show clock in Main and the closed Island"}
    IslandComboBox {id:clockStyle;objectName:"settingsClockStyle";Layout.fillWidth:true;model:["Digital","Analog","Compact"];enabled:clockVisible.checked;Accessible.name:"Main menu clock style"}
    RowLayout {
        Layout.fillWidth:true
        IslandSwitch {id:clock24Hour;objectName:"settingsClock24Hour";text:"24-hour time";enabled:clockVisible.checked}
        IslandSwitch {id:clockSeconds;objectName:"settingsClockSeconds";text:"Seconds";enabled:clockVisible.checked}
        IslandSwitch {id:clockDate;objectName:"settingsClockDate";text:"Date";enabled:clockVisible.checked}
    }
    QQC2.Label {text:"Background & cards";font.bold:true;Layout.topMargin:6}
    RowLayout {
        Layout.fillWidth:true
        IslandTextField {id:wallpaperPath;objectName:"settingsWallpaperPath";Layout.fillWidth:true;placeholderText:"Local background image (optional)";selectByMouse:true}
        IslandButton {objectName:"chooseWallpaperButton";text:"Choose…";onClicked:wallpaperPicker.open()}
        IslandToolButton {text:"×";Accessible.name:"Remove wallpaper";onClicked:wallpaperPath.clear()}
    }
    IslandFilePicker {id:wallpaperPicker;objectName:"wallpaperPicker";title:"Choose background";colorSet:settings.colorSet;nameFilters:["*.png","*.jpg","*.jpeg","*.webp","*.bmp","*.avif"];onActivationRequested:settings.activationRequested();onChosen:files=>wallpaperPath.text=files[0]}
    GridLayout {
        columns:2;Layout.fillWidth:true
        QQC2.Label {text:"Image strength";Layout.fillWidth:true}
        QQC2.SpinBox {id:wallpaperOpacity;objectName:"settingsWallpaperOpacity";from:0;to:80;stepSize:5;editable:true}
        QQC2.Label {text:"Shortcut columns";Layout.fillWidth:true}
        QQC2.SpinBox {id:cardColumns;objectName:"settingsCardColumns";from:1;to:4;editable:true}
        QQC2.Label {text:"Card size";Layout.fillWidth:true}
        IslandComboBox {id:cardDensity;objectName:"settingsCardDensity";model:["Compact","Comfortable"]}
        QQC2.Label {text:"Telegram header trim (px)";Layout.fillWidth:true}
        QQC2.SpinBox {id:telegramTrim;objectName:"settingsTelegramTrim";from:0;to:64;stepSize:4;editable:true}
    }
    IslandSwitch {id:details;objectName:"settingsShortcutDetails";text:"Show shortcut paths and addresses"}
    QQC2.Label {text:"Telegram uses content-only fullscreen. If your build still draws its own title strip, trim only that strip here; 0 keeps all content.";wrapMode:Text.Wrap;Layout.fillWidth:true;color:palette.placeholderText}
    IslandSwitch { id: hover; objectName: "settingsHoverField"; text: "Open on hover — clicking always works" }
    GridLayout {
        columns: 2
        Layout.fillWidth: true
        QQC2.Label { text: "Open delay (0–2000 ms)"; Layout.fillWidth: true }
        QQC2.SpinBox { id: openDelay; objectName: "settingsOpenDelayField"; from: 0; to: 2000; stepSize: 50; editable: true; Accessible.name: "Hover open delay in milliseconds" }
        QQC2.Label { text: "Close delay (100–5000 ms)"; Layout.fillWidth: true }
        QQC2.SpinBox { id: closeDelay; objectName: "settingsCloseDelayField"; from: 100; to: 5000; stepSize: 50; editable: true; Accessible.name: "Close delay in milliseconds" }
    }
    IslandSwitch { id: animations; objectName: "settingsAnimationsField"; text: "Enable animations" }
    IslandComboBox {id:motion;objectName:"settingsMotionField";model:["Minimal · light page fade","Fade · pages","Slide · pages"];Layout.fillWidth:true;enabled:animations.checked;Accessible.name:"Motion style"}
    QQC2.Label { text: "Floating window"; font.bold: true; Layout.topMargin: 6 }
    QQC2.Label {
        Layout.fillWidth: true
        text: "Plasma controls the closed panel’s position, thickness and length."
        color: palette.placeholderText; wrapMode: Text.Wrap
    }
    IslandComboBox {id:floatingMotion;objectName:"settingsFloatingMotionField";Layout.fillWidth:true;model:["Instant open / close","Soft Floating · 180 ms open / 340 ms close"];enabled:animations.checked;Accessible.name:"Floating opening and closing motion"}
    GridLayout {
        columns: 2
        Layout.fillWidth: true
        QQC2.Label { text: "Horizontal position"; Layout.fillWidth: true }
        IslandComboBox { id: alignment; objectName: "settingsAlignmentField"; model: ["Left", "Center", "Right"]; Accessible.name: "Floating horizontal position" }
        QQC2.Label { text: "Top gap (0–2000 px)"; Layout.fillWidth: true }
        QQC2.SpinBox { id: topGap; objectName: "settingsTopGapField"; from: 0; to: 2000; stepSize: 4; editable: true; Accessible.name: "Floating top gap in logical pixels" }
    }
    QQC2.Label { text: "Open size in Panel and Floating"; font.bold: true; Layout.topMargin: 6 }
    GridLayout {
        columns: 2
        Layout.fillWidth: true
        QQC2.Label { text: "Width (px)"; Layout.fillWidth: true }
        QQC2.SpinBox { id: expandedWidth; objectName: "settingsWidthField"; from: 420; to: 3000; stepSize: 20; editable: true; Accessible.name: "Expanded Island width in logical pixels" }
        QQC2.Label { text: "Height (px)"; Layout.fillWidth: true }
        QQC2.SpinBox { id: expandedHeight; objectName: "settingsHeightField"; from: 320; to: 2160; stepSize: 20; editable: true; Accessible.name: "Expanded Island height in logical pixels" }
    }
    QQC2.Label {text:"Drag the top grip to move Floating. Resize from its lower-right corner to change the open size in both modes.";Layout.fillWidth:true;wrapMode:Text.Wrap;color:palette.placeholderText}
    IslandButton {objectName:"resetFloatingGeometry";text:"Reset floating position and size";onClicked:{const d=Object.assign({},settings.original,{floatingCustomPosition:false,floatingCustomSize:false,floatingScreenName:""});if(settings.preferences.save(d,settings.original))settings.begin();}}
    QQC2.Label {
        objectName: "settingsStatusLabel"
        Layout.fillWidth: true
        text: settings.preferences.status
        color: palette.placeholderText; wrapMode: Text.Wrap
    }
}
