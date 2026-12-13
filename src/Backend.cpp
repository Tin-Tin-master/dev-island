#include "Backend.h"
#include <QProcess>
#include <QProcessEnvironment>
#include <QStandardPaths>
#include "DesktopApps.h"
#include <QFutureWatcher>
#include <QtConcurrent/QtConcurrentRun>
#include <QDesktopServices>
#include <QDir>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLockFile>
#include <QProcess>
#include <QSaveFile>
#include <QSet>
#include <QTimer>
#include <QStandardPaths>
#include <QUuid>
#include <QUrl>
#include <algorithm>

Backend::Backend(QString configPath, bool dryRun, QObject *parent, bool initialize)
    : QObject(parent), m_accounts(dryRun, this), m_model(this), m_path(std::move(configPath)),
      m_fileShelf(m_path + ".shelf.ini", this), m_utilities(m_path + ".tools.ini", this),
      m_preferences(Preferences::pathFor(m_path), this),
      m_sessionControl(SessionControl::defaults(m_path, dryRun), this),m_mode(ModeState::defaultPath(),this),
      m_media(dryRun,this),m_artwork(this),m_lyrics(dryRun,this),m_spotify(SpotifyOptions{m_path+".spotify.json",dryRun},this),m_webPolicy(dryRun,this),m_telegramPolicy("telegram",dryRun,this),m_notionPolicy("notion",dryRun,this),m_nativeTelegram(m_path,dryRun,this),m_nativeNotion(m_path,NativeAppOptions::Notion,dryRun,this),m_assistants(m_path,dryRun,this),m_terminal(dryRun,this),m_jarvis(m_path,dryRun,this),m_dryRun(dryRun)
{
    connect(&m_utilities, &UtilityStore::reminder, this, [](const QString &title) {
        auto message = QDBusMessage::createMethodCall("org.freedesktop.Notifications", "/org/freedesktop/Notifications",
                                                       "org.freedesktop.Notifications", "Notify");
        message.setArguments({QStringLiteral("Dev Island"), uint(0), QStringLiteral("appointment-reminder"),
                              QObject::tr("Reminder"), title.toHtmlEscaped(), QStringList{}, QVariantMap{}, -1});
        QDBusConnection::sessionBus().send(message);
    });
    m_jarvisPageTimer.setSingleShot(true);m_jarvisPageTimer.setInterval(7500);
    connect(&m_jarvisPageTimer,&QTimer::timeout,this,[this]{
        NativeAppSession *native=m_jarvisPageTarget=="telegram"?&m_nativeTelegram:m_jarvisPageTarget=="notion"?&m_nativeNotion:m_jarvisPageTarget=="youtube"?qobject_cast<NativeAppSession *>(m_assistants.webFor("youtube")):nullptr;
        finishJarvisPage(false,"requested",m_jarvisPageSelected?"The page was selected, but Island could not confirm the application became ready. "+(native?native->status():QString()):"The Island page did not acknowledge the request. Open Island and retry.");
    });
    m_jarvis.setDesktopActionHandler([this](QString id,QString action,QString target,JarvisController::DesktopResult reply){performJarvisAction(std::move(id),std::move(action),std::move(target),std::move(reply));});
    connect(&m_jarvis,&JarvisController::desktopActionInvalidated,this,&Backend::cancelJarvisPage);
    m_nativeNotion.setIslandExecutable(SessionControl::defaults(m_path,dryRun).executable);
    m_assistants.configureRuntime(SessionControl::defaults(m_path,dryRun).executable,"floating");
    connect(&m_assistants,&AssistantSections::externalLinkRequested,this,[](const QUrl &url){QDesktopServices::openUrl(url);});
    connect(&m_nativeNotion,&NativeAppSession::linkActivated,this,[this]{
        if(m_sessionControl.panelContext()){
            const int panel=m_mode.panelId()>0?m_mode.panelId():m_mode.lastPanelId();
            if(panel>0)m_sessionControl.activatePanel(panel);
        }else emit m_sessionControl.showRequested();
    });
    connect(&m_webPolicy,&SpotifyWebPolicy::externalLinkRequested,this,[](const QUrl &url){QDesktopServices::openUrl(url);});
    for(auto *policy:{&m_telegramPolicy,&m_notionPolicy})connect(policy,&ServiceWebPolicy::externalLinkRequested,this,[](const QUrl &url){QDesktopServices::openUrl(url);});
    connect(&m_spotify,&SpotifyClient::authorizationRequested,this,[](const QUrl &url){QDesktopServices::openUrl(url);});
    connect(&m_spotify,&SpotifyClient::externalLinkRequested,this,[](const QUrl &url){QDesktopServices::openUrl(url);});
    connect(&m_spotify,&SpotifyClient::playbackRequested,&m_media,&MediaController::refresh);
    connect(&m_media,&MediaController::changed,this,[this]{m_lyrics.setTrack(m_media.track());m_artwork.setSource(QUrl(m_media.track().value("artUrl").toString()));});
    connect(&m_media,&MediaController::positionChanged,this,[this]{m_lyrics.setPosition(m_media.position());});
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, [this] { reload(); });
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, [this] { reload(); });
    if (initialize && !QFileInfo::exists(m_path)) {
        QDir().mkpath(QFileInfo(m_path).absolutePath());
        QLockFile lock(m_path + ".lock");
        if (lock.tryLock(0) && !QFileInfo::exists(m_path))
            write({{"github", "GitHub", "url", "https://github.com", {}},
                   {"notion", "Notion", "url", "https://www.notion.so", {}},
                   {"clion", "CLion", "command", "clion", {}},
                   {"terminal", "Terminal", "command", "konsole", {}}});
    }
    connect(&m_preferences,&Preferences::changed,this,&Backend::configureJarvis);
    connect(&m_mode,&ModeState::changed,this,&Backend::configureJarvis);
    // Panel construction sets its context immediately after this constructor.
    QTimer::singleShot(0,this,&Backend::configureJarvis);
    reload();
}
void Backend::setPanelContext(bool panel){m_sessionControl.setPanelContext(panel);configureJarvis();}
Backend::~Backend(){cancelJarvisPage();disconnect(&m_jarvis,nullptr,this,nullptr);}
void Backend::configureJarvis(){
    const bool owner=m_mode.mode()==(m_sessionControl.panelContext()?QStringLiteral("panel"):QStringLiteral("floating"));
    m_utilities.setOwner(owner && !m_dryRun);
    m_jarvis.configure(m_preferences.values(),owner);
}
void Backend::cancelJarvisPage(){
    if(m_jarvisActionAllowed)*m_jarvisActionAllowed=false;
    m_jarvisActionAllowed.reset();
    m_jarvisPageTimer.stop();disconnect(m_jarvisNativeConnection);m_jarvisNativeConnection={};
    m_jarvisPageId.clear();m_jarvisPageTarget.clear();m_jarvisPageReply={};m_jarvisPageSelected=false;
}
void Backend::finishJarvisPage(bool ok,QString state,QString message){
    auto reply=std::move(m_jarvisPageReply);cancelJarvisPage();if(reply)reply(ok,std::move(state),std::move(message));
}
void Backend::performJarvisAction(QString id,QString action,QString target,JarvisController::DesktopResult reply){
    if(m_dryRun){reply(false,"requested","Local actions are disabled in preview mode.");return;}
    if(m_jarvisActionAllowed)*m_jarvisActionAllowed=false;
    m_jarvisActionAllowed=std::make_shared<bool>(true);const auto allowed=m_jarvisActionAllowed;
    if(action=="media_control"){
        m_media.requestAction(target,[reply=std::move(reply)](bool ok,QString message){reply(ok,"requested",std::move(message));},[allowed]{return *allowed;});return;
    }
    if(action!="open_section" || !QStringList{"telegram","youtube","notion","music","terminal","home","shortcuts"}.contains(target)){
        reply(false,"requested","Unsupported Island action.");return;
    }
    if(m_jarvisPageReply){reply(false,"requested","Another Island page request is still pending.");return;}
    NativeAppSession *native=target=="telegram"?&m_nativeTelegram:target=="notion"?&m_nativeNotion:target=="youtube"?qobject_cast<NativeAppSession *>(m_assistants.webFor("youtube")):nullptr;
    if(native && !native->supported() && !m_accounts.connected(target)){reply(false,"requested","This application cannot be embedded in the installed build. "+native->status());return;}
    m_jarvisPageId=std::move(id);m_jarvisPageTarget=std::move(target);m_jarvisPageReply=std::move(reply);m_jarvisPageSelected=false;
    if(native)m_jarvisNativeConnection=connect(native,&NativeAppSession::changed,this,&Backend::checkJarvisPage);
    m_jarvisPageTimer.start();emit jarvisPageRequested(m_jarvisPageId,m_jarvisPageTarget);
    if(!m_sessionControl.panelContext())emit m_sessionControl.showRequested();
}
void Backend::acknowledgeJarvisPage(const QString &id,const QString &page,bool selected,bool accountView){
    if(id!=m_jarvisPageId || page!=m_jarvisPageTarget || !m_jarvisPageReply)return;
    if(!selected){finishJarvisPage(false,"requested","The requested Island page is not available.");return;}
    if(accountView && (page=="telegram" || page=="notion")){finishJarvisPage(true,"completed","Island opened the "+page+" account page.");return;}
    m_jarvisPageSelected=true;checkJarvisPage();
}
void Backend::checkJarvisPage(){
    if(!m_jarvisPageReply || !m_jarvisPageSelected)return;
    NativeAppSession *native=m_jarvisPageTarget=="telegram"?&m_nativeTelegram:m_jarvisPageTarget=="notion"?&m_nativeNotion:m_jarvisPageTarget=="youtube"?qobject_cast<NativeAppSession *>(m_assistants.webFor("youtube")):nullptr;
    if(!native){finishJarvisPage(true,"requested","Island selected the "+m_jarvisPageTarget+" page.");return;}
    if(native->attached())finishJarvisPage(true,"completed",native->applicationName()+" is ready inside Island.");
}
QString Backend::defaultConfigPath()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + "/dev-island/items.json";
}
QVariantList Backend::entries() const
{
    QVariantList result;
    for (const auto &item : m_model.items()) {
        auto entry = item.toJson().toVariantMap();
        if (item.kind == "desktop" || item.kind == "embedded") {
            const auto icon = m_applicationIcons.value(item.target);
            entry["iconName"] = icon.value("iconName", "application-x-executable");
            entry["iconSource"] = icon.value("iconSource", "");
        }
        result.append(entry);
    }
    return result;
}
QStringList Backend::groups() const
{
    QStringList result{"General"};
    for (const auto &item : m_model.items()) if (!result.contains(item.group)) result.append(item.group);
    std::sort(result.begin() + 1, result.end(), [](const auto &a, const auto &b) {
        return QString::localeAwareCompare(a, b) < 0;
    });
    return result;
}
void Backend::refreshApplications()
{
    if (m_applicationsLoading) return;
    m_applicationsLoading = true;
    m_applicationsStatus = "Reading installed applications…";
    emit applicationsChanged();
    auto *watcher = new QFutureWatcher<DesktopApps::ScanResult>(this);
    connect(watcher, &QFutureWatcher<DesktopApps::ScanResult>::finished, this, [this, watcher] {
        const auto result = watcher->result();
        m_applications.clear(); m_applicationIcons.clear();
        for (const auto &app : result.applications) {
            const auto data = app.toVariant();
            m_applications.append(data); m_applicationIcons.insert(app.id, data);
        }
        m_applicationsLoading = false;
        m_applicationsLoaded = true;
        m_applicationsStatus = result.limited ? "Application scan limit reached. Some entries were omitted."
            : (m_applications.isEmpty() ? "No installed applications found." : QString::number(m_applications.size()) + " installed applications");
        emit applicationsChanged(); emit changed();
        watcher->deleteLater();
    });
    const auto locations = DesktopApps::dataLocations();
    watcher->setFuture(QtConcurrent::run([locations] { return DesktopApps::scan(locations); }));
}
void Backend::setStatus(QString message, bool error)
{
    m_status = std::move(message); m_error = error; emit statusChanged();
}
void Backend::watch()
{
    // QSaveFile replaces the inode. Watch the directory too and re-arm the file.
    const auto directory = QFileInfo(m_path).absolutePath();
    if (QFileInfo::exists(directory) && !m_watcher.directories().contains(directory))
        m_watcher.addPath(directory);
    if (QFileInfo(m_path).isFile() && !m_watcher.files().contains(m_path))
        m_watcher.addPath(m_path);
}
bool Backend::read(QList<AppItem> &entries)
{
    QFile file(m_path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > 1024 * 1024) {
        setStatus("Cannot read shortcuts. The original file is preserved: " + m_path, true);
        return false;
    }
    const auto bytes = file.readAll();
    QJsonParseError parse;
    const auto doc = QJsonDocument::fromJson(bytes, &parse);
    if (parse.error != QJsonParseError::NoError || !doc.isObject()) {
        setStatus("Invalid shortcut JSON. Repair the file, then use Reload.", true); return false;
    }
    const auto root = doc.object();
    if (root.value("schemaVersion") != QJsonValue(1) || !root.value("items").isArray()
        || root.value("items").toArray().size() > 64) {
        setStatus("Unsupported shortcut schema. The original file is preserved.", true); return false;
    }
    QSet<QString> ids;
    for (const auto &value : root["items"].toArray()) {
        AppItem item; QString error;
        if (!value.isObject() || !AppItem::fromJson(value.toObject(), item, error) || ids.contains(item.id)) {
            setStatus("Invalid or duplicate shortcut. The original file is preserved. " + error, true); return false;
        }
        ids.insert(item.id); entries.append(item);
    }
    return true;
}
bool Backend::reload()
{
    const bool wasReadOnly = m_readOnly;
    QList<AppItem> entries;
    const bool ok = read(entries);
    m_readOnly = !ok;
    if (ok) {
        QJsonArray values, previous;
        for (const auto &item : entries) values.append(item.toJson());
        for (const auto &item : m_model.items()) previous.append(item.toJson());
        if (values != previous || wasReadOnly || m_status.isEmpty()) {
            m_model.replace(entries); pruneEmbeddedApps(); emit changed();
            setStatus(m_dryRun ? "Preview mode: actions will not launch applications." : "Ready");
        } else if (wasReadOnly != m_readOnly) emit statusChanged();
    } else {
        // Never expose stale launch targets after corruption or removal.
        if (m_model.rowCount()) { m_model.replace({}); pruneEmbeddedApps(); emit changed(); }
        emit statusChanged();
    }
    watch();
    if (ok && !m_applicationsLoaded && !m_applicationsLoading)
        for (const auto &item : m_model.items()) if (item.kind == "desktop" || item.kind == "embedded") { refreshApplications(); break; }
    return ok;
}
bool Backend::write(const QList<AppItem> &items)
{
    QJsonArray values;
    for (const auto &item : items) values.append(item.toJson());
    const auto data = QJsonDocument(QJsonObject{{"schemaVersion", 1}, {"items", values}}).toJson();
    if (data.size() > 1024 * 1024) { setStatus("Shortcuts exceed the 1 MiB limit.", true); return false; }
    QSaveFile file(m_path);
    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit()) {
        setStatus("Cannot save shortcuts. No changes were applied.", true); return false;
    }
    m_model.replace(items);
    pruneEmbeddedApps();
    m_readOnly = false;
    emit changed();
    setStatus(m_dryRun ? "Preview mode: actions will not launch applications." : "Saved");
    watch();
    return true;
}
bool Backend::change(const std::function<bool(QList<AppItem> &)> &operation)
{
    QLockFile lock(m_path + ".lock");
    if (!lock.tryLock(0)) { setStatus("Shortcuts are being saved elsewhere. Try again.", true); return false; }
    QList<AppItem> latest;
    if (!read(latest)) { m_readOnly = true; emit statusChanged(); return false; }
    m_readOnly = false;
    // The operation runs on the latest data under a shared interprocess lock.
    const auto hasDesktop = [](const QList<AppItem> &items) {
        return std::any_of(items.begin(), items.end(), [](const AppItem &item) { return item.kind == "desktop" || item.kind == "embedded"; });
    };
    const auto hasGroups = [](const QList<AppItem> &items) {
        return std::any_of(items.begin(), items.end(), [](const AppItem &item) { return item.group != "General"; });
    };
    const auto hasProjects = [](const QList<AppItem> &items) {
        return std::any_of(items.begin(), items.end(), [](const AppItem &item) { return item.kind == "project"; });
    };
    const auto hasEmbedded = [](const QList<AppItem> &items) {
        return std::any_of(items.cbegin(), items.cend(), [](const AppItem &item){return item.kind=="embedded";});
    };
    const bool hadEmbedded = hasEmbedded(latest);
    const bool hadDesktop = hasDesktop(latest), hadGroups = hasGroups(latest);
    const bool hadProjects = hasProjects(latest);
    if (!operation(latest)) return false;
    const auto backupBeforeExtension = [&](const QString &suffix) {
        const auto backupPath = m_path + suffix;
        if (QFileInfo::exists(backupPath)) {
            if (QFileInfo(backupPath).isFile()) return true;
            setStatus("The backup path is not a file; no changes were saved.", true); return false;
        }
        QFile original(m_path);
        if (!original.open(QIODevice::ReadOnly)) { setStatus("Cannot back up shortcuts; no changes were saved.", true); return false; }
        const auto data = original.readAll();
        QSaveFile backup(backupPath);
        if (!backup.open(QIODevice::WriteOnly) || backup.write(data) != data.size() || !backup.commit()) {
            setStatus("Cannot back up shortcuts; no changes were saved.", true); return false;
        }
        return true;
    };
    if (!hadEmbedded && hasEmbedded(latest) && !backupBeforeExtension(".before-embedded.bak")) return false;
    if (!hadDesktop && hasDesktop(latest) && !backupBeforeExtension(".before-desktop.bak")) return false;
    if (!hadGroups && hasGroups(latest) && !backupBeforeExtension(".before-groups.bak")) return false;
    if (!hadProjects && hasProjects(latest) && !backupBeforeExtension(".before-projects.bak")) return false;
    return write(latest);
}
bool Backend::addItem(QString label, QString kind, QString target, QString arguments)
{
    return saveItem({{"label", label}, {"kind", kind}, {"target", target},
                     {"arguments", kind == "command" ? QProcess::splitCommand(arguments) : QStringList{}}});
}
bool Backend::saveItem(const QVariantMap &draft, const QVariantMap &original)
{
    auto json = QJsonObject::fromVariantMap(draft);
    const auto existingId = json.value("id").toString();
    if (existingId.isEmpty()) json["id"] = QUuid::createUuid().toString(QUuid::WithoutBraces);
    json["label"] = json.value("label").toString().trimmed();
    json["target"] = json.value("target").toString().trimmed();
    if (json.value("kind").toString() == "project") {
        auto folder = json.value("target").toString();
        if (folder == "~") folder = QDir::homePath();
        else if (folder.startsWith("~/")) folder = QDir::homePath() + folder.mid(1);
        json["target"] = QDir::cleanPath(folder);
    }
    AppItem replacement; QString error;
    if (!AppItem::fromJson(json, replacement, error)) { setStatus(error, true); return false; }
    if (replacement.kind == "project" && !QFileInfo(replacement.target).isDir()
        && !(original.value("kind").toString() == "project" && original.value("target").toString() == replacement.target)) {
        setStatus("Choose an existing project folder.", true); return false;
    }
    // UI icon fields are presentation metadata, not part of the saved snapshot.
    auto expected = QJsonObject::fromVariantMap(original);
    expected.remove("iconName"); expected.remove("iconSource");
    if ((replacement.kind == "desktop" || replacement.kind == "embedded") && !DesktopApps::resolve(replacement.target, DesktopApps::dataLocations())) {
        setStatus("This application is unavailable. Refresh Installed apps and choose it again.", true); return false;
    }
    return change([&](QList<AppItem> &items) {
        if (existingId.isEmpty()) {
            if (items.size() >= 64) { setStatus("Up to 64 shortcuts are supported.", true); return false; }
            items.append(replacement); return true;
        }
        for (auto &item : items) {
            if (item.id != existingId) continue;
            if (original.isEmpty() || item.toJson() != expected) {
                setStatus("This shortcut changed elsewhere. Cancel and reopen it to see the latest version.", true); return false;
            }
            item = replacement; return true;
        }
        setStatus("This shortcut was removed elsewhere. Cancel and add it as a new shortcut.", true); return false;
    });
}
bool Backend::removeItem(const QString &id, const QVariantMap &original)
{
    auto expected = QJsonObject::fromVariantMap(original);
    expected.remove("iconName"); expected.remove("iconSource");
    return change([&](QList<AppItem> &items) {
        for (qsizetype i = 0; i < items.size(); ++i) if (items[i].id == id) {
            if (!original.isEmpty() && items[i].toJson() != expected) {
                setStatus("This shortcut changed elsewhere. Reload before removing it.", true); return false;
            }
            items.removeAt(i); return true;
        }
        setStatus("The selected shortcut no longer exists.", true); return false;
    });
}
bool Backend::moveItem(const QString &id, int direction)
{
    if (direction != -1 && direction != 1) return false;
    return change([&](QList<AppItem> &items) {
        for (qsizetype i = 0; i < items.size(); ++i) if (items[i].id == id) {
            const auto to = i + direction;
            if (to < 0 || to >= items.size()) return false;
            items.move(i, to); return true;
        }
        setStatus("The selected shortcut no longer exists.", true); return false;
    });
}
bool Backend::moveItemInGroup(const QString &id, int direction, const QString &expectedGroup)
{
    if (direction != -1 && direction != 1) return false;
    return change([&](QList<AppItem> &items) {
        for (qsizetype i = 0; i < items.size(); ++i) if (items[i].id == id) {
            if (items[i].group != expectedGroup) {
                setStatus("This shortcut moved to another group. Refresh the list.", true); return false;
            }
            for (qsizetype to = i + direction; to >= 0 && to < items.size(); to += direction)
                if (items[to].group == expectedGroup) { items.swapItemsAt(i, to); return true; }
            return false;
        }
        setStatus("The selected shortcut no longer exists.", true); return false;
    });
}
bool Backend::changeGroup(const QString &name, const QString &replacement, const QStringList &expectedMembers)
{
    QString error;
    if (name == "General") { setStatus("General is the default group. Assign its shortcuts individually.", true); return false; }
    if (!AppItem::validateGroup(name, error) || !AppItem::validateGroup(replacement, error)) {
        setStatus(error, true); return false;
    }
    return change([&](QList<AppItem> &items) {
        QStringList current;
        bool destinationExists = false;
        for (const auto &item : items) {
            if (item.group == name) current.append(item.id);
            if (item.group == replacement) destinationExists = true;
        }
        auto expected = expectedMembers;
        current.sort(); expected.sort();
        if (current.isEmpty() || current != expected) {
            setStatus("Group membership changed elsewhere. Close and reopen Groups before trying again.", true); return false;
        }
        if (replacement != "General" && replacement != name && destinationExists) {
            setStatus("A group with that name already exists. Choose another name.", true); return false;
        }
        for (auto &item : items) if (item.group == name) item.group = replacement;
        return true;
    });
}
bool Backend::renameGroup(const QString &name, QString replacement, const QStringList &expectedMembers)
{
    replacement = replacement.trimmed();
    if (replacement.isEmpty() || replacement == "General") {
        setStatus("Choose a new group name, or use Move to General.", true); return false;
    }
    return changeGroup(name, replacement, expectedMembers);
}
bool Backend::removeGroup(const QString &name, const QStringList &expectedMembers)
{
    return changeGroup(name, "General", expectedMembers);
}
void Backend::pruneEmbeddedApps()
{
    for (auto it = m_embeddedApps.begin(); it != m_embeddedApps.end();) {
        auto *session = it.value();
        const auto &items = m_model.items();
        const auto saved = std::find_if(items.cbegin(), items.cend(), [&](const AppItem &item) {
            return item.id == it.key() && item.kind == "embedded" && item.target == session->service();
        });
        if (saved != items.cend()) {
            session->setDesktopName(saved->label);
            ++it;
            continue;
        }
        it = m_embeddedApps.erase(it);
        session->stop();
        session->deleteLater();
    }
}
QObject *Backend::embeddedAppFor(const QString &id)
{
    if (auto *cached = m_embeddedApps.value(id)) return cached;
    for (const auto &item : m_model.items()) {
        if (item.id != id || item.kind != "embedded") continue;
        auto options = NativeAppSession::installedOptions(item.target,item.label,m_dryRun);
        options.role = m_sessionControl.panelContext() ? "panel" : "floating";
        const auto app = DesktopApps::resolve(item.target, DesktopApps::dataLocations());
        if (app) {
            const auto command = DesktopApps::embeddedCommand(*app);
            options.executable = command.program;
            options.desktopArguments = command.arguments;
            options.desktopDirectory = command.directory;
            options.desktopError = command.error;
        } else options.desktopError = "This installed application is no longer available.";
        auto *session = new NativeAppSession(m_path,std::move(options),this);
        m_embeddedApps.insert(id,session);
        return session;
    }
    return nullptr;
}
bool Backend::launchDesktop(const AppItem &item)
{
    const auto target = item.target, label = item.label;
    const auto locations = DesktopApps::dataLocations();
    setStatus("Opening " + label + "…");
    auto *watcher = new QFutureWatcher<DesktopApps::LaunchResult>(this);
    connect(watcher, &QFutureWatcher<DesktopApps::LaunchResult>::finished, this, [this, watcher, label] {
        const auto result = watcher->result();
        setStatus(result.ok ? "Opened " + label : "Could not open " + label + ". " + result.error, !result.ok);
        if (!result.ok) emit activationFailed();
        watcher->deleteLater();
    });
    watcher->setFuture(QtConcurrent::run([target, locations] { return DesktopApps::launch(target, locations); }));
    return true;
}
bool Backend::activate(const QString &id, bool dryRun)
{
    if (!reload()) return false;
    for (const auto &item : m_model.items()) {
        if (item.id != id) continue;
        if (item.kind == "project") {
            const auto projectId = item.id;
            return activateProject(projectId, "folder", dryRun);
        }
        if (item.kind == "embedded") {
            if (!dryRun) emit embeddedAppRequested(item.id);
            return true;
        }
        if (m_dryRun || dryRun) { setStatus("Would open: " + item.target); return true; }
        if (item.kind == "desktop") return launchDesktop(item);
        const bool ok = item.kind == "url" ? QDesktopServices::openUrl(QUrl(item.target))
            : QProcess::startDetached(item.target, item.arguments);
        setStatus(ok ? "Opened " + item.label : "Could not open " + item.label + ". Check its executable or website.", !ok);
        return ok;
    }
    setStatus("The selected shortcut no longer exists.", true); return false;
}

