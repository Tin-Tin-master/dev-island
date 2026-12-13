#include "Preferences.h"
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QtTest>

class PreferenceTests final : public QObject {
    Q_OBJECT
    static QByteArray bytes(const QString &path) { QFile file(path); return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray(); }
    static bool replace(const QString &path, const QByteArray &data) {
        QSaveFile file(path);
        return file.open(QIODevice::WriteOnly) && file.write(data) == data.size() && file.commit();
    }
private slots:
    void previousJarvisSettingsUseHermesAndKeepTheExplicitCodexLauncher() {
        QTemporaryDir dir;
        const auto path=dir.filePath("settings.json");
        const QByteArray before=R"({"schemaVersion":1,"settings":{"jarvisEnabled":true,"jarvisCommand":"/old/codex","jarvisLanguage":"ru"}})";
        QVERIFY(replace(path,before));
        Preferences prefs(path);
        QCOMPARE(bytes(path),before);
        QCOMPARE(prefs.values()["jarvisAssistantEngine"].toString(),QString("hermes"));
        QVERIFY(prefs.values()["jarvisEnabled"].toBool());
        auto draft=prefs.values();
        draft["jarvisAssistantEngine"]="codex";
        draft["jarvisHermesCommand"]="/custom/hermes";
        QVERIFY(prefs.save(draft,prefs.values()));
        Preferences reopened(path);
        QCOMPARE(reopened.values()["jarvisCommand"].toString(),QString("/old/codex"));
        QCOMPARE(reopened.values()["jarvisHermesCommand"].toString(),QString("/custom/hermes"));
        QCOMPARE(reopened.values()["jarvisAssistantEngine"].toString(),QString("codex"));
        QCOMPARE(reopened.values()["jarvisLanguage"].toString(),QString("ru"));
        auto invalid=reopened.values();invalid["jarvisAssistantEngine"]="unknown";
        QVERIFY(!reopened.save(invalid,reopened.values()));
        invalid=reopened.values();invalid["jarvisHermesCommand"]=QString("a")+QChar::Null+"b";
        QVERIFY(!reopened.save(invalid,reopened.values()));
        Preferences fresh(dir.filePath("fresh.json"));
        QCOMPARE(fresh.values()["jarvisAssistantEngine"].toString(),QString("hermes"));
        QVERIFY(!fresh.values()["jarvisEnabled"].toBool());
    }
    void microphoneTargetMigratesAndPersistsWithoutOverwritingOtherSettings(){
        QTemporaryDir dir;const auto path=dir.filePath("microphone-target.json");
        Preferences prefs(path);QCOMPARE(prefs.values()["jarvisMicrophoneTarget"].toString(),QString());
        QVERIFY(!QFileInfo::exists(path));
        auto draft=prefs.values();draft["jarvisLanguage"]="ru";draft["jarvisMicrophoneTarget"]="alsa_input.pci-0000_00_1f.3.analog-stereo";
        QVERIFY(prefs.save(draft,prefs.values()));
        Preferences loaded(path);QCOMPARE(loaded.values()["jarvisMicrophoneTarget"],draft["jarvisMicrophoneTarget"]);
        QCOMPARE(loaded.values()["jarvisLanguage"].toString(),QString("ru"));
        const auto saved=bytes(path);
        for(const auto &value:QVariantList{true,QString(257,'x'),QString(" target"),QString("-option"),QString("bad\nname"),QString::fromUtf8("bad\u202ename")}){
            auto invalid=loaded.values();invalid["jarvisMicrophoneTarget"]=value;
            QVERIFY(!loaded.save(invalid,loaded.values()));QCOMPARE(bytes(path),saved);
        }
        auto reset=loaded.values();reset["jarvisMicrophoneTarget"]="";
        QVERIFY(loaded.save(reset,loaded.values()));QCOMPARE(loaded.values()["jarvisLanguage"].toString(),QString("ru"));
    }
    void recognitionDefaultsMigrateWithoutRewritingAndChoicesStrictlyRoundTrip(){
        QTemporaryDir dir;const auto path=dir.filePath("settings.json");
        const QByteArray legacy("{\"schemaVersion\":1,\"settings\":{\"jarvisLanguage\":\"ru\",\"jarvisSpeechEngine\":\"piper-denis\",\"jarvisVoskModelPath\":\"/fixture/custom-model\",\"jarvisFastConversation\":true}}");
        QVERIFY(replace(path,legacy));Preferences prefs(path);QCOMPARE(bytes(path),legacy);
        QCOMPARE(prefs.values()["jarvisRecognitionEngine"].toString(),QString("auto"));QCOMPARE(prefs.values()["jarvisRecognitionPauseMs"].toInt(),800);
        for(const auto &engine:{QString("auto"),QString("whisper"),QString("vosk")}){
            for(const int pause:{500,800,2000}){
                auto draft=prefs.values();draft["jarvisRecognitionEngine"]=engine;draft["jarvisRecognitionPauseMs"]=pause;
                QVERIFY(prefs.save(draft,prefs.values()));Preferences reopened(path);QCOMPARE(reopened.values(),draft);
                QCOMPARE(reopened.values()["jarvisVoskModelPath"].toString(),QString("/fixture/custom-model"));
                QCOMPARE(reopened.values()["jarvisLanguage"].toString(),QString("ru"));QCOMPARE(reopened.values()["jarvisSpeechEngine"].toString(),QString("piper-denis"));QVERIFY(reopened.values()["jarvisFastConversation"].toBool());
            }
        }
        const auto saved=bytes(path);
        for(const auto &entry:QList<QPair<QString,QVariant>>{{"jarvisRecognitionEngine","cloud"},{"jarvisRecognitionEngine",""},{"jarvisRecognitionEngine",true},{"jarvisRecognitionEngine",QVariant()},{"jarvisRecognitionPauseMs",499},{"jarvisRecognitionPauseMs",2001},{"jarvisRecognitionPauseMs",800.5},{"jarvisRecognitionPauseMs","800"},{"jarvisRecognitionPauseMs",true},{"jarvisRecognitionPauseMs",QVariant()}}){
            auto invalid=prefs.values();invalid[entry.first]=entry.second;QVERIFY2(!prefs.save(invalid,prefs.values()),qPrintable(entry.first));QCOMPARE(bytes(path),saved);
        }
        Preferences fresh(dir.filePath("fresh-recognition.json"));QCOMPARE(fresh.values()["jarvisRecognitionEngine"].toString(),QString("auto"));QCOMPARE(fresh.values()["jarvisRecognitionPauseMs"].toInt(),800);QVERIFY(!QFileInfo::exists(fresh.path()));
    }
    void fastConversationIsOptInAndStrictlyPersistsAlongsideExistingChoices(){
        QTemporaryDir dir;const auto path=dir.filePath("settings.json");
        const QByteArray legacy("{\"schemaVersion\":1,\"settings\":{\"jarvisSpeechEngine\":\"piper-gor\",\"jarvisVoskModelPath\":\"/fixture/custom-model\",\"theme\":\"light\"}}");
        QVERIFY(replace(path,legacy));Preferences prefs(path);QCOMPARE(bytes(path),legacy);
        QVERIFY(!prefs.values()["jarvisFastConversation"].toBool());
        auto draft=prefs.values();draft["jarvisFastConversation"]=true;QVERIFY(prefs.save(draft,prefs.values()));
        Preferences reopened(path);QCOMPARE(reopened.values(),draft);QVERIFY(reopened.values()["jarvisFastConversation"].toBool());
        QCOMPARE(reopened.values()["jarvisSpeechEngine"].toString(),QString("piper-gor"));
        QCOMPARE(reopened.values()["jarvisVoskModelPath"].toString(),QString("/fixture/custom-model"));
        QCOMPARE(reopened.values()["theme"].toString(),QString("light"));
        const auto saved=bytes(path);
        for(const auto &value:QVariantList{QVariant("true"),QVariant(1),QVariant()}){
            auto invalid=prefs.values();invalid["jarvisFastConversation"]=value;QVERIFY(!prefs.save(invalid,prefs.values()));QCOMPARE(bytes(path),saved);
        }
        Preferences fresh(dir.filePath("new-settings.json"));QVERIFY(!fresh.values()["jarvisFastConversation"].toBool());QVERIFY(!QFileInfo::exists(fresh.path()));
    }
    void russianConversationIsOptInAndPreservesCustomModelsAndOtherVoices(){
        QTemporaryDir dir;const auto path=dir.filePath("settings.json");
        const QByteArray legacy("{\"schemaVersion\":1,\"settings\":{\"jarvisSpeechEngine\":\"piper-gor\",\"jarvisVoskModelPath\":\"/fixture/custom-model\",\"theme\":\"light\"}}");
        QVERIFY(replace(path,legacy));Preferences prefs(path);QCOMPARE(bytes(path),legacy);
        QCOMPARE(prefs.values()["jarvisLanguage"].toString(),QString("default"));
        auto draft=prefs.values();draft["jarvisLanguage"]="ru";draft["jarvisSpeechEngine"]="piper-denis";
        QVERIFY(prefs.save(draft,prefs.values()));Preferences reopened(path);QCOMPARE(reopened.values(),draft);
        QCOMPARE(reopened.values()["jarvisVoskModelPath"].toString(),QString("/fixture/custom-model"));
        QCOMPARE(reopened.values()["theme"].toString(),QString("light"));
        const auto saved=bytes(path);
        for(const auto &value:QVariantList{QVariant("de"),QVariant(true),QVariant(1),QVariant()}){
            auto invalid=prefs.values();invalid["jarvisLanguage"]=value;QVERIFY(!prefs.save(invalid,prefs.values()));QCOMPARE(bytes(path),saved);
        }
        draft=prefs.values();draft["jarvisLanguage"]="default";draft["jarvisSpeechEngine"]="piper-gor";
        QVERIFY(prefs.save(draft,prefs.values()));QCOMPARE(prefs.values()["jarvisSpeechEngine"].toString(),QString("piper-gor"));
        Preferences fresh(dir.filePath("fresh-language.json"));QCOMPARE(fresh.values()["jarvisLanguage"].toString(),QString("default"));
        QVERIFY(!QFileInfo::exists(fresh.path()));
    }
    void localGorVoiceIsOptInAndRoundTripsWithoutChangingExistingOptions(){
        QTemporaryDir dir;const auto path=dir.filePath("settings.json");
        const QByteArray legacy("{\"schemaVersion\":1,\"settings\":{\"jarvisEnabled\":true,\"jarvisSpeechEnabled\":true,\"jarvisVoiceProvider\":\"offline\",\"theme\":\"light\"}}");
        QVERIFY(replace(path,legacy));Preferences prefs(path);QCOMPARE(bytes(path),legacy);
        QCOMPARE(prefs.values()["jarvisSpeechEngine"].toString(),QString("system"));QVERIFY(!prefs.values()["jarvisReadTextReplies"].toBool());
        auto draft=prefs.values();draft["jarvisSpeechEngine"]="piper-gor";draft["jarvisReadTextReplies"]=true;
        QVERIFY(prefs.save(draft,prefs.values()));Preferences reopened(path);QCOMPARE(reopened.values(),draft);
        QCOMPARE(reopened.values()["jarvisVoiceProvider"].toString(),QString("offline"));QCOMPARE(reopened.values()["theme"].toString(),QString("light"));
        const auto saved=bytes(path);
        for(const auto &entry:QList<QPair<QString,QVariant>>{{"jarvisSpeechEngine","cloud-voice"},{"jarvisSpeechEngine",true},{"jarvisSpeechEngine",QVariant()},{"jarvisReadTextReplies","true"},{"jarvisReadTextReplies",1},{"jarvisReadTextReplies",QVariant()}}){
            auto invalid=prefs.values();invalid[entry.first]=entry.second;QVERIFY2(!prefs.save(invalid,prefs.values()),qPrintable(entry.first));QCOMPARE(bytes(path),saved);
        }
        Preferences fresh(dir.filePath("fresh.json"));QCOMPARE(fresh.values()["jarvisSpeechEngine"].toString(),QString("system"));QVERIFY(!fresh.values()["jarvisReadTextReplies"].toBool());
        QVERIFY(!QFileInfo::exists(fresh.path()));
    }
    void liveConversationOptionsPreserveLegacyDefaultsAndRejectOtherModels(){
        QTemporaryDir dir;const auto path=dir.filePath("settings.json");
        const QByteArray legacy("{\"schemaVersion\":1,\"settings\":{\"jarvisEnabled\":true,\"jarvisCommand\":\"local-codex\",\"jarvisVoskModelPath\":\"/fixture/offline-model\",\"theme\":\"light\"}}");
        QVERIFY(replace(path,legacy));Preferences prefs(path);QCOMPARE(bytes(path),legacy);
        QCOMPARE(prefs.values()["jarvisVoiceProvider"].toString(),QString("offline"));
        QCOMPARE(prefs.values()["jarvisGeminiModel"].toString(),QString("gemini-3.8-live"));
        QCOMPARE(prefs.values()["jarvisGeminiIdleSeconds"].toInt(),25);
        QCOMPARE(prefs.values()["jarvisCommand"].toString(),QString("local-codex"));
        auto draft=prefs.values();draft["jarvisVoiceProvider"]="gemini-live";draft["jarvisGeminiIdleSeconds"]=10;
        QVERIFY(prefs.save(draft,prefs.values()));Preferences reopened(path);QCOMPARE(reopened.values(),draft);
        QCOMPARE(reopened.values()["jarvisVoskModelPath"].toString(),QString("/fixture/offline-model"));
        QCOMPARE(reopened.values()["theme"].toString(),QString("light"));
        draft=prefs.values();draft["jarvisGeminiIdleSeconds"]=120;QVERIFY(prefs.save(draft,prefs.values()));
        const auto saved=bytes(path);
        for(const auto &entry:QList<QPair<QString,QVariant>>{{"jarvisVoiceProvider","paid-fallback"},{"jarvisVoiceProvider",true},{"jarvisGeminiModel","another-model"},{"jarvisGeminiModel",""},{"jarvisGeminiModel",QVariant()},{"jarvisGeminiIdleSeconds",9},{"jarvisGeminiIdleSeconds",121},{"jarvisGeminiIdleSeconds",25.5},{"jarvisGeminiIdleSeconds","25"},{"jarvisGeminiIdleSeconds",true}}){
            auto invalid=prefs.values();invalid[entry.first]=entry.second;QVERIFY2(!prefs.save(invalid,prefs.values()),qPrintable(entry.first));QCOMPARE(bytes(path),saved);
        }
        Preferences fresh(dir.filePath("new-settings.json"));QCOMPARE(fresh.values()["jarvisVoiceProvider"].toString(),QString("offline"));
        QVERIFY(!QFileInfo::exists(fresh.path()));
    }
    void optionalJarvisAndMouseGeometryPreserveOldSettingsAndValidateNewFields(){
        QTemporaryDir dir;const auto path=dir.filePath("settings.json");
        const QByteArray original("{\"schemaVersion\":1,\"settings\":{\"theme\":\"light\",\"expandedWidth\":680}}");
        QVERIFY(replace(path,original));Preferences prefs(path);QCOMPARE(bytes(path),original);
        QVERIFY(!prefs.values()["jarvisEnabled"].toBool());QVERIFY(!prefs.values()["floatingCustomPosition"].toBool());
        QVERIFY(!prefs.values()["floatingCustomSize"].toBool());QCOMPARE(prefs.values()["expandedWidth"].toInt(),680);
        auto draft=prefs.values();draft["jarvisEnabled"]=true;draft["jarvisAccessMode"]="danger-full-access";
        draft["jarvisEnvFile"]=dir.filePath("private.env");draft["jarvisProjectDirectory"]=dir.path();
        draft["floatingCustomPosition"]=true;draft["floatingPositionX"]=800.375;draft["floatingPositionY"]=350.125;
        draft["floatingCustomSize"]=true;draft["floatingExpandedWidth"]=1400;draft["floatingExpandedHeight"]=900;draft["floatingScreenName"]="Display 2";
        QVERIFY(prefs.save(draft,prefs.values()));Preferences reopened(path);QCOMPARE(reopened.values(),draft);
        QCOMPARE(reopened.values()["theme"].toString(),QString("light"));QCOMPARE(reopened.values()["expandedWidth"].toInt(),680);
        const auto saved=bytes(path);
        for(const auto &entry:QList<QPair<QString,QVariant>>{{"jarvisEnabled","yes"},{"jarvisAccessMode","sudo"},{"jarvisEnvFile","relative.env"},{"jarvisProjectDirectory","../project"},{"jarvisWakeWord",""},{"floatingPositionX",1001},{"floatingPositionY",-1},{"floatingExpandedWidth",319},{"floatingExpandedHeight",220}}){
            auto invalid=prefs.values();invalid[entry.first]=entry.second;QVERIFY(!prefs.save(invalid,prefs.values()));QCOMPARE(bytes(path),saved);
        }
    }
    void resourceModesKeepExistingSettingsAndRejectUnsupportedValues(){
        QTemporaryDir dir;const auto path=dir.filePath("settings.json");
        const QByteArray old("{\"schemaVersion\":1,\"settings\":{\"theme\":\"light\",\"wallpaperImage\":\"/home/fixture/background.png\"}}");
        QVERIFY(replace(path,old));Preferences prefs(path);
        QCOMPARE(bytes(path),old);QCOMPARE(prefs.values()["webMemoryMode"].toString(),QString("balanced"));
        QCOMPARE(prefs.values()["webGraphicsMode"].toString(),QString("system"));
        auto draft=prefs.values();draft["webMemoryMode"]="low-memory";draft["webGraphicsMode"]="power-saving";
        QVERIFY(prefs.save(draft,prefs.values()));Preferences reopened(path);QCOMPARE(reopened.values(),draft);
        QCOMPARE(reopened.values()["theme"].toString(),QString("light"));
        QCOMPARE(reopened.values()["wallpaperImage"].toString(),QString("/home/fixture/background.png"));
        const auto saved=bytes(path);
        for(const auto &entry:QList<QPair<QString,QVariant>>{{"webMemoryMode","disabled"},{"webMemoryMode",true},{"webGraphicsMode","force-nvidia"},{"webGraphicsMode",0}}){
            auto invalid=prefs.values();invalid[entry.first]=entry.second;QVERIFY(!prefs.save(invalid,prefs.values()));QCOMPARE(bytes(path),saved);
        }
    }
    void currentDashboardSettingsAreBackedUpBeforeAddingClockFields(){
        QTemporaryDir dir;const auto path=dir.filePath("settings.json");
        auto old=Preferences::defaultValues();
        for(const auto *key:{"mainClockVisible","mainClockStyle","mainClock24Hour","mainClockSeconds","mainClockDate","mainHideNativePanel","startupOpenMain"})old.remove(key);
        const auto original=QJsonDocument(QJsonObject{{"schemaVersion",1},{"settings",QJsonObject::fromVariantMap(old)}}).toJson();
        QVERIFY(replace(path,original));Preferences prefs(path);QCOMPARE(bytes(path),original);
        auto draft=prefs.values();draft["mainClockStyle"]="analog";
        QVERIFY(prefs.save(draft,prefs.values()));QCOMPARE(bytes(path+".before-v0301.bak"),original);
    }
    void mainClockAndPresentationOptionsRoundTripAndRejectInvalidTypes(){
        QTemporaryDir dir;Preferences prefs(dir.filePath("settings.json"));auto draft=prefs.values();
        QVERIFY(draft["mainClockVisible"].toBool());QCOMPARE(draft["mainClockStyle"].toString(),QString("digital"));
        QVERIFY(draft["mainClock24Hour"].toBool());QVERIFY(!draft["mainClockSeconds"].toBool());
        QVERIFY(draft["mainHideNativePanel"].toBool());QVERIFY(draft["startupOpenMain"].toBool());
        draft["mainClockVisible"]=false;draft["mainClockStyle"]="analog";draft["mainClock24Hour"]=false;
        draft["mainClockSeconds"]=true;draft["mainClockDate"]=false;draft["mainHideNativePanel"]=false;draft["startupOpenMain"]=false;
        QVERIFY(prefs.save(draft,prefs.values()));Preferences again(prefs.path());QCOMPARE(again.values(),draft);
        auto compact=draft;compact["mainClockStyle"]="compact";QVERIFY(prefs.save(compact,prefs.values()));
        const auto saved=bytes(prefs.path());
        for(const auto &entry:QList<QPair<QString,QVariant>>{{"mainClockStyle","unknown"},{"mainClockStyle",0},{"mainClockVisible",1},{"mainClock24Hour","true"},{"mainClockSeconds",0},{"mainClockDate",QVariant()},{"mainHideNativePanel","false"},{"startupOpenMain",1}}){
            auto invalid=prefs.values();invalid[entry.first]=entry.second;
            QVERIFY2(!prefs.save(invalid,prefs.values()),qPrintable(entry.first));QCOMPARE(bytes(prefs.path()),saved);
        }
    }
    void dashboardAndWallpaperRoundTripWithoutResettingOtherSettings(){
        QTemporaryDir dir;Preferences first(dir.filePath("settings.json"));auto draft=first.values();
        draft["wallpaperImage"]=dir.filePath("a background #1.png");draft["wallpaperOpacity"]=45;draft["shortcutColumns"]=3;draft["shortcutDensity"]="compact";draft["showShortcutDetails"]=false;
        draft["mainMetrics"]=QStringList{"network","memory"};draft["mainHiddenSections"]=QStringList{"notion"};draft["mainWidgetOrder"]=QStringList{"67","54"};draft["telegramHeaderTrim"]=32;
        QVERIFY(first.save(draft,first.values()));Preferences again(first.path());QVERIFY(again.canEdit());QCOMPARE(again.values(),draft);
        const auto saved=bytes(first.path());for(const auto &bad:QList<QPair<QString,QVariant>>{{"wallpaperImage","https://example.com/picture.png"},{"wallpaperImage","file://other-host/picture.png"},{"wallpaperOpacity",81},{"shortcutColumns",0},{"mainMetrics",QStringList{"unknown"}},{"mainWidgetOrder",QStringList{"54","54"}},{"telegramHeaderTrim",65}}){auto invalid=draft;invalid[bad.first]=bad.second;QVERIFY(!first.save(invalid,draft));QCOMPARE(bytes(first.path()),saved);}
    }
    void defaultsDoNotCreateOrRewriteFiles() {
        QTemporaryDir dir; const auto path = dir.filePath("settings.json");
        Preferences prefs(path);
        QCOMPARE(prefs.values(), Preferences::defaultValues()); QVERIFY(prefs.canEdit());
        QVERIFY(!QFileInfo::exists(path));
        QCOMPARE(Preferences::pathFor(dir.filePath("items.json")), path);
        QCOMPARE(Preferences::pathFor(dir.filePath("preview.json")), dir.filePath("preview.json.settings.json"));
        QVERIFY(replace(path, "{\"schemaVersion\":1,\"settings\":{\"theme\":\"light\"}}"));
        const auto original = bytes(path); QVERIFY(prefs.reload());
        QCOMPARE(prefs.values()["theme"].toString(), "light");
        QCOMPARE(prefs.values()["expandedWidth"].toInt(), 560); QCOMPARE(bytes(path), original);
    }
    void oldMotionSettingsAreReadWithoutRewritingAndBackedUpOnSave(){
        QTemporaryDir dir;const auto path=dir.filePath("settings.json");const QByteArray old("{\"schemaVersion\":1,\"settings\":{\"theme\":\"light\"}}");QVERIFY(replace(path,old));Preferences prefs(path);QCOMPARE(bytes(path),old);QCOMPARE(prefs.values()["floatingMotion"].toString(),QString("instant"));
        auto draft=prefs.values();draft["floatingMotion"]="soft";QVERIFY(prefs.save(draft,prefs.values()));QCOMPARE(bytes(path+".before-v0301.bak"),old);QCOMPARE(prefs.values()["floatingMotion"].toString(),QString("soft"));
    }
    void saveRoundTripsAllSettingsAndBounds() {
        QTemporaryDir dir; const auto path = dir.filePath("settings.json"); Preferences prefs(path);
        auto proposed = prefs.values();
        proposed["floatingMotion"] = "soft"; proposed["theme"] = "system"; proposed["accent"] = "violet"; proposed["hoverEnabled"] = false;
        proposed["openDelayMs"] = 0; proposed["closeDelayMs"] = 5000; proposed["floatingTopGap"] = 2000;
        proposed["floatingAlignment"] = "right"; proposed["expandedWidth"] = 1000; proposed["animationsEnabled"] = false;
        QVERIFY(prefs.save(proposed, prefs.values())); Preferences again(path);
        QCOMPARE(again.values(), proposed); QCOMPARE(prefs.values(), proposed);
        auto minimums = proposed; minimums["openDelayMs"] = 2000; minimums["closeDelayMs"] = 100;
        minimums["floatingTopGap"] = 0; minimums["expandedWidth"] = 420;
        QVERIFY(again.save(minimums, again.values())); QVERIFY(prefs.reload()); QCOMPARE(prefs.values(), minimums);
    }
    void invalidValuesNeverChangeSavedData() {
        QTemporaryDir dir; const auto path = dir.filePath("settings.json"); Preferences prefs(path);
        QVERIFY(prefs.save(prefs.values(), prefs.values())); const auto saved = bytes(path);
        const QList<QPair<QString,QVariant>> bad{{"floatingMotion","bounce"}, {"theme", "sepia"}, {"theme", 1}, {"accent", "red"},
            {"floatingAlignment", "bottom"}, {"hoverEnabled", "false"}, {"animationsEnabled", 0},
            {"openDelayMs", -1}, {"openDelayMs", 2001}, {"closeDelayMs", 99}, {"closeDelayMs", 5001},
            {"floatingTopGap", 2001}, {"expandedWidth", 419}, {"expandedWidth", 1001},
            {"openDelayMs", 12.5}, {"openDelayMs", "200"}, {"expandedWidth", true},
            {"theme", QVariant()}, {"futureSetting", true}};
        for (const auto &entry : bad) {
            auto draft = prefs.values(); draft[entry.first] = entry.second;
            QVERIFY2(!prefs.save(draft, prefs.values()), qPrintable(entry.first)); QCOMPARE(bytes(path), saved);
        }
    }
    void corruptedAndFutureFilesArePreservedThenCanRecover() {
        QTemporaryDir dir; const auto path = dir.filePath("settings.json"); Preferences prefs(path);
        auto valid = prefs.values(); valid["theme"] = "light"; QVERIFY(prefs.save(valid, prefs.values()));
        const auto saved = bytes(path);
        const QList<QByteArray> bad{"{broken", "[]", "{\"schemaVersion\":2,\"settings\":{}}",
            "{\"schemaVersion\":1,\"settings\":null}", "{\"schemaVersion\":1,\"settings\":{\"theme\":null}}",
            "{\"schemaVersion\":1,\"settings\":{\"unknown\":1}}", "{\"schemaVersion\":1,\"settings\":{},\"future\":1}", QByteArray(16385, ' ')};
        for (const auto &data : bad) {
            QVERIFY(replace(path,data)); QVERIFY(!prefs.reload()); QVERIFY(!prefs.canEdit());
            QCOMPARE(prefs.values(), valid); QVERIFY(!prefs.save(Preferences::defaultValues(), valid)); QCOMPARE(bytes(path), data);
        }
        QVERIFY(replace(path,saved)); QVERIFY(prefs.reload()); QVERIFY(prefs.canEdit()); QCOMPARE(prefs.values(), valid);
    }
    void staleSnapshotsAndLocksDoNotOverwriteChanges() {
        QTemporaryDir dir; const auto path = dir.filePath("settings.json"); Preferences first(path), second(path);
        const auto old = first.values(); auto remote = old; remote["accent"] = "blue";
        QVERIFY(second.save(remote, second.values())); const auto saved = bytes(path);
        auto draft = old; draft["expandedWidth"] = 800;
        QVERIFY(!first.save(draft, old)); QCOMPARE(bytes(path), saved); QCOMPARE(first.values(), remote);
        QVERIFY(first.status().contains("changed elsewhere"));
        QTest::qWait(50); QVERIFY(first.status().contains("changed elsewhere")); // watcher must not hide the conflict
        QLockFile lock(path + ".lock"); QVERIFY(lock.tryLock(0));
        QVERIFY(!first.save(draft, first.values())); QCOMPARE(bytes(path), saved); lock.unlock();
        QVERIFY(first.reload()); draft = first.values(); draft["expandedWidth"] = 800;
        QVERIFY(first.save(draft, first.values())); QCOMPARE(first.values()["expandedWidth"].toInt(), 800);
        QVERIFY(!first.save(draft, {}));
    }
    void watcherSurvivesAtomicReplacementCreationAndRemoval() {
        QTemporaryDir dir; const auto path = dir.filePath("new/deep/settings.json"); Preferences first(path), second(path);
        for (const auto *accent : {"blue", "violet", "mint"}) {
            auto draft = second.values(); draft["accent"] = accent;
            QVERIFY(second.save(draft, second.values()));
            QTRY_COMPARE(first.values()["accent"].toString(), QLatin1String(accent));
        }
        auto changed = second.values(); changed["theme"] = "light";
        QVERIFY(second.save(changed, second.values())); QTRY_COMPARE(first.values()["theme"].toString(), "light");
        QVERIFY(QFile::remove(path)); QTRY_COMPARE(first.values(), Preferences::defaultValues()); QVERIFY(!QFileInfo::exists(path));
        QVERIFY(QDir().mkdir(path)); QVERIFY(!first.reload()); QVERIFY(!first.save(changed, first.values())); QVERIFY(QFileInfo(path).isDir());
    }
};
QTEST_GUILESS_MAIN(PreferenceTests)
#include "test_preferences.moc"
