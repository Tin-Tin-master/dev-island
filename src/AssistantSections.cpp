#include "AssistantSections.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>

namespace {
QVariantMap providerInfo(const QString &id){for(const auto &v:AssistantSections::providers()){auto p=v.toMap();if(p["id"]==id)return p;}return {};}
bool read(const QString &path,QByteArray &bytes,QVariantList &sections){
    if(!QFileInfo::exists(path) && !QFileInfo(path).isSymLink()){bytes.clear();sections.clear();return true;}
    QFile f(path);if(QFileInfo(path).isSymLink() || !f.open(QIODevice::ReadOnly) || f.size()>65536)return false;
    bytes=f.readAll();QJsonParseError e;const auto d=QJsonDocument::fromJson(bytes,&e);const auto root=d.object();
    if(e.error!=QJsonParseError::NoError || root.size()!=2 || (root["schemaVersion"]!=1 && root["schemaVersion"]!=2 && root["schemaVersion"]!=3) || !root["sections"].isArray())return false;
    const auto items=root["sections"].toArray();if(items.size()>8)return false;QSet<QString> seen;
    for(const auto &v:items){const auto o=v.toObject();const auto provider=o["provider"].toString(),id=o["id"].toString(),title=o["title"].toString();
        if(o.size()!=(root["schemaVersion"]==1?4:5) || providerInfo(provider).isEmpty() || id!="assistant-"+provider || !AssistantSections::validId(id) || seen.contains(id) || title.trimmed().isEmpty() || title.size()>40 || title.contains(QRegularExpression("[\\x00-\\x1f\\x7f]")) || !o["directory"].isString())return false;
        auto row=o.toVariantMap();const bool webOnly=providerInfo(provider)["kind"]=="web";
        if(root["schemaVersion"]==1)row["mode"]=webOnly?"web":"terminal";
        const auto mode=row["mode"].toString();if(!QStringList{"web","terminal","auto","chat"}.contains(mode) || (webOnly && mode!="web" && mode!="chat"))return false;
        seen.insert(id);sections.append(row);
    }return true;
}
}
AssistantSections::AssistantSections(QString configPath,bool preview,QObject *parent):QAbstractListModel(parent),m_path(QFileInfo(configPath).fileName()=="items.json"?QFileInfo(configPath).dir().filePath("sections.json"):configPath+".sections.json"),m_preview(preview),m_config(QFileInfo(configPath).absoluteFilePath()){
    m_refresh.setSingleShot(true);m_refresh.setInterval(70);connect(&m_refresh,&QTimer::timeout,this,[this]{reload();});
    connect(&m_watch,&QFileSystemWatcher::fileChanged,this,[this]{m_refresh.start();});connect(&m_watch,&QFileSystemWatcher::directoryChanged,this,[this]{m_refresh.start();});refreshExecutables();reload();
}
QVariantList AssistantSections::providers(){return {
    QVariantMap{{"id","chatgpt"},{"title","ChatGPT"},{"kind","web"},{"description","Native Chat through your signed-in Codex CLI, or the full ChatGPT site"}},
    QVariantMap{{"id","openrouter"},{"title","OpenRouter"},{"kind","web"},{"description","Native API Chat with your own session key, or the full OpenRouter site"}},
    QVariantMap{{"id","codex"},{"title","Codex"},{"kind","terminal"},{"command","codex"},{"description","Codex Web or installed CLI; Auto discovers the local command"}},
    QVariantMap{{"id","claude-code"},{"title","Claude Code"},{"kind","terminal"},{"command","claude"},{"description","Claude Code Web or installed CLI; Auto discovers the local command"}}};}
