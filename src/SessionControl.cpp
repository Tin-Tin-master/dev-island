#include <glib.h>
#include "SessionControl.h"
#include "ModeState.h"
#include "AssistantSections.h"
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QThread>
#include <QUuid>
#include <QVersionNumber>
#include <QtConcurrent/QtConcurrentRun>

namespace {
constexpr auto version = "1.0.0";
bool saveFile(const QString &path, const QByteArray &data) {
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size() && file.commit();
}
QJsonObject readSmallObject(const QString &path) {
    QFile file(path);
    if (QFileInfo(path).isSymLink() || !file.open(QIODevice::ReadOnly) || file.size() > 4096) return {};
    return QJsonDocument::fromJson(file.readAll()).object();
}
bool waitForPanel(const SessionOptions &options, int panelId, const QString &revision, QString &error) {
    const auto requestPath = options.modePath + ".return-request.json";
    const auto ackPath = options.modePath + ".return-ack.json";
    const QJsonObject request{{"schemaVersion", 1}, {"panelId", panelId}, {"revision", revision},
        {"nonce", QUuid::createUuid().toString(QUuid::WithoutBraces)}};
    if (QFileInfo(requestPath).isSymLink() || !saveFile(requestPath, QJsonDocument(request).toJson())) {
        error = "Cannot contact the panel Island. Floating stayed open."; return false;
    }
    QElapsedTimer timer; timer.start();
    while (timer.elapsed() < options.panelReadyTimeoutMs) {
        if (readSmallObject(ackPath) == request) return true;
        QThread::msleep(25);
    }
    error = "The panel Island did not confirm it is ready. Floating stayed open. Install this release with --enable-panel-mode "
        + QString::number(panelId) + " and leave Plasma Edit Mode.";
    return false;
}
bool run(const QString &program, const QStringList &arguments, QString &output, QString &error, int timeout = 10000) {
    QProcess process; process.start(program, arguments);
    if (!process.waitForStarted(5000)) { error = "Cannot start Dev Island: " + process.errorString(); return false; }
    if (!process.waitForFinished(timeout)) {
        process.kill(); process.waitForFinished(1000);
        error = "The operation timed out. Refresh to check its current state."; return false;
    }
    output = QString::fromUtf8(process.readAllStandardOutput()).left(65536).trimmed();
    error = QString::fromUtf8(process.readAllStandardError()).left(4096).trimmed();
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
        if (error.isEmpty()) error = "Dev Island could not complete the operation. " + output;
        return false;
    }
    return true;
}
bool keepRuntime(const SessionOptions &options, QString &error) {
    if (!QFileInfo(options.executable).isExecutable() || !QFileInfo(options.executable).isFile()) {
        error = "This build's Dev Island executable is unavailable. Start the new version with nix run ."; return false;
    }
    if (!options.runtimePrefix.startsWith("/nix/store/")) return true;
    const auto root = options.runtimeRoots + '/' + QFileInfo(options.runtimePrefix).fileName();
    const auto canonical = QFileInfo(options.runtimePrefix).canonicalFilePath();
    if (!canonical.isEmpty() && QFileInfo(root).canonicalFilePath() == canonical) return true;
    const auto nix = options.nixStore.isEmpty() ? QStandardPaths::findExecutable("nix-store") : options.nixStore;
    QString output;
    if (nix.isEmpty() || !QDir().mkpath(options.runtimeRoots)
        || !run(nix, {"--add-root", root, "--indirect", "--realise", options.runtimePrefix}, output, error, 30000)) {
        error = "Cannot preserve the Nix runtime. " + error; return false;
    }
    return true;
}
bool requestFloating(const SessionOptions &options, const QString &page, QString &error) {
    if (!keepRuntime(options, error)) return false;
    const auto nonce = QUuid::createUuid().toString(QUuid::WithoutBraces);
    QStringList args{"--config", options.configPath, "--show", "--request-token", nonce};
    if(page=="spotify-web")args << "--spotify-web";
    else if(AssistantSections::validId(page))args << "--assistant" << page;
    else if(!page.isEmpty())args << "--web-page" << page;
    if (!QProcess::startDetached(options.executable, args)) { error = "Cannot start Floating. The panel stayed available."; return false; }
    QElapsedTimer timer; timer.start();
    while (timer.elapsed() < options.floatingReadyTimeoutMs) {
        const auto ack = readSmallObject(options.configPath + ".show-ack.json");
        if (ack.value("nonce").toString() == nonce && ack.value("version").toString() == QLatin1String(version)) return true;
        QThread::msleep(25);
    }
    error = "Floating did not confirm it opened. The panel stayed available. A previous build may still be running; use this release's --stop-floating before restarting.";
    return false;
}
QString execArgument(QString value) {
    QString quoted = "\"";
    for (const auto ch : value) {
        if (ch == '%' ) { quoted += "%%"; continue; }
        if (ch == '\\' || ch == '"' || ch == '$' || ch == '`') quoted += '\\';
        quoted += ch;
    }
    quoted += '"';
    quoted.replace("\\", "\\\\"); // desktop-entry string escaping precedes Exec quoting
    return quoted;
}
struct Startup {
    QByteArray bytes;
    bool editable = true;
    bool enabled = false;
    QString exec;
    QString release;
};
Startup readStartupFile(const QString &path) {
    Startup state;
    const QFileInfo info(path);
    if (!info.exists() && !info.isSymLink()) return state;
    QFile file(path);
    if (info.isSymLink() || !info.isFile() || !file.open(QIODevice::ReadOnly) || file.size() > 16384) {
        state.editable = false; return state;
    }
    state.bytes = file.readAll();
    const QRegularExpression format(QStringLiteral("\\A\\[Desktop Entry\\]\\nType=Application\\nName=Dev Island\\nExec=([^\\r\\n]+)\\nTerminal=false\\nHidden=(true|false)\\nX-DevIsland-Managed=1\\nX-DevIsland-Version=([0-9]+\\.[0-9]+\\.[0-9]+)\\n\\z"));
    const auto match = format.match(QString::fromUtf8(state.bytes));
    state.editable = match.hasMatch();
    if (state.editable) {
        state.exec = match.captured(1); state.enabled = match.captured(2) == "false"; state.release = match.captured(3);
    }
    return state;
}
QByteArray startupBytes(const QString &exec, const QString &release, bool enabled) {
    return ("[Desktop Entry]\nType=Application\nName=Dev Island\nExec=" + exec
        + "\nTerminal=false\nHidden=" + (enabled ? "false" : "true")
        + "\nX-DevIsland-Managed=1\nX-DevIsland-Version=" + release + '\n').toUtf8();
}
bool inspect(const SessionOptions &options, QVariantList &panels, QString &error) {
    QString output;
    if (!run(options.executable, {"--inspect-panels"}, output, error)) return false;
    QJsonParseError parse; const auto doc = QJsonDocument::fromJson(output.toUtf8(), &parse);
    if (parse.error != QJsonParseError::NoError || !doc.isObject() || !doc.object()["panels"].isArray()) {
        error = "Panel inspection returned invalid data."; return false;
    }
    QSet<int> ids;
    for (const auto &value : doc.object()["panels"].toArray()) {
        const auto panel = value.toObject();
        if (panel["type"] != "org.kde.panel" || panel["location"] != "top") continue;
        const int id = panel["id"].toInt(-1);
        if (id <= 0 || ids.contains(id)) { error = "Panel IDs are invalid or ambiguous."; return false; }
        ids.insert(id);
        bool hasIsland = false;
        for (const auto &widget : panel["widgets"].toArray())
            if (QRegularExpression("^com\\.tigran\\.devisland\\.fullpanel(?:\\.v(?:032|033|040|050|051|060|070|080|090|0100|0110|0120|0130|0140|0150|0151|0160|0161|0162|0163|0170|0180|0190|0200|0210|0220|0230|0240|0250|0260|0270|0271|0280|0281|0282|0283|0284|0285|0290|0291|0292|0293|0294|0295|0296|0297|0298|0299|02910|0300|0301|0310|0311|0320|0321|0322|0330|0331|0340|0350|100))?$")
                .match(widget.toObject()["type"].toString()).hasMatch()) hasIsland = true;
        panels.append(QVariantMap{{"id", id}, {"hasIsland", hasIsland},
            {"name", "Top panel " + QString::number(id) + " · screen " + QString::number(panel["screen"].toInt())
                + (hasIsland ? " · Island installed" : "")}});
    }
    return true;
}
}