bool Backend::prepareProjectTerminal(const QString &id)
{
    if(!reload())return false;
    for(const auto &item:m_model.items())if(item.id==id && item.kind=="project") {
        if(item.project.terminal.isEmpty()){setStatus("The project's terminal action is disabled.",true);return false;}
        if(!QFileInfo(item.target).isDir()){setStatus("The project folder is unavailable.",true);return false;}
        if(m_terminal.running()){setStatus("An embedded shell is already running; its current job was kept.");return true;}
        const auto folder=item.target;
        const bool started=m_terminal.start(folder);
        setStatus(m_dryRun?"Preview: embedded shell is disabled.":m_terminal.status(),!started && !m_dryRun);
        return started || m_dryRun;
    }
    setStatus("This project is no longer available.",true);return false;
}
bool Backend::activateProject(const QString &id, const QString &action, bool dryRun)
{
    if (!reload()) return false;
    AppItem project;
    bool found = false;
    for (const auto &item : m_model.items()) if (item.id == id) { project = item; found = true; break; }
    if (!found || project.kind != "project") { setStatus("This project no longer exists. Refresh the list.", true); return false; }
    QUrl url;
    QString program, title;
    QStringList args;
    if (action == "repository" || action == "notes") {
        const auto address = action == "repository" ? project.project.repositoryUrl : project.project.notesUrl;
        if (address.isEmpty()) { setStatus("Add this project link in Edit first.", true); return false; }
        url = QUrl(address); title = action == "repository" ? "repository" : "notes";
    } else {
        if (action != "folder" && action != "ide" && action != "terminal") {
            setStatus("Unknown project action.", true); return false;
        }
        if (!QFileInfo(project.target).isDir()) {
            setStatus("The project folder is unavailable. Reconnect it or choose another folder in Edit.", true); return false;
        }
        if (action == "folder") { url = QUrl::fromLocalFile(project.target); title = "folder"; }
        else if (action == "ide") {
            program = project.project.ide; args = project.arguments; args.append(project.target); title = "IDE";
        } else {
            program = project.project.terminal; args = {"--workdir", project.target}; title = "terminal";
        }
        if (action != "folder" && program.isEmpty()) {
            setStatus("Configure this project's " + title + " executable in Edit first.", true); return false;
        }
    }
    if (m_dryRun || dryRun) { setStatus("Would open " + title + " for " + project.label); return true; }
    const bool ok = url.isEmpty() ? QProcess::startDetached(program, args, project.target) : QDesktopServices::openUrl(url);
    setStatus(ok ? "Opened " + title + " for " + project.label
                 : "Could not open " + title + " for " + project.label + ". Check its executable or link.", !ok);
    return ok;
}