bool AssistantSections::validId(const QString &id){return QRegularExpression("^assistant-(chatgpt|openrouter|codex|claude-code)$").match(id).hasMatch();}
QHash<int,QByteArray> AssistantSections::roleNames()const{return {{Qt::UserRole,"sectionKey"},{Qt::UserRole+1,"provider"},{Qt::UserRole+2,"sectionTitle"},{Qt::UserRole+3,"projectDirectory"}};}
QVariant AssistantSections::data(const QModelIndex &i,int role)const{if(!i.isValid() || i.row()<0 || i.row()>=m_sections.size())return {};const auto row=m_sections[i.row()].toMap();switch(role){case Qt::UserRole:return row["id"];case Qt::UserRole+1:return row["provider"];case Qt::UserRole+2:return row["title"];case Qt::UserRole+3:return row["directory"];default:return {};}}
int AssistantSections::sectionIndex(const QString &id)const{for(int i=0;i<m_sections.size();++i)if(m_sections[i].toMap()["id"]==id)return i;return -1;}
bool AssistantSections::contains(const QString &id)const{return sectionIndex(id)>=0;}
bool AssistantSections::supportsTerminal(const QString &id)const{const int i=sectionIndex(id);return i>=0 && providerInfo(m_sections[i].toMap()["provider"].toString()).contains("command");}
QString AssistantSections::modeFor(QString id)const{const int i=sectionIndex(id);return i<0?QString():m_sections[i].toMap()["mode"].toString();}
QString AssistantSections::executableFor(QString id)const{const int i=sectionIndex(id);return i<0?QString():m_detected.value(id=="assistant-chatgpt"?QString("codex"):m_sections[i].toMap()["provider"].toString());}
QString AssistantSections::resolvedMode(QString id)const{
    if(!contains(id))return {};const auto mode=modeFor(id);if(mode!="auto")return mode;
    if(m_terminals.value(id) && m_terminals.value(id)->running())return "terminal";
    return executableFor(id).isEmpty()?"web":"terminal";
}
bool AssistantSections::isWeb(const QString &id)const{return resolvedMode(id)=="web";}
void AssistantSections::refreshExecutables(){
    auto paths=m_searchPaths;
    if(!m_customSearch){const auto home=QDir::homePath();paths=qEnvironmentVariable("PATH").split(QDir::listSeparator(),Qt::SkipEmptyParts);
        paths<<home+"/.local/bin"<<home+"/.nix-profile/bin"<<home+"/.local/state/nix/profiles/profile/bin"<<"/etc/profiles/per-user/"+qEnvironmentVariable("USER")+"/bin"<<"/run/current-system/sw/bin"<<home+"/.npm-global/bin"<<"/usr/local/bin"<<"/usr/bin";}
    QHash<QString,QString> found;for(const auto &v:providers()){const auto info=v.toMap();if(info.contains("command"))found.insert(info["id"].toString(),QStandardPaths::findExecutable(info["command"].toString(),paths));}
    if(found==m_detected)return;m_detected=std::move(found);for(auto it=m_chats.begin();it!=m_chats.end();++it)if(it.value()&&contains(it.key()))it.value()->configure(executableFor(it.key()),m_sections[sectionIndex(it.key())].toMap()["directory"].toString());++m_discoveryRevision;emit discoveryChanged();emit changed();
}
bool AssistantSections::setMode(QString id,QString mode){
    const int i=sectionIndex(id);if(i<0 || !QStringList{"auto","web","terminal","chat"}.contains(mode) || (!supportsTerminal(id) && mode!="web" && mode!="chat"))return false;
    if(mode==modeFor(id))return true;
    if(m_chats.value(id) && m_chats.value(id)->busy()){state("Stop this section’s Chat before changing its presentation.",m_editable);return false;}
    if(m_terminals.value(id) && m_terminals.value(id)->running()){state("Stop this section's terminal before changing its presentation.",m_editable);return false;}
    auto next=m_sections;auto row=next[i].toMap();row["mode"]=mode;next[i]=row;if(!commit(next))return false;
    if(m_webSessions.value(id) && !isWeb(id))m_webSessions.value(id)->stop();return true;
}
void AssistantSections::state(QString message,bool editable){if(message!=m_status || editable!=m_editable){m_status=std::move(message);m_editable=editable;emit stateChanged();}}
void AssistantSections::watch(){
    auto dir=QFileInfo(m_path).absolutePath();while(!QFileInfo(dir).isDir()){auto parent=QFileInfo(dir).absolutePath();if(parent==dir)break;dir=parent;}
    if(m_watch.directories()!=QStringList{dir}){if(!m_watch.directories().isEmpty())m_watch.removePaths(m_watch.directories());m_watch.addPath(dir);}
    if(QFileInfo(m_path).isFile() && !m_watch.files().contains(m_path))m_watch.addPath(m_path);
}
bool AssistantSections::reload(){
    QByteArray bytes;QVariantList sections;const bool ok=read(m_path,bytes,sections);
    if(ok){const bool different=m_sections!=sections;m_snapshot=bytes;state({},true);if(different){
        // Preserve live Web/terminal views when a section is added or moved.
        for(int i=0;i<sections.size();++i){const auto id=sections[i].toMap()["id"].toString();const int from=sectionIndex(id);
            if(from<0){beginInsertRows({},i,i);m_sections.insert(i,sections[i]);endInsertRows();}
            else if(from!=i){beginMoveRows({},from,from,{},from<i?i+1:i);m_sections.move(from,i);endMoveRows();}
            if(m_sections[i]!=sections[i]){m_sections[i]=sections[i];emit dataChanged(QAbstractListModel::index(i),QAbstractListModel::index(i));}
        }
        while(m_sections.size()>sections.size()){const int last=int(m_sections.size())-1;beginRemoveRows({},last,last);m_sections.removeLast();endRemoveRows();}
        for(auto it=m_chats.begin();it!=m_chats.end();++it)if(it.value()&&contains(it.key()))it.value()->configure(executableFor(it.key()),m_sections[sectionIndex(it.key())].toMap()["directory"].toString());
        emit changed();
        for(const auto &id:m_terminals.keys())if(!contains(id)){if(m_terminals[id])m_terminals[id]->deleteLater();m_terminals.remove(id);}
        for(const auto &id:m_chats.keys())if(!contains(id)){if(m_chats[id])m_chats[id]->deleteLater();m_chats.remove(id);}
        for(const auto &id:m_policies.keys())if(!contains(id)){if(m_policies[id])m_policies[id]->deleteLater();m_policies.remove(id);}
        for(const auto &id:m_webSessions.keys())if(id.startsWith("assistant-") && !contains(id)){if(m_webSessions[id])m_webSessions[id]->deleteLater();m_webSessions.remove(id);}
    }}else state("Cannot read sections.json. Its contents were preserved.",false);
    watch();return ok;
}
bool AssistantSections::commit(const QVariantList &sections){
    if(!m_editable)return false;if(!QDir().mkpath(QFileInfo(m_path).absolutePath())){state("Cannot create the sections folder.",true);return false;}
    QLockFile lock(m_path+".lock");if(!lock.tryLock(0)){state("Sections are being edited elsewhere. Retry shortly.",true);return false;}
    QByteArray latest;QVariantList existing;if(!read(m_path,latest,existing)){state("The sections file changed or is invalid. Nothing was overwritten.",false);return false;}
    if(latest!=m_snapshot){reload();state("Sections changed elsewhere. Review them and retry.",true);return false;}
    if(!m_snapshot.isEmpty() && QJsonDocument::fromJson(m_snapshot).object()["schemaVersion"].toInt()<3){
        const auto backup=m_path+".before-v3.bak";if(QFileInfo(backup).isSymLink()){state("The sections backup is a symbolic link.",true);return false;}
        if(!QFileInfo::exists(backup)){QSaveFile f(backup);if(!f.open(QIODevice::WriteOnly) || f.write(m_snapshot)!=m_snapshot.size() || !f.commit()){state("Cannot back up the earlier section format.",true);return false;}}
    }
    const auto data=QJsonDocument(QJsonObject{{"schemaVersion",3},{"sections",QJsonArray::fromVariantList(sections)}}).toJson();
    QSaveFile f(m_path);if(!f.open(QIODevice::WriteOnly) || f.write(data)!=data.size() || !f.commit()){state("Cannot save sections.",true);return false;}
    return reload();
}
bool AssistantSections::add(QString provider,QString title,QString mode){
    const auto info=providerInfo(provider);if(info.isEmpty()){state("Choose a supported service.",m_editable);return false;}
    const auto id="assistant-"+provider;if(contains(id)){state("That service already has a section.",m_editable);return false;}
    title=title.trimmed();if(title.isEmpty())title=info["title"].toString();
    if(title.size()>40 || title.contains(QRegularExpression("[\\x00-\\x1f\\x7f]"))){state("Use a short, single-line section name.",m_editable);return false;}
    if(mode.isEmpty())mode=info["kind"]=="web"?"web":"terminal";
    if(!QStringList{"auto","web","terminal","chat"}.contains(mode) || (info["kind"]=="web" && mode!="web" && mode!="chat"))return false;
    auto next=m_sections;next.append(QVariantMap{{"id",id},{"provider",provider},{"title",title},{"directory",""},{"mode",mode}});return commit(next);
}
bool AssistantSections::remove(QString id){const int i=sectionIndex(id);if(i<0)return false;auto next=m_sections;next.removeAt(i);return commit(next);}
bool AssistantSections::move(QString id,int direction){const int i=sectionIndex(id),j=i+direction;if(i<0 || (direction!=-1 && direction!=1) || j<0 || j>=m_sections.size())return false;auto next=m_sections;next.swapItemsAt(i,j);return commit(next);}
bool AssistantSections::setDirectory(QString id,QString directory){const int i=sectionIndex(id);if(i<0 || id=="assistant-openrouter")return false;
    if((m_chats.value(id)&&m_chats[id]->busy())||(m_terminals.value(id)&&m_terminals[id]->running())){state("Stop this section before changing its project folder.",m_editable);return false;}const auto path=QFileInfo(directory).canonicalFilePath();
    if(!QDir::isAbsolutePath(directory) || !QFileInfo(path).isDir()){state("Choose an existing project folder.",m_editable);return false;}
    auto next=m_sections;auto row=next[i].toMap();row["directory"]=path;next[i]=row;return commit(next);
}
void AssistantSections::setHelperExecutable(QString helper){m_helper=std::move(helper);for(auto t:m_terminals)if(t)t->setHelperExecutable(m_helper);}
QObject *AssistantSections::terminalFor(QString id){if(!contains(id) || isWeb(id))return nullptr;if(!m_terminals.value(id)){auto *t=new TerminalSession(m_preview,this);if(!m_helper.isEmpty())t->setHelperExecutable(m_helper);m_terminals.insert(id,t);}return m_terminals[id];}
QObject *AssistantSections::chatFor(QString id){
    if(!contains(id))return nullptr;
    if(!m_chats.value(id))m_chats.insert(id,new AssistantChat(m_sections[sectionIndex(id)].toMap()["provider"].toString(),m_preview,this));
    m_chats[id]->configure(executableFor(id),m_sections[sectionIndex(id)].toMap()["directory"].toString());return m_chats[id];
}
QObject *AssistantSections::policyFor(QString id){if(!isWeb(id))return nullptr;if(!m_policies.value(id)){auto *p=new ServiceWebPolicy(id=="assistant-codex"?"codex-web":id=="assistant-claude-code"?"claude-code-web":m_sections[sectionIndex(id)].toMap()["provider"].toString(),m_preview,this);connect(p,&ServiceWebPolicy::externalLinkRequested,this,&AssistantSections::externalLinkRequested);m_policies.insert(id,p);}return m_policies[id];}
void AssistantSections::configureRuntime(QString executable,QString role){
    m_runtime=std::move(executable);if(role=="panel" || role=="floating")m_role=std::move(role);
    for(auto s:m_webSessions)if(s){s->setIslandExecutable(m_runtime);s->setRole(m_role);}
}
QObject *AssistantSections::webFor(QString id){
    QString service;
    if(isWeb(id))service=id=="assistant-codex"?"codex-web":id=="assistant-claude-code"?"claude-code-web":m_sections[sectionIndex(id)].toMap()["provider"].toString();
    else if(QStringList{"spotify-web","telegram-web","notion-web","youtube","youtube-music","soundcloud","bandcamp"}.contains(id))service=id;
    if(!NativeAppSession::validWebService(service))return nullptr;
    if(!m_webSessions.value(id)){
        auto *s=new NativeAppSession(m_config,NativeAppSession::webOptions(service,m_preview),this);
        s->setIslandExecutable(m_runtime);s->setRole(m_role);m_webSessions.insert(id,s);
    }return m_webSessions[id];
}
bool AssistantSections::start(QString id){
    refreshExecutables();
    auto *t=qobject_cast<TerminalSession *>(terminalFor(id));if(!t || m_preview){state("Assistant launch is unavailable in preview.",m_editable);return false;}if(t->running())return true;
    const auto row=m_sections[sectionIndex(id)].toMap(),info=providerInfo(row["provider"].toString());const auto program=executableFor(id);
    if(program.isEmpty()){state("Install "+info["title"].toString()+" so its command is available in PATH, then retry.",m_editable);return false;}
    if(row["directory"].toString().isEmpty()){state("Choose a project folder before starting the assistant.",m_editable);return false;}
    QStringList args;
    if(row["provider"]=="codex"){
        auto *chat=qobject_cast<AssistantChat *>(chatFor(id));
        if(chat->busy()){state("Loading Codex models. Start once the catalog is ready.",m_editable);return false;}
        if(chat->model().isEmpty()){chat->connectService();state("Loading Codex models. Select a model, then Start. Your global CLI configuration is unchanged.",m_editable);return false;}
        args<<"--model"<<chat->model();
        if(!chat->reasoningEffort().isEmpty())args<<"--config"<<("model_reasoning_effort=\""+chat->reasoningEffort()+"\"");
    }
    const bool ok=t->startProgram(program,args,row["directory"].toString());state(ok?QString():t->status(),m_editable);return ok;
}

QVariantMap AssistantSections::outsidePlan(const QString &id){
    const int index=sectionIndex(id);if(index<0 || !supportsTerminal(id))return {};
    const auto row=m_sections[index].toMap();const auto program=executableFor(id),directory=row.value("directory").toString();
    if(program.isEmpty() || !QFileInfo(directory).isDir())return {};
    QStringList arguments;
    if(row.value("provider")=="codex"){
        auto *chat=qobject_cast<AssistantChat *>(chatFor(id));if(!chat || chat->model().isEmpty())return {};
        arguments<<"--model"<<chat->model();
        if(!chat->reasoningEffort().isEmpty())arguments<<"--config"<<("model_reasoning_effort=\""+chat->reasoningEffort()+"\"");
    }
    return {{"program",program},{"arguments",arguments},{"directory",directory}};
}