SessionOptions SessionControl::defaults(const QString &configPath, bool preview) {
    const auto configHome = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
    const auto standard = configHome + "/dev-island/items.json";
    return {QStringLiteral(ISLAND_RUNTIME_EXECUTABLE), QStringLiteral(ISLAND_RUNTIME_PREFIX), {},
        QFileInfo(configPath).absoluteFilePath(), configHome + "/autostart/dev-island-floating.desktop",
        configHome + "/dev-island/session-runtimes", false,
        QFileInfo(configPath).absoluteFilePath() == QFileInfo(standard).absoluteFilePath(), preview, bool(ISLAND_WEB_ENABLED), ModeState::defaultPath()};
}
bool SessionControl::upgradeManagedStartup(const SessionOptions &options,QString &error) {
    const auto before=readStartupFile(options.autostartPath);
    if(!before.editable || !before.enabled || QVersionNumber::fromString(before.release)>=QVersionNumber::fromString(QLatin1String(version)))return true;
    auto decoded=before.exec;decoded.replace("\\\\","\\");
    gint count=0;gchar **args=nullptr;GError *parseError=nullptr;
    if(!g_shell_parse_argv(decoded.toUtf8().constData(),&count,&args,&parseError)){if(parseError)g_error_free(parseError);return true;}
    QString oldProgram,profile,oldAction;bool ownedShape=count==4;
    if(ownedShape){oldProgram=QString::fromUtf8(args[0]);profile=QString::fromUtf8(args[2]);oldAction=QString::fromUtf8(args[3]);ownedShape=QString::fromUtf8(args[1])=="--config" && (oldAction=="--reuse" || oldAction=="--startup");profile.replace("%%","%");}
    g_strfreev(args);
    if(!ownedShape || execArgument(oldProgram)+" --config "+execArgument(profile)+" "+oldAction!=before.exec)return true;
    QLockFile lock(options.autostartPath+".lock");
    if(!lock.tryLock(0)){error="The older startup entry is being edited. Retry after it is saved.";return false;}
    const auto current=readStartupFile(options.autostartPath);
    if(!current.editable || current.bytes!=before.bytes){error="Startup changed while upgrading. The newer edit was kept.";return false;}
    if(!keepRuntime(options,error))return false;
    const auto latest=readStartupFile(options.autostartPath);
    if(!latest.editable || latest.bytes!=before.bytes){error="Startup changed while upgrading. The newer edit was kept.";return false;}
    const auto exec=execArgument(options.executable)+" --config "+execArgument(profile)+" --startup";
    if(!saveFile(options.autostartPath,startupBytes(exec,QLatin1String(version),true))){error="Cannot upgrade the older startup entry. Mode was not changed.";return false;}
    return true;
}
SessionControl::SessionControl(SessionOptions options, QObject *parent)
    : QObject(parent), m_options(std::move(options)) {
    if(m_options.modePath.isEmpty())m_options.modePath=ModeState::defaultPath();
    connect(&m_panelRequests, &QFileSystemWatcher::directoryChanged, this, [this] { acknowledgePanelRequest(); });
    readStartup();
}
void SessionControl::configureRuntime(QString executable, QString prefix) {
    if (m_busy) return;
    m_options.executable = std::move(executable); m_options.runtimePrefix = std::move(prefix); emit changed();
}
bool SessionControl::available() const {
    return !m_options.preview && QFileInfo(m_options.executable).isFile() && QFileInfo(m_options.executable).isExecutable();
}
void SessionControl::setStatus(QString message, bool error) { m_status = std::move(message); m_error = error; emit changed(); }
void SessionControl::readStartup() {
    const auto state = readStartupFile(m_options.autostartPath);
    m_startupBytes = state.bytes; m_startupEnabled = state.enabled;
    m_startupEditable = state.editable; m_startupVersion = state.release;
}
void SessionControl::start(std::function<Result()> operation) {
    if (m_busy) return;
    if (m_options.preview) { setStatus("Session actions are disabled in preview mode.", true); return; }
    m_busy = true; setStatus("Working…", false);
    auto *watcher = new QFutureWatcher<Result>(this);
    connect(watcher, &QFutureWatcher<Result>::finished, this, [this, watcher] {
        auto result = watcher->result();
        bool dismiss=false,quit=false;
        if(result.closeHandoff){
            ModeState mode(m_options.modePath);
            if(!mode.canEdit() || mode.revision()!=result.expectedRevision){
                result.ok=false;result.message="Mode changed while closing. The newer selection was kept.";
            }else if(result.ok && !mode.select("panel",result.returnPanel,result.expectedRevision,true)){
                result.ok=false;result.message=mode.status();
            }else if(result.ok){dismiss=!result.quitFloating;quit=result.quitFloating;}
            else if(result.quitFloating)quit=true;
        }
        m_busy = false; if (result.hasPanels) m_panels = result.panels;
        readStartup(); setStatus(result.message, !result.ok); watcher->deleteLater();
        if(dismiss)emit dismissRequested();
        if(quit)emit quitRequested();
    });
    watcher->setFuture(QtConcurrent::run(std::move(operation)));
}
void SessionControl::refresh() {
    readStartup(); emit changed();
    const auto options = m_options;
    if (!options.panelsAllowed) { setStatus("Panel mode uses the default shortcut profile.", false); return; }
    start([options] {
        Result result; result.hasPanels = true;
        result.ok = inspect(options, result.panels, result.message);
        if (result.ok) result.message = result.panels.isEmpty() ? "No native top panels found." : "Panels refreshed.";
        return result;
    });
}
void SessionControl::openFloating() {
    if (!m_options.panelContext) { emit showRequested(); return; }
    const auto options = m_options;
    start([options] {
        Result result;
        result.ok = requestFloating(options, {}, result.message);
        if(result.ok)result.message = "Floating opened.";
        return result;
    });
}
void SessionControl::setPanelReady(int panelId, bool ready) {
    if (!m_options.panelContext) return;
    m_readyPanel = ready && panelId > 0 ? panelId : 0;
    const auto directory = QFileInfo(m_options.modePath).absolutePath();
    if (QFileInfo(directory).isDir() && !m_panelRequests.directories().contains(directory)) m_panelRequests.addPath(directory);
    acknowledgePanelRequest();
}
void SessionControl::acknowledgePanelRequest() {
    if (!m_options.panelContext || m_readyPanel <= 0) return;
    const auto request = readSmallObject(m_options.modePath + ".return-request.json");
    if (request.size() != 4 || request.value("schemaVersion") != QJsonValue(1)
        || request.value("panelId") != QJsonValue(m_readyPanel) || QUuid(request.value("nonce").toString()).isNull()) return;
    ModeState mode(m_options.modePath);
    if (!mode.canEdit() || mode.revision() != request.value("revision").toString()) return;
    const auto ackPath = m_options.modePath + ".return-ack.json";
    if (QFileInfo(ackPath).isSymLink() || readSmallObject(ackPath) == request) return;
    saveFile(ackPath, QJsonDocument(request).toJson());
}
bool SessionControl::activatePanel(int panelId) {
    if (m_busy || m_options.preview || !m_options.panelContext || m_readyPanel != panelId || panelId <= 0) return false;
    ModeState mode(m_options.modePath);
    if (!mode.canEdit() || !mode.select("panel", panelId, mode.revision(), true)) { setStatus(mode.status(), true); return false; }
    setStatus("Panel selected.", false); return true;
}
void SessionControl::closePresentation(bool quitFloating) {
    if(m_busy)return;
    if(m_options.panelContext){openFloating();if(m_busy)setStatus("Opening Floating…",false);return;}
    if(m_options.preview || !m_options.panelsAllowed){
        if(quitFloating)emit quitRequested();else emit dismissRequested();
        return;
    }
    ModeState mode(m_options.modePath);
    if(!mode.canEdit()){setStatus(mode.status(),true);return;}
    if(mode.mode()!="floating"){
        if(quitFloating)emit quitRequested();else emit dismissRequested();
        return;
    }
    const auto options=m_options;const auto revision=mode.revision();const int preferred=mode.lastPanelId();
    start([options,revision,preferred,quitFloating]{
        Result result;result.closeHandoff=true;result.quitFloating=quitFloating;result.expectedRevision=revision;result.hasPanels=true;
        if(!inspect(options,result.panels,result.message))return result;
        QList<int> installed;
        for(const auto &value:result.panels){const auto panel=value.toMap();if(panel.value("hasIsland").toBool())installed.append(panel.value("id").toInt());}
        if(installed.contains(preferred))result.returnPanel=preferred;
        else if(installed.size()==1)result.returnPanel=installed.first();
        else {
            result.message=installed.isEmpty()?"No installed panel Island was found. Enable a panel in Modes & startup; Floating stayed open."
                :"Several panel Islands are installed. Choose a panel in Modes & startup before closing Floating.";
            return result;
        }
        result.ok = waitForPanel(options, result.returnPanel, revision, result.message);
        if(result.ok)result.message="Returned to panel "+QString::number(result.returnPanel)+".";
        return result;
    });
    if(m_busy)setStatus("Returning to panel…",false);
}
void SessionControl::openSpotifyWeb() {
    openWebPage("spotify-web");
}
void SessionControl::openAssistant(const QString &id){
    if(!AssistantSections::validId(id) || !webSupported()){setStatus("This assistant web page needs the Web build.",true);return;}
    if(!m_options.panelContext){emit showRequested();emit pageRequested(id);return;}
    emit pageRequested(id);
}
void SessionControl::openWebPage(const QString &page) {
    if(page!="spotify-web" && page!="telegram" && page!="notion"){setStatus("Unknown web page.",true);return;}
    if(!webSupported()){setStatus("Web pages need the Web build: nix run .#web -- --show",true);return;}
    if(!m_options.panelContext){emit showRequested();emit pageRequested(page);return;}
    emit pageRequested(page);
}
void SessionControl::setAutostart(bool enabled) {
    const auto options = m_options; const auto expected = m_startupBytes;
    start([options, expected, enabled] {
        Result result;
        if (!QDir().mkpath(QFileInfo(options.autostartPath).absolutePath())) {
            result.message = "Cannot create the startup folder."; return result;
        }
        QLockFile lock(options.autostartPath + ".lock");
        if (!lock.tryLock(0)) { result.message = "Startup settings are being saved elsewhere. Try again."; return result; }
        auto current = readStartupFile(options.autostartPath);
        if (!current.editable) { result.message = "The existing startup file is customized or unavailable. It was preserved."; return result; }
        if (current.bytes != expected) { result.message = "Startup settings changed elsewhere. Refresh before trying again."; return result; }
        if (enabled) {
            // GIO resolves the executable before expanding %% field escapes.
            // Reject paths it cannot resolve rather than save a broken entry.
            if (options.executable.contains('%') || options.executable.contains('=')) {
                result.message = "Autostart requires an executable path without '%' or '='."; return result;
            }
            for (const auto &path : {options.executable, options.configPath})
                for (const auto ch : path) if (ch.isNull() || ch.category() == QChar::Other_Control) {
                    result.message = "This startup path contains an unsupported character."; return result;
                }
            if (!keepRuntime(options, result.message)) return result;
            current.exec = execArgument(options.executable) + " --config " + execArgument(options.configPath) + " --startup";
            current.release = QLatin1String(version);
        } else if (current.bytes.isEmpty()) { result.ok = true; result.message = "Floating startup is already disabled."; return result; }
        // Recheck after potentially slow Nix rooting, even under our lock:
        // external startup editors do not participate in the Dev Island lock.
        const auto latest = readStartupFile(options.autostartPath);
        if (!latest.editable || latest.bytes != current.bytes) { result.message = "Startup settings changed elsewhere. Refresh before trying again."; return result; }
        result.ok = saveFile(options.autostartPath, startupBytes(current.exec, current.release, enabled));
        result.message = result.ok ? (enabled ? "Dev Island will start on login in the selected mode." : "Dev Island startup is disabled.")
                                   : "Cannot save startup settings. The existing file was preserved.";
        return result;
    });
}
void SessionControl::changePanel(int panelId, bool enable) {
    const auto options = m_options;
    if (!options.panelsAllowed || (options.panelContext && !enable)) {
        setStatus("Open Floating and use its Modes & startup page to remove the panel widget.", true); return;
    }
    start([options, panelId, enable] {
        Result result; QVariantList panels;
        if (!inspect(options, panels, result.message)) return result;
        bool found = false;
        for (const auto &panel : panels) if (panel.toMap()["id"].toInt() == panelId) found = true;
        if (!found) { result.message = "The selected native top panel is no longer available. Refresh the list."; return result; }
        QString output;
        result.ok = run(options.executable, {enable ? "--enable-panel-mode" : "--disable-panel-mode", QString::number(panelId)}, output, result.message, 120000);
        if (result.ok) {
            result.message = QString(enable ? "Panel mode selected on top panel %1." : "Island removed from top panel %1.").arg(panelId);
            const auto backup = QRegularExpression("(?:^|\\n)Backup: ([^\\n]+)").match(output);
            if (backup.hasMatch()) result.message += "\nBackup: " + backup.captured(1);
            QString error; result.hasPanels = inspect(options, result.panels, error);
            if (!result.hasPanels) result.message += "\nRefresh to check the current panel list. " + error;
        }
        return result;
    });
}
QString SessionControl::requestToken(const QString &configPath) {
    QFile file(configPath + ".show-request");
    if (!file.open(QIODevice::ReadOnly) || file.size() > 1024) return {};
    const auto object = QJsonDocument::fromJson(file.readAll()).object();
    if (object["schemaVersion"] != QJsonValue(1)) return {};
    const auto nonce = object["nonce"].toString();
    return QUuid(nonce).isNull() ? QString() : nonce;
}
bool SessionControl::requestExisting(const QString &configPath, QString &error, const QString &page, const QString &requestedNonce) {
    if(!page.isEmpty() && page!="home" && page!="spotify-web" && page!="telegram" && page!="notion" && page!="telegram-native" && page!="notion-native" && !AssistantSections::validId(page)){error="Invalid requested page.";return false;}
    if(!requestedNonce.isEmpty() && QUuid(requestedNonce).isNull()){error="Invalid request token.";return false;}
    const auto nonce=requestedNonce.isEmpty()?QUuid::createUuid().toString(QUuid::WithoutBraces):requestedNonce;
    const auto data = QJsonDocument(QJsonObject{{"schemaVersion", 1}, {"nonce", nonce},{"page",page}}).toJson();
    if (!saveFile(configPath + ".show-request", data)) { error = "Cannot request the running Floating window."; return false; }
    return true;
}
void SessionControl::acknowledgeFloatingShown() {
    const auto nonce = requestToken(m_options.configPath);
    if (nonce.isEmpty() || m_options.panelContext) return;
    const auto path = m_options.configPath + ".show-ack.json";
    if (QFileInfo(path).isSymLink()) return;
    saveFile(path, QJsonDocument(QJsonObject{{"nonce", nonce}, {"version", QLatin1String(version)}}).toJson());
}
QString SessionControl::requestedPage(const QString &configPath) {
    QFile file(configPath+".show-request");if(!file.open(QIODevice::ReadOnly)||file.size()>1024)return {};
    const auto object=QJsonDocument::fromJson(file.readAll()).object();
    if(object.value("schemaVersion")!=QJsonValue(1)||QUuid(object.value("nonce").toString()).isNull())return {};
    const auto page=object.value("page").toString();
    return page=="home" || page=="spotify-web" || page=="telegram" || page=="notion" || page=="telegram-native" || page=="notion-native" || AssistantSections::validId(page) ? page : QString();
}
void SessionControl::listenForRequests(QString initialToken) {
    m_lastRequest = std::move(initialToken);
    m_requests.addPath(QFileInfo(m_options.configPath).absolutePath());
    connect(&m_requests, &QFileSystemWatcher::directoryChanged, this, [this] { checkRequest(); });
    checkRequest();
}
void SessionControl::checkRequest() {
    const auto token = requestToken(m_options.configPath);
    if (!token.isEmpty() && token != m_lastRequest) {
        m_lastRequest = token;
        const auto page=requestedPage(m_options.configPath);
        // Login must not turn a newer Panel selection back into Floating.
        // The application's Home handler reveals only an already selected Floating.
        if(page!="home")emit showRequested();
        if(!page.isEmpty())emit pageRequested(page);
    }
}
