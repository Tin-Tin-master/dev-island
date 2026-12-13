// GIO headers precede Qt's signals macro.
#include <gio/gdesktopappinfo.h>
#include "SessionControl.h"
#include "ModeState.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QProcess>
#include <QProcessEnvironment>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QUuid>
#include <QtTest>
#include <algorithm>

class SessionTests final : public QObject {
    Q_OBJECT
    QTemporaryDir temp;
    QString statePath;
    SessionOptions options;
    bool write(const QString &path, const QByteArray &data) {
        QSaveFile file(path); return file.open(QIODevice::WriteOnly) && file.write(data) == data.size() && file.commit();
    }
    QByteArray read(const QString &path) { QFile file(path); return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray(); }
    QJsonObject state() { return QJsonDocument::fromJson(read(statePath)).object(); }
    void setState(const QString &key, const QJsonValue &value) { auto data = state(); data[key] = value; QVERIFY(write(statePath, QJsonDocument(data).toJson())); }
    QList<QStringList> calls() {
        QList<QStringList> result;
        for (const auto &line : read(statePath + ".calls").split('\n')) {
            if (line.isEmpty()) continue; QStringList args;
            for (const auto &value : QJsonDocument::fromJson(line).array()) args.append(value.toString());
            result.append(args);
        }
        return result;
    }
    bool requestedFloating(bool web=false) {
        for(const auto &args:calls())
            if(args.size()==(web?6:5) && args.mid(0,4)==QStringList{"--config",options.configPath,"--show","--request-token"}
                && !QUuid(args[4]).isNull() && (!web || args[5]=="--spotify-web"))return true;
        return false;
    }
    void wait(SessionControl &control) { QTRY_VERIFY_WITH_TIMEOUT(!control.busy(), 5000); }
private slots:
    void initTestCase() { QVERIFY(temp.isValid()); }
    void init() {
        const auto dir = temp.filePath(QUuid::createUuid().toString(QUuid::WithoutBraces)); QVERIFY(QDir().mkpath(dir));
        statePath = dir + "/fixture.json";
        qputenv("DEV_ISLAND_SESSION_FIXTURE", statePath.toUtf8());
        const QJsonArray panels{
            QJsonObject{{"id",25},{"type","org.kde.panel"},{"location","bottom"},{"screen",0},{"widgets",QJsonArray{}}},
            QJsonObject{{"id",49},{"type","org.kde.panel"},{"location","top"},{"screen",0},{"widgets",QJsonArray{}}}};
        QVERIFY(write(statePath,QJsonDocument(QJsonObject{{"panels",panels}}).toJson()));
        options = {QStringLiteral(ISLAND_SESSION_RECORDER), {}, {}, dir + "/my profile.json",
            dir + "/autostart/dev-island-floating.desktop", dir + "/roots", false, true, false};
        options.modePath=dir+"/mode.json";
        options.floatingReadyTimeoutMs=300;
    }
    void startupRoundTripRetainsPinnedExecAndDisablesWithHidden() {
        SessionControl control(options); QVERIFY(!control.autostartEnabled());
        control.setAutostart(true); QVERIFY(control.busy()); wait(control); QVERIFY2(!control.hasError(), qPrintable(control.status()));
        QVERIFY(control.autostartEnabled()); const auto saved = read(options.autostartPath);
        QVERIFY(saved.contains("--startup")); QVERIFY(!saved.contains("--reuse")); QVERIFY(saved.contains("--config")); QVERIFY(saved.contains("X-DevIsland-Version=0.35.0"));
        SessionControl loaded(options); QVERIFY(loaded.autostartEnabled());
        loaded.setAutostart(false); wait(loaded); QVERIFY(!loaded.hasError()); QVERIFY(!loaded.autostartEnabled());
        QVERIFY(read(options.autostartPath).contains("Hidden=true"));
        loaded.setAutostart(true); wait(loaded); QVERIFY(loaded.autostartEnabled());
        QVERIFY(!QFileInfo::exists(options.configPath)); // session controls do not initialize or rewrite shortcuts
    }
    void startupExecActuallyLaunchesLiteralDifficultPathsThroughGio() {
        const auto folder = QFileInfo(statePath).absolutePath() + "/bin space ' \" $ ` \\";
        options.configPath += " percent% equals= quote' \" $ ` \\";
        QVERIFY(QDir().mkpath(folder)); options.executable = folder + "/dev-island";
        QVERIFY(QFile::copy(QStringLiteral(ISLAND_SESSION_RECORDER), options.executable));
        SessionControl control(options); control.setAutostart(true); wait(control); QVERIFY2(!control.hasError(),qPrintable(control.status()));
        auto *info = g_desktop_app_info_new_from_filename(QFile::encodeName(options.autostartPath).constData()); QVERIFY(info);
        GError *error = nullptr; const auto launched = g_app_info_launch(G_APP_INFO(info), nullptr, nullptr, &error);
        const QString message = error ? QString::fromUtf8(error->message) : QString();
        if (error) g_error_free(error); g_object_unref(info); QVERIFY2(launched,qPrintable(message));
        QTRY_VERIFY(calls().contains(QStringList{"--config",options.configPath,"--startup"}));
    }
    void upgradeKeepsEnabledStartupAndItsOriginalProfile() {
        const auto originalProfile=options.configPath+" % profile";
        auto older=options;older.configPath=originalProfile;
        older.executable=QFileInfo(statePath).absolutePath()+"/old release";
        QVERIFY(QFile::copy(QStringLiteral(ISLAND_SESSION_RECORDER),older.executable));
        SessionControl old(older);old.setAutostart(true);wait(old);QVERIFY(!old.hasError());
        auto bytes=read(options.autostartPath);bytes.replace("--startup","--reuse");bytes.replace("X-DevIsland-Version=0.35.0","X-DevIsland-Version=0.16.1");QVERIFY(write(options.autostartPath,bytes));
        QString error;QVERIFY2(SessionControl::upgradeManagedStartup(options,error),qPrintable(error));
        const auto upgraded=read(options.autostartPath);QVERIFY(upgraded.contains("X-DevIsland-Version=0.35.0"));QVERIFY(!upgraded.contains("old release"));
        auto *info=g_desktop_app_info_new_from_filename(QFile::encodeName(options.autostartPath).constData());QVERIFY(info);
        GError *failure=nullptr;const auto ok=g_app_info_launch(G_APP_INFO(info),nullptr,nullptr,&failure);if(failure)g_error_free(failure);g_object_unref(info);QVERIFY(ok);
        QTRY_VERIFY(calls().contains(QStringList{"--config",originalProfile,"--startup"}));
    }
    void upgradeRecognizesItsOwnStartupActionAndPreservesDisabledEntries() {
        SessionControl old(options);old.setAutostart(true);wait(old);QVERIFY(!old.hasError());
        auto bytes=read(options.autostartPath);bytes.replace("X-DevIsland-Version=0.35.0","X-DevIsland-Version=0.16.1");
        QVERIFY(bytes.contains("--startup"));QVERIFY(write(options.autostartPath,bytes));
        QString error;QVERIFY2(SessionControl::upgradeManagedStartup(options,error),qPrintable(error));
        const auto upgraded=read(options.autostartPath);QVERIFY(upgraded.contains("X-DevIsland-Version=0.35.0"));QVERIFY(upgraded.contains("--startup"));
        auto disabled=bytes;disabled.replace("Hidden=false","Hidden=true");QVERIFY(write(options.autostartPath,disabled));
        QVERIFY(SessionControl::upgradeManagedStartup(options,error));QCOMPARE(read(options.autostartPath),disabled);
    }
    void upgradeRecognizesPrevious0291ManagedStartup() {
        SessionControl previous(options);previous.setAutostart(true);wait(previous);QVERIFY(!previous.hasError());
        auto bytes=read(options.autostartPath);bytes.replace("X-DevIsland-Version=0.35.0","X-DevIsland-Version=0.29.1");
        QVERIFY(bytes.contains("X-DevIsland-Version=0.29.1"));QVERIFY(bytes.contains("--startup"));QVERIFY(write(options.autostartPath,bytes));
        QString error;QVERIFY2(SessionControl::upgradeManagedStartup(options,error),qPrintable(error));
        const auto upgraded=read(options.autostartPath);QVERIFY(upgraded.contains("X-DevIsland-Version=0.35.0"));QVERIFY(upgraded.contains("--startup"));
        auto disabled=bytes;disabled.replace("Hidden=false","Hidden=true");QVERIFY(write(options.autostartPath,disabled));
        QVERIFY(SessionControl::upgradeManagedStartup(options,error));QCOMPARE(read(options.autostartPath),disabled);
    }
    void upgradeRecognizesPrevious0292ManagedStartup() {
        SessionControl previous(options);previous.setAutostart(true);wait(previous);QVERIFY(!previous.hasError());
        auto bytes=read(options.autostartPath);bytes.replace("X-DevIsland-Version=0.35.0","X-DevIsland-Version=0.29.2");
        QVERIFY(bytes.contains("X-DevIsland-Version=0.29.2"));QVERIFY(bytes.contains("--startup"));QVERIFY(write(options.autostartPath,bytes));
        QString error;QVERIFY2(SessionControl::upgradeManagedStartup(options,error),qPrintable(error));
        const auto upgraded=read(options.autostartPath);QVERIFY(upgraded.contains("X-DevIsland-Version=0.35.0"));QVERIFY(upgraded.contains("--startup"));
        auto disabled=bytes;disabled.replace("Hidden=false","Hidden=true");QVERIFY(write(options.autostartPath,disabled));
        QVERIFY(SessionControl::upgradeManagedStartup(options,error));QCOMPARE(read(options.autostartPath),disabled);
    }
    void upgradeRecognizesPrevious0295ManagedStartup() {
        SessionControl previous(options);previous.setAutostart(true);wait(previous);QVERIFY(!previous.hasError());
        auto bytes=read(options.autostartPath);bytes.replace("X-DevIsland-Version=0.35.0","X-DevIsland-Version=0.29.5");
        QVERIFY(bytes.contains("X-DevIsland-Version=0.29.5"));QVERIFY(bytes.contains("--startup"));QVERIFY(write(options.autostartPath,bytes));
        QString error;QVERIFY2(SessionControl::upgradeManagedStartup(options,error),qPrintable(error));
        const auto upgraded=read(options.autostartPath);QVERIFY(upgraded.contains("X-DevIsland-Version=0.35.0"));QVERIFY(upgraded.contains("--startup"));
        auto disabled=bytes;disabled.replace("Hidden=false","Hidden=true");QVERIFY(write(options.autostartPath,disabled));
        QVERIFY(SessionControl::upgradeManagedStartup(options,error));QCOMPARE(read(options.autostartPath),disabled);
    }
    void upgradeRecognizesPrevious0296ManagedStartup() {
        SessionControl previous(options);previous.setAutostart(true);wait(previous);QVERIFY(!previous.hasError());
        auto bytes=read(options.autostartPath);bytes.replace("X-DevIsland-Version=0.35.0","X-DevIsland-Version=0.29.6");
        QVERIFY(bytes.contains("X-DevIsland-Version=0.29.6"));QVERIFY(bytes.contains("--startup"));QVERIFY(write(options.autostartPath,bytes));
        QString error;QVERIFY2(SessionControl::upgradeManagedStartup(options,error),qPrintable(error));
        const auto upgraded=read(options.autostartPath);QVERIFY(upgraded.contains("X-DevIsland-Version=0.35.0"));QVERIFY(upgraded.contains("--startup"));
        auto disabled=bytes;disabled.replace("Hidden=false","Hidden=true");QVERIFY(write(options.autostartPath,disabled));
        QVERIFY(SessionControl::upgradeManagedStartup(options,error));QCOMPARE(read(options.autostartPath),disabled);
    }
    void upgradeRecognizesPrevious0297ManagedStartup() {
        SessionControl previous(options);previous.setAutostart(true);wait(previous);QVERIFY(!previous.hasError());
        auto bytes=read(options.autostartPath);bytes.replace("X-DevIsland-Version=0.35.0","X-DevIsland-Version=0.29.7");
        QVERIFY(bytes.contains("X-DevIsland-Version=0.29.7"));QVERIFY(bytes.contains("--startup"));QVERIFY(write(options.autostartPath,bytes));
        QString error;QVERIFY2(SessionControl::upgradeManagedStartup(options,error),qPrintable(error));
        const auto upgraded=read(options.autostartPath);QVERIFY(upgraded.contains("X-DevIsland-Version=0.35.0"));QVERIFY(upgraded.contains("--startup"));
        auto disabled=bytes;disabled.replace("Hidden=false","Hidden=true");QVERIFY(write(options.autostartPath,disabled));
        QVERIFY(SessionControl::upgradeManagedStartup(options,error));QCOMPARE(read(options.autostartPath),disabled);
    }
    void upgradeRecognizesPrevious0298ManagedStartup() {
        SessionControl previous(options);previous.setAutostart(true);wait(previous);QVERIFY(!previous.hasError());
        auto bytes=read(options.autostartPath);bytes.replace("X-DevIsland-Version=0.35.0","X-DevIsland-Version=0.29.8");
        QVERIFY(bytes.contains("X-DevIsland-Version=0.29.8"));QVERIFY(bytes.contains("--startup"));QVERIFY(write(options.autostartPath,bytes));
        QString error;QVERIFY2(SessionControl::upgradeManagedStartup(options,error),qPrintable(error));
        const auto upgraded=read(options.autostartPath);QVERIFY(upgraded.contains("X-DevIsland-Version=0.35.0"));QVERIFY(upgraded.contains("--startup"));
        auto disabled=bytes;disabled.replace("Hidden=false","Hidden=true");QVERIFY(write(options.autostartPath,disabled));
        QVERIFY(SessionControl::upgradeManagedStartup(options,error));QCOMPARE(read(options.autostartPath),disabled);
    }
    void upgradeRecognizesPrevious0299ManagedStartup() {
        SessionControl previous(options);previous.setAutostart(true);wait(previous);QVERIFY(!previous.hasError());
        auto bytes=read(options.autostartPath);bytes.replace("X-DevIsland-Version=0.35.0","X-DevIsland-Version=0.29.9");
        QVERIFY(bytes.contains("X-DevIsland-Version=0.29.9"));QVERIFY(bytes.contains("--startup"));QVERIFY(write(options.autostartPath,bytes));
        QString error;QVERIFY2(SessionControl::upgradeManagedStartup(options,error),qPrintable(error));
        const auto upgraded=read(options.autostartPath);QVERIFY(upgraded.contains("X-DevIsland-Version=0.35.0"));QVERIFY(upgraded.contains("--startup"));
        auto disabled=bytes;disabled.replace("Hidden=false","Hidden=true");QVERIFY(write(options.autostartPath,disabled));
        QVERIFY(SessionControl::upgradeManagedStartup(options,error));QCOMPARE(read(options.autostartPath),disabled);
    }
    void upgradeRecognizesPrevious02910ManagedStartup() {
        SessionControl previous(options);previous.setAutostart(true);wait(previous);QVERIFY(!previous.hasError());
        auto bytes=read(options.autostartPath);bytes.replace("X-DevIsland-Version=0.35.0","X-DevIsland-Version=0.29.10");
        QVERIFY(bytes.contains("X-DevIsland-Version=0.29.10"));QVERIFY(bytes.contains("--startup"));QVERIFY(write(options.autostartPath,bytes));
        QString error;QVERIFY2(SessionControl::upgradeManagedStartup(options,error),qPrintable(error));
        const auto upgraded=read(options.autostartPath);QVERIFY(upgraded.contains("X-DevIsland-Version=0.35.0"));QVERIFY(upgraded.contains("--startup"));
        auto disabled=bytes;disabled.replace("Hidden=false","Hidden=true");QVERIFY(write(options.autostartPath,disabled));
        QVERIFY(SessionControl::upgradeManagedStartup(options,error));QCOMPARE(read(options.autostartPath),disabled);
    }
    void upgradeRecognizesPrevious0300ManagedStartup() {
        SessionControl previous(options);previous.setAutostart(true);wait(previous);QVERIFY(!previous.hasError());
        auto bytes=read(options.autostartPath);bytes.replace("X-DevIsland-Version=0.35.0","X-DevIsland-Version=0.30.0");
        QVERIFY(bytes.contains("X-DevIsland-Version=0.30.0"));QVERIFY(bytes.contains("--startup"));QVERIFY(write(options.autostartPath,bytes));
        QString error;QVERIFY2(SessionControl::upgradeManagedStartup(options,error),qPrintable(error));
        const auto upgraded=read(options.autostartPath);QVERIFY(upgraded.contains("X-DevIsland-Version=0.35.0"));QVERIFY(upgraded.contains("--startup"));
        auto disabled=bytes;disabled.replace("Hidden=false","Hidden=true");QVERIFY(write(options.autostartPath,disabled));
        QVERIFY(SessionControl::upgradeManagedStartup(options,error));QCOMPARE(read(options.autostartPath),disabled);
    }
    void customStaleLockedAndUnsupportedStartupFilesArePreserved() {
        QVERIFY(QDir().mkpath(QFileInfo(options.autostartPath).absolutePath()));
        const auto foreign = QByteArray("[Desktop Entry]\nExec=my-custom-startup\n"); QVERIFY(write(options.autostartPath,foreign));
        SessionControl foreignControl(options); QVERIFY(!foreignControl.autostartEditable());
        foreignControl.setAutostart(true); wait(foreignControl); QVERIFY(foreignControl.hasError()); QCOMPARE(read(options.autostartPath),foreign);
        QVERIFY(QFile::remove(options.autostartPath));
        SessionControl first(options), second(options);
        second.setAutostart(true); wait(second); const auto saved=read(options.autostartPath);
        first.setAutostart(false); wait(first); QVERIFY(first.hasError()); QCOMPARE(read(options.autostartPath),saved);
        QLockFile lock(options.autostartPath + ".lock"); QVERIFY(lock.tryLock(0));
        second.setAutostart(false); wait(second); QVERIFY(second.hasError()); QCOMPARE(read(options.autostartPath),saved); lock.unlock();
        options.executable = QFileInfo(statePath).absolutePath() + "/unsupported%-island";
        QVERIFY(QFile::copy(QStringLiteral(ISLAND_SESSION_RECORDER),options.executable)); SessionControl unsupported(options);
        unsupported.setAutostart(true); wait(unsupported); QVERIFY(unsupported.hasError()); QCOMPARE(read(options.autostartPath),saved);
        QVERIFY(QFile::remove(options.autostartPath)); QVERIFY(QFile::link(statePath,options.autostartPath));
        SessionControl linked(options); linked.setAutostart(false); wait(linked); QVERIFY(linked.hasError()); QVERIFY(QFileInfo(options.autostartPath).isSymLink());
    }
    void nixRootFailureAndExternalEditsCannotCommitStartup() {
        options.runtimePrefix = "/nix/store/fixture-dev-island-0.9.0";
        options.nixStore = QStringLiteral(ISLAND_SESSION_RECORDER);
        setState("failRoot",true);
        SessionControl control(options); control.setAutostart(true); wait(control);
        QVERIFY(control.hasError()); QVERIFY(!QFileInfo::exists(options.autostartPath));
        QVERIFY(calls().contains(QStringList{"--add-root",options.runtimeRoots + "/fixture-dev-island-0.9.0","--indirect","--realise",options.runtimePrefix}));
        setState("failRoot",false); setState("mutateStartupPath",options.autostartPath);
        control.setAutostart(true); wait(control); QVERIFY(control.hasError()); QCOMPARE(read(options.autostartPath),QByteArray("external startup edit"));
    }
    void panelCommandsOnlyAcceptCurrentTopPanelsAndReportFailures() {
        SessionControl control(options); control.refresh(); wait(control); QVERIFY(!control.hasError());
        QCOMPARE(control.panels().size(),1); QCOMPARE(control.panels().first().toMap()["id"].toInt(),49);
        control.changePanel(25,true); wait(control); QVERIFY(control.hasError());
        QVERIFY(!calls().contains(QStringList{"--enable-panel-mode","25"}));
        control.changePanel(49,true); wait(control); QVERIFY2(!control.hasError(),qPrintable(control.status()));
        QVERIFY(calls().contains(QStringList{"--enable-panel-mode","49"}));
        QVERIFY(control.panels().first().toMap()["hasIsland"].toBool()); QVERIFY(!control.status().contains("{\"action\""));
        QVERIFY(control.status().contains("Backup:"));
        control.changePanel(49,false); wait(control); QVERIFY(!control.hasError()); QVERIFY(!control.panels().first().toMap()["hasIsland"].toBool());
        control.setPanelContext(true); const auto priorCalls=calls(); control.changePanel(49,false); QVERIFY(control.hasError()); QCOMPARE(calls(),priorCalls);
        setState("failOperation",true); control.changePanel(49,true); wait(control); QVERIFY(control.hasError()); QVERIFY(control.status().contains("fixture operation refused"));
        setState("badInspect",true); control.refresh(); wait(control); QVERIFY(control.hasError()); QVERIFY(control.panels().isEmpty());
    }
    void floatingRequestsUseExactArgumentsAndPreviewHasNoEffects() {
        options.panelContext = true; SessionControl control(options);
        control.openFloating(); wait(control); QVERIFY(!control.hasError());
        QTRY_VERIFY(requestedFloating());
        options.preview = true; SessionControl preview(options); const auto prior=calls();
        preview.openFloating(); preview.setAutostart(true); preview.changePanel(49,true);
        QVERIFY(preview.hasError()); QCOMPARE(calls(),prior); QVERIFY(!QFileInfo::exists(options.autostartPath));
        options.preview=false; options.executable += ".missing"; SessionControl unavailable(options);
        QVERIFY(!unavailable.available()); unavailable.setAutostart(true); wait(unavailable); QVERIFY(unavailable.hasError()); QVERIFY(!QFileInfo::exists(options.autostartPath));
    }
    void successfulForkWithoutVisibleFloatingIsNotAHandoff() {
        options.panelContext=true;setState("failShow",true);SessionControl control(options);
        ModeState mode(options.modePath);QVERIFY(mode.select("panel",49));const auto revision=mode.revision();
        // A stale positive acknowledgement cannot satisfy a fresh request.
        QVERIFY(write(options.configPath+".show-ack.json",QJsonDocument(QJsonObject{{"nonce",QUuid::createUuid().toString(QUuid::WithoutBraces)},{"version","0.35.0"}}).toJson()));
        control.closePresentation();wait(control);QVERIFY(control.hasError());
        QVERIFY(mode.reload());QCOMPARE(mode.revision(),revision);QCOMPARE(mode.panelId(),49);
    }
    void fileRequestsHandleStartupRaceReplacementAndInvalidData() {
        SessionControl control(options); QSignalSpy shown(&control,&SessionControl::showRequested);
        const auto initial=SessionControl::requestToken(options.configPath); QString error;
        QVERIFY(SessionControl::requestExisting(options.configPath,error));
        control.listenForRequests(initial); QCOMPARE(shown.size(),1); // request arrived before listener was ready
        QVERIFY(SessionControl::requestExisting(options.configPath,error)); QTRY_COMPARE(shown.size(),2);
        QVERIFY(write(statePath + ".unrelated","test")); QTest::qWait(30); QCOMPARE(shown.size(),2);
        QVERIFY(write(options.configPath + ".show-request","bad request")); QTest::qWait(30); QCOMPARE(shown.size(),2);
        QVERIFY(SessionControl::requestExisting(options.configPath,error)); QTRY_COMPARE(shown.size(),3);
        QSignalSpy pages(&control,&SessionControl::pageRequested);
        QVERIFY(SessionControl::requestExisting(options.configPath,error,"spotify-web"));QTRY_COMPARE(pages.size(),1);QCOMPARE(pages.first().first().toString(),QString("spotify-web"));
        const auto shownBeforeHome=shown.size();
        QVERIFY(SessionControl::requestExisting(options.configPath,error,"home"));QTRY_COMPARE(pages.size(),2);
        QCOMPARE(pages.last().first().toString(),QString("home"));QCOMPARE(shown.size(),shownBeforeHome);
        const auto token=SessionControl::requestToken(options.configPath);QVERIFY(!SessionControl::requestExisting(options.configPath,error,"https://evil.invalid"));QCOMPARE(SessionControl::requestToken(options.configPath),token);
    }
    void webRequestsStayInTheCurrentPresentationAndPreviewRefuses() {
        auto webOptions=options;webOptions.webEnabled=true;webOptions.panelContext=false;
        SessionControl control(webOptions);QSignalSpy shown(&control,&SessionControl::showRequested),pages(&control,&SessionControl::pageRequested);
        control.openSpotifyWeb();QCOMPARE(shown.size(),1);QCOMPARE(pages.size(),1);QCOMPARE(pages.first().first().toString(),QString("spotify-web"));
        webOptions.preview=true;SessionControl preview(webOptions);QSignalSpy denied(&preview,&SessionControl::pageRequested);preview.openSpotifyWeb();QCOMPARE(denied.size(),0);QVERIFY(preview.hasError());
        webOptions.preview=false;webOptions.panelContext=true;SessionControl panel(webOptions);QSignalSpy local(&panel,&SessionControl::pageRequested);const auto before=calls();panel.openSpotifyWeb();QVERIFY(!panel.busy());QVERIFY(!panel.hasError());QCOMPARE(local.size(),1);QCOMPARE(local.first().first().toString(),QString("spotify-web"));QCOMPARE(calls(),before);QVERIFY(!QFileInfo::exists(options.modePath));
    }
    void webAndAssistantPagesStayLocalWithoutModeOrPanelMutations() {
        auto webOptions=options;webOptions.webEnabled=true;webOptions.panelContext=false;
        SessionControl floating(webOptions);QSignalSpy pages(&floating,&SessionControl::pageRequested);
        for(const auto &page:{QString("telegram"),QString("notion")}) {
            floating.openWebPage(page);QCOMPARE(pages.last().first().toString(),page);
            QString error;QVERIFY(SessionControl::requestExisting(options.configPath,error,page));QCOMPARE(SessionControl::requestedPage(options.configPath),page);
            webOptions.panelContext=true;SessionControl panel(webOptions);QSignalSpy local(&panel,&SessionControl::pageRequested);const auto before=calls();panel.openWebPage(page);QVERIFY(!panel.busy());QVERIFY2(!panel.hasError(),qPrintable(panel.status()));QCOMPARE(local.first().first().toString(),page);QCOMPARE(calls(),before);
        }
        webOptions.panelContext=true;SessionControl panel(webOptions);QSignalSpy assistants(&panel,&SessionControl::pageRequested);
        const auto before=calls();for(const auto &id:{"assistant-chatgpt","assistant-openrouter"})panel.openAssistant(id);
        QCOMPARE(assistants.size(),2);QCOMPARE(calls(),before);QVERIFY(!QFileInfo::exists(options.modePath));
        // Native CLI requests use the existing-instance protocol, not the
        // Web-only action (which deliberately validates Web service names).
        for(const auto &page:{QString("telegram-native"),QString("notion-native")}) {
            QString error;QVERIFY(SessionControl::requestExisting(options.configPath,error,page));
            QCOMPARE(SessionControl::requestedPage(options.configPath),page);
        }
        QString assistantError;QVERIFY(SessionControl::requestExisting(options.configPath,assistantError,"assistant-chatgpt"));QCOMPARE(SessionControl::requestedPage(options.configPath),QString("assistant-chatgpt"));
        floating.openWebPage("invalid");QVERIFY(floating.hasError());QCOMPARE(pages.size(),2);
    }
    void closingFloatingReturnsToInstalledPanelAndKeepsOtherChoices() {
        SessionControl install(options);install.changePanel(49,true);wait(install);QVERIFY(!install.hasError());
        ModeState mode(options.modePath);QVERIFY(mode.select("panel",49));QVERIFY(mode.select("floating"));
        auto nativeOptions=options;nativeOptions.panelContext=true;SessionControl native(nativeOptions);native.setPanelReady(49,true);
        SessionControl control(options);QSignalSpy dismissed(&control,&SessionControl::dismissRequested),quit(&control,&SessionControl::quitRequested);
        control.closePresentation();QVERIFY(control.busy());control.closePresentation();wait(control);QVERIFY2(!control.hasError(),qPrintable(control.status()));
        QCOMPARE(dismissed.size(),1);QCOMPARE(quit.size(),0);QVERIFY(mode.reload());QCOMPARE(mode.mode(),QString("panel"));QCOMPARE(mode.panelId(),49);
        QVERIFY(!calls().contains(QStringList{"--disable-panel-mode","49"}));
        QVERIFY(mode.select("floating"));control.closePresentation(true);wait(control);QCOMPARE(quit.size(),1);QVERIFY(mode.reload());QCOMPARE(mode.mode(),QString("panel"));
        QVERIFY(mode.select("floating"));setState("delayMs",150);control.closePresentation();QVERIFY(mode.select("floating"));const auto newer=mode.revision();wait(control);
        QVERIFY(control.hasError());QCOMPARE(dismissed.size(),1);QVERIFY(mode.reload());QCOMPARE(mode.revision(),newer);QCOMPARE(mode.mode(),QString("floating"));
    }
    void closingUsesOnlyManagedTopPanelsAndFailsWithoutHiding() {
        ModeState mode(options.modePath);QVERIFY(mode.select("floating"));SessionControl control(options);QSignalSpy dismissed(&control,&SessionControl::dismissRequested);
        control.closePresentation();wait(control);QVERIFY(control.hasError());QCOMPARE(dismissed.size(),0);QVERIFY(mode.reload());QCOMPARE(mode.mode(),QString("floating"));
        auto nativeOptions=options;nativeOptions.panelContext=true;SessionControl native(nativeOptions);native.setPanelReady(61,true);
        const auto panel=[](int id,QString type="com.tigran.devisland.fullpanel.v0350"){return QJsonObject{{"id",id},{"type","org.kde.panel"},{"location","top"},{"screen",0},{"widgets",QJsonArray{QJsonObject{{"type",type}}}}};};
        setState("panels",QJsonArray{panel(61,"com.tigran.devisland.fullpanel.v0240")});control.closePresentation();wait(control);QVERIFY(!control.hasError());QVERIFY(mode.reload());QCOMPARE(mode.panelId(),61);
        QVERIFY(mode.select("floating"));setState("panels",QJsonArray{panel(61,"com.tigran.devisland.fullpanel.v0290")});control.closePresentation();wait(control);QVERIFY(!control.hasError());QVERIFY(mode.reload());QCOMPARE(mode.panelId(),61);
        QVERIFY(mode.select("floating"));setState("panels",QJsonArray{panel(61,"com.tigran.devisland.fullpanel.v0291")});control.closePresentation();wait(control);QVERIFY(!control.hasError());QVERIFY(mode.reload());QCOMPARE(mode.panelId(),61);
        QVERIFY(mode.select("floating"));setState("panels",QJsonArray{panel(61,"com.tigran.devisland.fullpanel.v0292")});control.closePresentation();wait(control);QVERIFY(!control.hasError());QVERIFY(mode.reload());QCOMPARE(mode.panelId(),61);
        QVERIFY(mode.select("floating"));setState("panels",QJsonArray{panel(61,"com.tigran.devisland.fullpanel.v0295")});control.closePresentation();wait(control);QVERIFY(!control.hasError());QVERIFY(mode.reload());QCOMPARE(mode.panelId(),61);
        QVERIFY(mode.select("floating"));setState("panels",QJsonArray{panel(49),panel(61)});control.closePresentation();wait(control);QVERIFY(!control.hasError());QVERIFY(mode.reload());QCOMPARE(mode.panelId(),61);
        QVERIFY(mode.select("floating"));QVERIFY(QFile::remove(options.modePath+".last-panel.json"));control.closePresentation();wait(control);QVERIFY(control.hasError());QVERIFY(mode.reload());QCOMPARE(mode.mode(),QString("floating"));
        for (const auto &release : {"0322", "0330", "0331"}) {
            QVERIFY(mode.select("floating"));
            setState("panels", QJsonArray{panel(61, QString("com.tigran.devisland.fullpanel.v") + release)});
            control.closePresentation(); wait(control);
            QVERIFY(!control.hasError()); QVERIFY(mode.reload()); QCOMPARE(mode.panelId(), 61);
        }
        QVERIFY(mode.select("floating"));
        setState("panels",QJsonArray{panel(49,"com.tigran.devisland.fullpanel.foreign")});control.closePresentation();wait(control);QVERIFY(control.hasError());
        setState("failInspect",true);const int before=dismissed.size();control.closePresentation();wait(control);QVERIFY(control.hasError());QCOMPARE(dismissed.size(),before);
        auto previewOptions=options;previewOptions.preview=true;SessionControl preview(previewOptions);QSignalSpy previewDismiss(&preview,&SessionControl::dismissRequested);const auto previousCalls=calls();preview.closePresentation();QCOMPARE(previewDismiss.size(),1);QCOMPARE(calls(),previousCalls);
    }
    void closeRequiresFreshAcknowledgementFromUsableNativeControl() {
        SessionControl install(options);install.changePanel(49,true);wait(install);QVERIFY(!install.hasError());
        options.panelReadyTimeoutMs=150;
        ModeState mode(options.modePath);QVERIFY(mode.select("panel",49));QVERIFY(mode.select("floating"));
        SessionControl control(options);QSignalSpy hidden(&control,&SessionControl::dismissRequested);
        control.closePresentation();wait(control);QVERIFY(control.hasError());QCOMPARE(hidden.size(),0);
        QVERIFY(mode.reload());QCOMPARE(mode.mode(),QString("floating"));
        // A persisted acknowledgement from an earlier close cannot authorize
        // this close: every attempt uses a new nonce.
        QVERIFY(write(options.modePath+".return-ack.json",read(options.modePath+".return-request.json")));
        control.closePresentation();wait(control);QVERIFY(control.hasError());QCOMPARE(hidden.size(),0);
        auto nativeOptions=options;nativeOptions.panelContext=true;SessionControl native(nativeOptions);
        native.setPanelReady(61,true);control.closePresentation();wait(control);QVERIFY(control.hasError());QCOMPARE(hidden.size(),0);
        native.setPanelReady(49,false);control.closePresentation();wait(control);QVERIFY(control.hasError());QCOMPARE(hidden.size(),0);
        native.setPanelReady(49,true);control.closePresentation();wait(control);QVERIFY2(!control.hasError(),qPrintable(control.status()));
        QCOMPARE(hidden.size(),1);QVERIFY(mode.reload());QCOMPARE(mode.panelId(),49);
        // The persistent native button returns directly, without an installer,
        // widget removal or a new Floating process.
        QVERIFY(mode.select("floating"));const auto before=calls();QVERIFY(native.activatePanel(49));
        QVERIFY(mode.reload());QCOMPARE(mode.panelId(),49);QCOMPARE(calls(),before);
        QVERIFY(!native.activatePanel(61));
    }
    void closingPanelRequestsFloatingAndDoesNotRemoveWidget() {
        options.panelContext=true;SessionControl control(options);control.closePresentation();wait(control);QVERIFY2(!control.hasError(),qPrintable(control.status()));
        QTRY_VERIFY(requestedFloating());
        const auto allCalls=calls();QVERIFY(std::none_of(allCalls.begin(),allCalls.end(),[](const QStringList &args){return args.contains("--disable-panel-mode");}));
    }
    void coldFloatingAcknowledgesOnlyAfterItsWindowHasLoaded() {
        const auto nonce=QUuid::createUuid().toString(QUuid::WithoutBraces);
        QProcess primary;primary.start(QStringLiteral(ISLAND_APP_BINARY),{"--windowed","--dry-run","--config",options.configPath,"--show","--request-token",nonce});
        QVERIFY(primary.waitForStarted(5000));
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(options.configPath+".show-ack.json"),5000);
        const auto ack=QJsonDocument::fromJson(read(options.configPath+".show-ack.json")).object();
        QCOMPARE(ack.value("nonce").toString(),nonce);QCOMPARE(ack.value("version").toString(),QString("0.35.0"));
        QCOMPARE(primary.state(),QProcess::Running);
        QProcess stop;stop.start(QStringLiteral(ISLAND_APP_BINARY),{"--config",options.configPath,"--stop-floating"});
        QVERIFY(stop.waitForFinished(7000));QCOMPARE(stop.exitCode(),0);QVERIFY(primary.waitForFinished(5000));
    }
    void stopFloatingRefusesAnUnrelatedProcessLock() {
        QLockFile unrelated(options.configPath+".instance.lock");QVERIFY(unrelated.tryLock(0));
        const auto original=read(options.configPath+".instance.lock");
        QProcess stop;stop.start(QStringLiteral(ISLAND_APP_BINARY),{"--config",options.configPath,"--stop-floating"});
        QVERIFY(stop.waitForFinished(5000));QCOMPARE(stop.exitCode(),1);
        QCOMPARE(read(options.configPath+".instance.lock"),original);
    }
    void startupKeepsSelectedPanelAndDoesNotStartFloatingProfile() {
        const auto xdg=QFileInfo(statePath).absolutePath()+"/startup-xdg";
        QVERIFY(QDir().mkpath(xdg+"/dev-island"));
        ModeState mode(xdg+"/dev-island/mode.json");QVERIFY(mode.select("panel",49));
        const auto before=read(xdg+"/dev-island/mode.json");
        auto environment=QProcessEnvironment::systemEnvironment();environment.insert("XDG_CONFIG_HOME",xdg);
        QProcess startup;startup.setProcessEnvironment(environment);
        startup.start(QStringLiteral(ISLAND_APP_BINARY),{"--windowed","--config",options.configPath,"--startup"});
        QVERIFY(startup.waitForFinished(5000));QCOMPARE(startup.exitCode(),0);
        QCOMPARE(read(xdg+"/dev-island/mode.json"),before);
        QVERIFY(!QFileInfo::exists(options.configPath));QVERIFY(!QFileInfo::exists(options.configPath+".instance.lock"));
        QProcess conflicting;conflicting.setProcessEnvironment(environment);
        conflicting.start(QStringLiteral(ISLAND_APP_BINARY),{"--windowed","--config",options.configPath,"--startup","--show"});
        QVERIFY(conflicting.waitForFinished(5000));QCOMPARE(conflicting.exitCode(),2);
        QCOMPARE(read(xdg+"/dev-island/mode.json"),before);
    }
    void startupRespectsMainPreferenceAndReusesSelectedFloating() {
        const auto xdg=QFileInfo(statePath).absolutePath()+"/startup-xdg";
        QVERIFY(QDir().mkpath(xdg+"/dev-island"));
        ModeState mode(xdg+"/dev-island/mode.json");QVERIFY(mode.select("floating"));
        const auto before=read(xdg+"/dev-island/mode.json");
        const auto settings=options.configPath+".settings.json";
        QVERIFY(write(settings,"{\"schemaVersion\":1,\"settings\":{\"startupOpenMain\":false}}"));
        auto environment=QProcessEnvironment::systemEnvironment();environment.insert("XDG_CONFIG_HOME",xdg);
        QProcess primary;primary.setProcessEnvironment(environment);
        primary.start(QStringLiteral(ISLAND_APP_BINARY),{"--windowed","--config",options.configPath,"--startup"});
        QVERIFY(primary.waitForStarted(5000));QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(options.configPath),5000);
        const auto initial=SessionControl::requestToken(options.configPath);QVERIFY(initial.isEmpty());
        QProcess collapsed;collapsed.setProcessEnvironment(environment);
        collapsed.start(QStringLiteral(ISLAND_APP_BINARY),{"--windowed","--config",options.configPath,"--startup"});
        QVERIFY(collapsed.waitForFinished(5000));QCOMPARE(collapsed.exitCode(),0);
        QCOMPARE(SessionControl::requestToken(options.configPath),initial);
        QVERIFY(write(settings,"{\"schemaVersion\":1,\"settings\":{\"startupOpenMain\":true}}"));
        QProcess openMain;openMain.setProcessEnvironment(environment);
        openMain.start(QStringLiteral(ISLAND_APP_BINARY),{"--windowed","--config",options.configPath,"--startup"});
        QVERIFY(openMain.waitForFinished(5000));QCOMPARE(openMain.exitCode(),0);
        QTRY_COMPARE(SessionControl::requestedPage(options.configPath),QString("home"));
        QVERIFY(SessionControl::requestToken(options.configPath)!=initial);
        QCOMPARE(read(xdg+"/dev-island/mode.json"),before);QCOMPARE(primary.state(),QProcess::Running);
        QProcess stop;stop.setProcessEnvironment(environment);
        stop.start(QStringLiteral(ISLAND_APP_BINARY),{"--config",options.configPath,"--stop-floating"});
        QVERIFY(stop.waitForFinished(7000));QCOMPARE(stop.exitCode(),0);QVERIFY(primary.waitForFinished(5000));
    }
    void actualCliReuseAvoidsDuplicatesAndShowRequestsRunningWindow() {
        QProcess primary;
        const auto args=QStringList{"--windowed","--dry-run","--config",options.configPath};
        primary.start(QStringLiteral(ISLAND_APP_BINARY),args); QVERIFY(primary.waitForStarted(5000));
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(options.configPath),5000);
        const auto initial=SessionControl::requestToken(options.configPath);
        QProcess reuse; reuse.start(QStringLiteral(ISLAND_APP_BINARY),args + QStringList{"--reuse"});
        QVERIFY(reuse.waitForFinished(5000)); QCOMPARE(reuse.exitCode(),0);
        QCOMPARE(SessionControl::requestToken(options.configPath),initial); QCOMPARE(primary.state(),QProcess::Running);
        QProcess show; show.start(QStringLiteral(ISLAND_APP_BINARY),args + QStringList{"--show"});
        QVERIFY(show.waitForFinished(5000)); QCOMPARE(show.exitCode(),0);
        QVERIFY(SessionControl::requestToken(options.configPath) != initial); QCOMPARE(primary.state(),QProcess::Running);
        options.panelContext=true;options.executable=QStringLiteral(ISLAND_APP_BINARY);options.floatingReadyTimeoutMs=3000;
        SessionControl native(options);native.openFloating();wait(native);
        QVERIFY2(!native.hasError(),qPrintable(native.status()));QCOMPARE(primary.state(),QProcess::Running);
        const auto otherDir=QFileInfo(statePath).absolutePath()+"/other-build";QVERIFY(QDir().mkpath(otherDir));
        const auto other=otherDir+"/dev-island";QVERIFY(QFile::copy(QStringLiteral(ISLAND_APP_BINARY),other));
        const auto tokenBeforeOld=SessionControl::requestToken(options.configPath);
        QProcess wrongBuild;wrongBuild.start(other,args+QStringList{"--show"});QVERIFY(wrongBuild.waitForFinished(5000));
        QCOMPARE(wrongBuild.exitCode(),1);QCOMPARE(SessionControl::requestToken(options.configPath),tokenBeforeOld);
        QCOMPARE(primary.state(),QProcess::Running);
        QProcess stop;stop.start(QStringLiteral(ISLAND_APP_BINARY),{"--config",options.configPath,"--stop-floating"});
        QVERIFY(stop.waitForFinished(7000));QCOMPARE(stop.exitCode(),0);QVERIFY(primary.waitForFinished(5000));
        QVERIFY(QFileInfo::exists(options.configPath));
        const auto allCalls=calls();QVERIFY(std::none_of(allCalls.begin(),allCalls.end(),[](const QStringList &a){return a.contains("--disable-panel-mode");}));
    }
};
QTEST_GUILESS_MAIN(SessionTests)
#include "test_session.moc"