QVariantMap Backend::outsidePlan(const QString &page){
    QString service=page;
    if(m_assistants.contains(page)){
        if(m_assistants.resolvedMode(page)=="terminal"){
            const auto cli=m_assistants.outsidePlan(page);const auto terminal=QStandardPaths::findExecutable("konsole");
            if(cli.isEmpty() || terminal.isEmpty())return {};
            QStringList args{"--separate","--workdir",cli.value("directory").toString(),"-e",cli.value("program").toString()};args.append(cli.value("arguments").toStringList());
            return {{"program",terminal},{"arguments",args},{"directory",cli.value("directory")},{"ownRuntime",false}};
        }
        for(const auto &value:m_assistants.sections()){const auto row=value.toMap();if(row.value("id")==page){const auto provider=row.value("provider").toString();service=provider=="codex"?"codex-web":provider=="claude-code"?"claude-code-web":provider;break;}}
    }
    if(NativeAppSession::validWebService(service))return {{"program",SessionControl::defaults(m_path,m_dryRun).executable},{"arguments",QStringList{"--app-window",service}},{"directory",QDir::homePath()},{"ownRuntime",true}};
    if(page=="telegram")return {{"program",m_nativeTelegram.executable()},{"arguments",QStringList{}},{"directory",QDir::homePath()},{"ownRuntime",false}};
    if(page=="notion")return {{"program",m_nativeNotion.executable()},{"arguments",QStringList{"run","--branch=stable","com.notion.app.desktop.notion"}},{"directory",QDir::homePath()},{"ownRuntime",false}};
    if(page=="terminal")return {{"program",QStandardPaths::findExecutable("konsole")},{"arguments",QStringList{"--separate","--workdir",m_terminal.directory().isEmpty()?QDir::homePath():m_terminal.directory()}},{"directory",QDir::homePath()},{"ownRuntime",false}};
    return {};
}
bool Backend::openSectionOutside(const QString &page){
    if(page.startsWith("app-")){
        if(!reload())return false;
        for(const auto &item:m_model.items())if(item.id==page.mid(4) && item.kind=="embedded"){
            if(m_dryRun){setStatus("Preview: open "+item.label+" outside Island");return true;}
            return launchDesktop(item);
        }
        setStatus("This application shortcut is no longer available.",true);return false;
    }
    if(page=="music"){
        if(m_dryRun){setStatus("Preview: open the selected music player outside Island");return true;}
        if(m_media.selected()=="local"){
            const auto file=m_media.localFile();if(file.isEmpty()){setStatus("Choose a local track first.",true);return false;}
            const bool ok=QDesktopServices::openUrl(QUrl::fromLocalFile(file));if(ok && m_media.track().value("playing").toBool())m_media.command("PlayPause");return ok;
        }
        if(m_media.selected().isEmpty()){setStatus("Choose a music player first.",true);return false;}m_media.raisePlayer();return true;
    }
    const auto plan=outsidePlan(page);const auto program=plan.value("program").toString();
    if(plan.isEmpty() || program.isEmpty()){setStatus("Install the desktop app, or choose the assistant project and model before opening it outside.",true);return false;}
    if(m_dryRun){setStatus("Preview: open "+page+" outside Island");return true;}
    QProcess process;auto environment=QProcessEnvironment::systemEnvironment();
    if(!plan.value("ownRuntime").toBool())for(const auto *key:{"QT_PLUGIN_PATH","QT_QPA_PLATFORM_PLUGIN_PATH","QML_IMPORT_PATH","QML2_IMPORT_PATH","LD_LIBRARY_PATH","QTWEBENGINEPROCESS_PATH","QTWEBENGINE_RESOURCES_PATH","QTWEBENGINE_LOCALES_PATH","QT_WAYLAND_DISABLE_WINDOWDECORATION","QT_WAYLAND_SHELL_INTEGRATION"})environment.remove(key);
    process.setProcessEnvironment(environment);process.setProgram(program);process.setArguments(plan.value("arguments").toStringList());process.setWorkingDirectory(plan.value("directory").toString());
    const bool ok=process.startDetached();setStatus(ok?"Opened "+page+" outside Island":"Could not start the separate application.",!ok);return ok;
}
