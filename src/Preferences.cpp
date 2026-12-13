#include "Preferences.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QSaveFile>
#include <QUrl>
#include <cmath>

Preferences::Preferences(QString path, QObject *parent)
    : QObject(parent), m_path(QFileInfo(path).absoluteFilePath())
{
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, [this] { reload(false); });
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, [this] { reload(false); });
    reload();
}
QString Preferences::pathFor(const QString &shortcutPath)
{
    const QFileInfo info(shortcutPath);
    return info.fileName() == "items.json" ? info.dir().filePath("settings.json")
        : info.absoluteFilePath() + ".settings.json";
}
QVariantMap Preferences::defaultValues()
{
    return {{"theme", "dark"}, {"accent", "amber"}, {"hoverEnabled", true},
            {"openDelayMs", 200}, {"closeDelayMs", 700}, {"floatingTopGap", 56},
            {"floatingAlignment", "center"}, {"expandedWidth", 560}, {"floatingCustomPosition",false}, {"floatingPositionX",500}, {"floatingPositionY",0}, {"floatingScreenName",""}, {"floatingCustomSize",false}, {"floatingExpandedWidth",900}, {"floatingExpandedHeight",700}, {"animationsEnabled", true}, {"motionStyle", "minimal"}, {"floatingMotion", "instant"}, {"interfaceStyle", "classic"}, {"motionProfile", "classic"},
            {"calendarAgendaFile", ""}, {"wallpaperImage", ""}, {"wallpaperOpacity", 25}, {"showShortcutDetails", false},
            {"shortcutColumns", 2}, {"shortcutDensity", "compact"}, {"telegramHeaderTrim", 0},
            {"compactMusic", true}, {"compactJarvis", true}, {"compactVolume", true},
            {"compactPower", true}, {"compactBrightness", true}, {"compactHardware", true}, {"compactHeadphones", true}, {"compactTransport", true},
            {"compactJobs", true}, {"compactNotifications", true},
            {"mainClockVisible", true}, {"mainClockStyle", "digital"}, {"mainClock24Hour", true}, {"mainClockSeconds", false}, {"mainClockDate", true},
            {"mainHideNativePanel", true}, {"startupOpenMain", true},
            {"webMemoryMode", "balanced"}, {"webGraphicsMode", "system"},
            {"jarvisEnabled",false}, {"jarvisTelegramEnabled",true}, {"jarvisMicrophoneEnabled",false}, {"jarvisSpeechEnabled",true},
            {"jarvisSpeechEngine","system"}, {"jarvisReadTextReplies",false}, {"jarvisLanguage","default"}, {"jarvisFastConversation",false},
            {"jarvisRecognitionEngine","auto"}, {"jarvisRecognitionPauseMs",800}, {"jarvisMicrophoneTarget",""},
            {"jarvisEnvFile",QDir::homePath()+"/JarvisYnger/.env"}, {"jarvisProjectDirectory",""},
            {"jarvisAssistantEngine","hermes"}, {"jarvisHermesCommand",""}, {"jarvisCommand",""}, {"jarvisModel",""}, {"jarvisAccessMode","danger-full-access"}, {"jarvisWakeWord","Jarvis"}, {"jarvisVoskModelPath",""},
            {"jarvisVoiceProvider","offline"}, {"jarvisGeminiModel","gemini-3.8-live"}, {"jarvisGeminiIdleSeconds",25},
            {"mainMetrics", QStringList{"memory","storage","network","battery"}},
            {"mainQuickOrder", QStringList{}}, {"mainHiddenQuick", QStringList{}}, {"mainPinnedItems", QStringList{}},
            {"mainShortcutOrder", QStringList{}}, {"mainHiddenShortcuts", QStringList{}},
            {"mainSectionOrder", QStringList{}}, {"mainWidgetOrder", QStringList{}}, {"mainHiddenWidgets", QStringList{}}, {"mainHiddenSections", QStringList{}}};
}
bool Preferences::validate(const QVariantMap &input, QVariantMap &values, QString &error)
{
    values = defaultValues();
    for (auto it = input.cbegin(); it != input.cend(); ++it) {
        if (!values.contains(it.key())) { error = "Unknown setting: " + it.key(); return false; }
        values[it.key()] = it.value();
    }
    for (const auto *key : {"theme", "accent", "floatingAlignment", "motionStyle", "floatingMotion", "interfaceStyle", "motionProfile", "calendarAgendaFile", "wallpaperImage", "shortcutDensity", "mainClockStyle", "webMemoryMode", "webGraphicsMode", "floatingScreenName", "jarvisEnvFile", "jarvisProjectDirectory", "jarvisAssistantEngine", "jarvisHermesCommand", "jarvisCommand", "jarvisModel", "jarvisAccessMode", "jarvisWakeWord", "jarvisVoskModelPath", "jarvisVoiceProvider", "jarvisGeminiModel", "jarvisSpeechEngine", "jarvisLanguage", "jarvisRecognitionEngine", "jarvisMicrophoneTarget"}) {
        if (values[key].metaType().id() != QMetaType::QString) {
            error = "Setting must be text: " + QLatin1String(key); return false;
        }
    }
    if (!QStringList{"classic","coucou"}.contains(values["interfaceStyle"].toString()) || !QStringList{"classic","coucou"}.contains(values["motionProfile"].toString()) || !QStringList{"dark", "light", "system"}.contains(values["theme"].toString())
        || !QStringList{"mint", "blue", "violet", "amber"}.contains(values["accent"].toString())
        || !QStringList{"left", "center", "right"}.contains(values["floatingAlignment"].toString())
        || !QStringList{"minimal", "fade", "slide"}.contains(values["motionStyle"].toString())
        || !QStringList{"instant", "soft"}.contains(values["floatingMotion"].toString())) {
        error = "Choose a supported theme, accent and alignment."; return false;
    }
    for (const auto *key : {"compactMusic", "compactJarvis", "compactVolume", "compactJobs", "compactNotifications", "compactPower", "compactBrightness", "compactHardware", "compactHeadphones", "compactTransport", "hoverEnabled", "animationsEnabled", "showShortcutDetails", "mainClockVisible", "mainClock24Hour", "mainClockSeconds", "mainClockDate", "mainHideNativePanel", "startupOpenMain", "floatingCustomPosition", "floatingCustomSize", "jarvisEnabled", "jarvisTelegramEnabled", "jarvisMicrophoneEnabled", "jarvisSpeechEnabled", "jarvisReadTextReplies", "jarvisFastConversation"})
        if (values[key].metaType().id() != QMetaType::Bool) {
            error = "Setting must be true or false: " + QLatin1String(key); return false;
        }
    const auto number = [&](const char *key, int minimum, int maximum, bool fractional = false) {
        const auto type = values[key].metaType().id();
        if (type != QMetaType::Double && type != QMetaType::Int && type != QMetaType::LongLong
            && type != QMetaType::UInt && type != QMetaType::ULongLong) return false;
        const double value = values[key].toDouble();
        if (!std::isfinite(value) || value < minimum || value > maximum) return false;
        if (!fractional && value != std::floor(value)) return false;
        values[key] = fractional ? QVariant(value) : QVariant(int(value)); return true;
    };
    if (!number("openDelayMs", 0, 2000) || !number("closeDelayMs", 100, 5000)
        || !number("floatingTopGap", 0, 2000) || !number("expandedWidth", 420, 1000) || !number("wallpaperOpacity",0,80)
        || !number("floatingPositionX",0,1000,true) || !number("floatingPositionY",0,1000,true) || !number("floatingExpandedWidth",420,3000) || !number("floatingExpandedHeight",320,2160)
        || !number("shortcutColumns",1,4) || !number("telegramHeaderTrim",0,64) || !number("jarvisGeminiIdleSeconds",10,120) || !number("jarvisRecognitionPauseMs",500,2000)) {
        error = "Use whole numbers within the displayed ranges."; return false;
    }
    if(!QStringList{"compact","comfortable"}.contains(values["shortcutDensity"].toString())){error="Choose a supported card density.";return false;}
    if(!QStringList{"digital","analog","compact"}.contains(values["mainClockStyle"].toString())){error="Choose Digital, Analog or Compact clock style.";return false;}
    if(!QStringList{"balanced","low-memory"}.contains(values["webMemoryMode"].toString()) || !QStringList{"system","power-saving"}.contains(values["webGraphicsMode"].toString())){error="Choose a supported web memory and graphics mode.";return false;}
    if(values["floatingScreenName"].toString().size()>256 || !QStringList{"read-only","workspace-write","danger-full-access"}.contains(values["jarvisAccessMode"].toString())){error="Choose a supported Jarvis access mode and monitor.";return false;}
    if(!QStringList{"hermes","codex"}.contains(values["jarvisAssistantEngine"].toString())){
        error="Choose a supported Jarvis assistant.";return false;
    }
    const auto hermesCommand=values["jarvisHermesCommand"].toString();
    if(hermesCommand.size()>1024 || hermesCommand.contains(QChar::Null)){
        error="Use a Hermes command of at most 1024 characters.";return false;
    }
    if(!QStringList{"offline","gemini-live"}.contains(values["jarvisVoiceProvider"].toString()) || values["jarvisGeminiModel"].toString()!="gemini-3.8-live"){
        error="Choose Offline or the supported Gemini Live conversation model.";return false;
    }
    if(!QStringList{"system","piper-gor","piper-denis"}.contains(values["jarvisSpeechEngine"].toString())){
        error="Choose System voice, Armenian Gor or Russian Denis for local replies.";return false;
    }
    if(!QStringList{"default","ru"}.contains(values["jarvisLanguage"].toString())){
        error="Choose the existing language or Russian for local conversation.";return false;
    }
    if(!QStringList{"auto","whisper","vosk"}.contains(values["jarvisRecognitionEngine"].toString())){
        error="Choose Automatic, Russian + English or Existing Vosk model for local recognition.";return false;
    }
    const auto microphoneTarget=values["jarvisMicrophoneTarget"].toString();
    const auto microphoneCodepoints=microphoneTarget.toUcs4();
    if(microphoneCodepoints.size()>256 || microphoneTarget!=microphoneTarget.trimmed() || microphoneTarget.startsWith('-')){
        error="Choose a PipeWire microphone or System default.";return false;
    }
    for(const auto codepoint:microphoneCodepoints){
        const auto category=QChar::category(codepoint);
        if(category==QChar::Other_Control || category==QChar::Other_Format || category==QChar::Other_Surrogate
            || category==QChar::Other_PrivateUse || category==QChar::Other_NotAssigned){
            error="The microphone identifier contains unsupported characters.";return false;
        }
    }
    for(const auto *key:{"jarvisEnvFile","jarvisProjectDirectory","jarvisVoskModelPath"}){
        const auto path=values[key].toString();
        if(path.size()>2048 || path.contains(QChar::Null) || (!path.isEmpty() && !QDir::isAbsolutePath(path))){error="Choose absolute local Jarvis paths.";return false;}
    }
    if(values["jarvisCommand"].toString().size()>1024 || values["jarvisCommand"].toString().contains(QChar::Null) || values["jarvisModel"].toString().size()>128 || values["jarvisModel"].toString().contains(QChar::Null) || values["jarvisWakeWord"].toString().trimmed().isEmpty() || values["jarvisWakeWord"].toString().size()>64){error="Use a short Jarvis command, model and wake word.";return false;}
    const auto agendaPath = values["calendarAgendaFile"].toString();
    if (agendaPath.size() > 2048 || agendaPath.contains(QChar::Null) || (!agendaPath.isEmpty() && !QDir::isAbsolutePath(agendaPath))) {
        error = "Choose a local calendar file."; return false;
    }
    const auto image=values["wallpaperImage"].toString();const QUrl imageUrl(image);
    if(image.size()>2048 || (!image.isEmpty() && !QDir::isAbsolutePath(image) && !(imageUrl.isLocalFile() && imageUrl.host().isEmpty()))){error="Choose a local background image.";return false;}
    for(const auto *key:{"mainMetrics","mainQuickOrder","mainHiddenQuick","mainPinnedItems","mainShortcutOrder","mainHiddenShortcuts","mainSectionOrder","mainWidgetOrder","mainHiddenWidgets","mainHiddenSections"}){
        const auto type=values[key].metaType().id();if(type!=QMetaType::QStringList && type!=QMetaType::QVariantList){error="Dashboard order must be a list.";return false;}
        const auto list=values[key].toList();QStringList normalized;
        if(list.size()>64){error="Too many dashboard entries.";return false;}
        for(const auto &value:list){if(value.metaType().id()!=QMetaType::QString || value.toString().isEmpty() || value.toString().size()>(QLatin1String(key)=="mainPinnedItems"?80:64) || normalized.contains(value.toString())){error="Invalid dashboard entry.";return false;}normalized.append(value.toString());}
        if(QLatin1String(key)=="mainMetrics")for(const auto &id:normalized)if(!QStringList{"memory","storage","network","battery","cpu","gpu","temperature"}.contains(id)){error="Unknown system metric.";return false;}
        values[key]=normalized;
    }
    return true;
}
bool Preferences::read(QVariantMap &values, QString &error) const
{
    const QFileInfo info(m_path);
    if (!info.exists() && !info.isSymLink()) { values = defaultValues(); return true; }
    QFile file(m_path);
    if (!info.isFile() || !file.open(QIODevice::ReadOnly) || file.size() > 16384) {
        error = "Cannot read settings. The original file is preserved."; return false;
    }
    QJsonParseError parse;
    const auto doc = QJsonDocument::fromJson(file.readAll(), &parse);
    if (parse.error != QJsonParseError::NoError || !doc.isObject()) {
        error = "Invalid settings JSON. Repair the file, then Reload."; return false;
    }
    const auto root = doc.object();
    if (root.size() != 2 || root["schemaVersion"] != QJsonValue(1) || !root["settings"].isObject()) {
        error = "Unsupported settings schema. The original file is preserved."; return false;
    }
    return validate(root["settings"].toObject().toVariantMap(), values, error);
}
void Preferences::setState(QString message, bool canEdit)
{
    if (m_status == message && m_canEdit == canEdit) return;
    m_status = std::move(message); m_canEdit = canEdit; emit stateChanged();
}
void Preferences::watch()
{
    // Watch the nearest existing parent, including before the first save.
    auto directory = QFileInfo(m_path).absolutePath();
    while (!QFileInfo(directory).isDir()) {
        const auto parent = QFileInfo(directory).absolutePath();
        if (parent == directory) break;
        directory = parent;
    }
    if (m_watcher.directories() != QStringList{directory}) {
        if (!m_watcher.directories().isEmpty()) m_watcher.removePaths(m_watcher.directories());
        m_watcher.addPath(directory);
    }
    if (QFileInfo(m_path).isFile() && !m_watcher.files().contains(m_path)) m_watcher.addPath(m_path);
}
bool Preferences::reload(bool clearStatus)
{
    QVariantMap latest; QString error;
    const bool ok = read(latest, error);
    if (ok && m_values != latest) { m_values = latest; emit changed(); }
    if (!ok || clearStatus || !m_canEdit) setState(ok ? "" : error, ok);
    watch(); return ok;
}
bool Preferences::save(const QVariantMap &draft, const QVariantMap &original)
{
    QVariantMap proposed; QString error;
    if (!validate(draft, proposed, error)) { setState(error, m_canEdit); return false; }
    if (!QDir().mkpath(QFileInfo(m_path).absolutePath())) {
        setState("Cannot create the settings folder. No changes were saved.", m_canEdit); return false;
    }
    QLockFile lock(m_path + ".lock");
    if (!lock.tryLock(0)) { setState("Settings are being saved elsewhere. Try again.", m_canEdit); return false; }
    QVariantMap latest;
    if (!read(latest, error)) { setState(error, false); return false; }
    QVariantMap snapshot;
    // JavaScript snapshots carry arrays as QVariantList, while the store uses
    // QStringList. Compare validated values without weakening the full snapshot.
    if(original.size()!=defaultValues().size() || !validate(original,snapshot,error)){
        setState("Reopen Settings before saving this draft.",true);return false;
    }
    if (snapshot != latest) {
        if (m_values != latest) { m_values = latest; emit changed(); }
        setState("Settings changed elsewhere. Cancel and reopen Settings before saving.", true); return false;
    }
    // Preserve the exact earlier file before adding dashboard clock preferences.
    if(QFileInfo::exists(m_path)){
        QFile old(m_path);
        if(!old.open(QIODevice::ReadOnly)){setState("Cannot back up the earlier settings.",true);return false;}
        const auto bytes=old.readAll();old.close();
        if(!QJsonDocument::fromJson(bytes).object()["settings"].toObject().contains("mainClockStyle")){
            const auto backup=m_path+".before-v0301.bak";
            if(QFileInfo(backup).isSymLink()){setState("The settings backup is a symbolic link.",true);return false;}
            if(!QFileInfo::exists(backup)){QSaveFile copy(backup);if(!copy.open(QIODevice::WriteOnly) || copy.write(bytes)!=bytes.size() || !copy.commit()){setState("Cannot back up the earlier settings.",true);return false;}}
        }
    }
    const auto data = QJsonDocument(QJsonObject{{"schemaVersion", 1},
        {"settings", QJsonObject::fromVariantMap(proposed)}}).toJson();
    if(data.size()>16384){setState("The dashboard settings are too large. Remove some custom entries and retry.",true);return false;}
    QSaveFile file(m_path);
    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit()) {
        setState("Cannot save settings. No changes were applied.", true); return false;
    }
    if (m_values != proposed) { m_values = proposed; emit changed(); }
    setState("Saved", true); watch(); return true;
}
