#include "NotionLinkBridge.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QLockFile>
#include <QRegularExpression>
#include <QSaveFile>
#include <QProcess>
#include <QStandardPaths>
#include <QUuid>
#include <sys/stat.h>
#include <signal.h>
#include <unistd.h>

namespace {
const QByteArray managedLine="x-scheme-handler/notion=dev-island-notion-bridge.desktop;";
const QByteArray marker="X-DevIsland-Notion-Bridge=1\n";
bool save(const QString &path,const QByteArray &bytes,bool privateFile=false){
    if(QFileInfo(path).isSymLink())return false;
    QSaveFile f(path);if(!f.open(QIODevice::WriteOnly))return false;
    if(privateFile && !f.setPermissions(QFile::ReadOwner|QFile::WriteOwner))return false;
    return f.write(bytes)==bytes.size() && f.commit();
}
QByteArray read(const QString &path){QFile f(path);if(QFileInfo(path).isSymLink() || !f.open(QIODevice::ReadOnly) || f.size()>262144)return {};return f.readAll();}
QJsonObject state(const NotionBridgePaths &p){return QJsonDocument::fromJson(read(p.root+"/owner.json")).object();}
bool live(const QJsonObject &s){
    const auto pid=s["pid"].toInteger();struct stat info{};const auto path=QByteArray("/proc/")+QByteArray::number(pid);
    return pid>1 && ::stat(path.constData(),&info)==0 && info.st_uid==::getuid() && ::kill(pid,0)==0 && !QUuid(s["token"].toString()).isNull();
}
struct MimeDocument {
    QList<QByteArray> lines;int key=-1,section=-1,end=-1;bool valid=true;
    explicit MimeDocument(QByteArray bytes):lines(bytes.split('\n')) {
        bool in=false;
        for(int i=0;i<lines.size();++i){const auto line=lines[i].trimmed();
            if(line.startsWith('[') && line.endsWith(']')){
                if(in)end=i;
                in=line=="[Default Applications]";
                if(in){if(section>=0)valid=false;section=i;}
            }else if(in && line.left(line.indexOf('=')).trimmed()=="x-scheme-handler/notion"){if(key>=0)valid=false;key=i;}
        }
        if(end<0)end=lines.size();
    }
    QByteArray value()const{return key>=0?lines[key]:QByteArray();}
    QByteArray replace(QByteArray line){
        if(key>=0){if(line.isEmpty())lines.removeAt(key);else lines[key]=line;}
        else if(!line.isEmpty()){
            if(section<0){lines.append("[Default Applications]");lines.append(line);}
            else lines.insert(section+1,line);
        }
        return lines.join('\n');
    }
};
QString quote(QString s){QString out="\"";for(const auto c:s){if(c=='%'){out+="%%";continue;}if(c=='\\' || c=='"' || c=='$' || c=='`')out+='\\';out+=c;}out+='"';out.replace("\\","\\\\");return out;}
bool safeFile(const QString &path){return !QFileInfo(path).isSymLink() && (!QFileInfo::exists(path) || (QFileInfo(path).isFile() && QFileInfo(path).size()<=262144));}
bool privateRoot(const QString &path){return !QFileInfo(path).isSymLink() && QDir().mkpath(path) && QFile::setPermissions(path,QFile::ReadOwner|QFile::WriteOwner|QFile::ExeOwner);}
QByteArray readPublicMime(const QString &path){
    // Declarative MIME defaults may be symlinks into the Nix store. They may
    // be inspected as public configuration but are never opened for writing.
    const QFileInfo info(path);if(!info.isFile() || info.size()>262144)return {};
    QFile f(path);return f.open(QIODevice::ReadOnly)?f.read(262145):QByteArray();
}
struct MimeRestore {QString path;QByteArray original;bool existed=true,external=false;};
bool allowedMimePath(const QString &path,const NotionBridgePaths &p){
    const QFileInfo file(path),primary(p.mimeApps);
    return file.isAbsolute() && file.absolutePath()==primary.absolutePath()
        && QRegularExpression("^(?:[a-z0-9_-]{1,32}-)?mimeapps\\.list$").match(file.fileName()).hasMatch();
}
QList<MimeRestore> restoreEntries(const QJsonObject &s,const NotionBridgePaths &p){
    QList<MimeRestore> entries;
    if(s["schemaVersion"]!=1)return entries;
    if(s["mimeEntries"].isArray()){
        const auto array=s["mimeEntries"].toArray();if(array.size()>32)return {};
        for(const auto &value:array){const auto entry=value.toObject();const auto path=entry["path"].toString();
            if(!allowedMimePath(path,p) || !entry["originalLine"].isString())return {};
            for(const auto &known:entries)if(known.path==path)return {};
            entries.append({path,QByteArray::fromBase64(entry["originalLine"].toString().toLatin1()),entry["existed"].toBool(true),entry["external"].toBool(false)});
        }
    }else if(s.contains("originalLine")){
        const auto path=s["mimeApps"].toString(p.mimeApps);
        if(allowedMimePath(path,p))entries.append({path,QByteArray::fromBase64(s["originalLine"].toString().toLatin1()),true});
    }
    return entries;
}
bool restoreDefaults(const QJsonObject &s,const NotionBridgePaths &p,QString &error){
    const auto entries=restoreEntries(s,p);
    if(entries.isEmpty()){error="The previous handler is unknown; no defaults were changed.";return false;}
    for(const auto &entry:entries){
        if(entry.external)continue; // Explicit permanent/declarative user choice.
        MimeDocument mime(read(entry.path));
        if(!safeFile(entry.path) || !mime.valid){error="Custom MIME defaults were preserved.";return false;}
        if(mime.value()!=managedLine)continue; // A later explicit user choice wins.
        const auto restored=mime.replace(entry.original);
        if(!save(entry.path,restored)){error="Cannot restore the previous handler.";return false;}
        auto meaningful=restored;meaningful.replace("[Default Applications]","");meaningful=meaningful.trimmed();
        if(!entry.existed && meaningful.isEmpty())QFile::remove(entry.path);
    }
    return true;
}
}
NotionBridgePaths NotionBridgePaths::defaults(){
    const auto config=QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
    auto desktop=qEnvironmentVariable("XDG_CURRENT_DESKTOP").section(':',0,0).toLower();
    if(!QRegularExpression("^[a-z0-9_-]{1,32}$").match(desktop).hasMatch())desktop.clear();
    return {config+"/dev-island/notion-links",QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)+"/applications",config+'/'+(desktop.isEmpty()?QString():desktop+'-')+"mimeapps.list"};
}
NotionLinkBridge::NotionLinkBridge(NotionBridgePaths paths,QObject *parent):QObject(parent),m_paths(std::move(paths)),m_token(QUuid::createUuid().toString(QUuid::WithoutBraces)){
    m_poll.setInterval(250);connect(&m_poll,&QTimer::timeout,this,&NotionLinkBridge::poll);
}
NotionLinkBridge::~NotionLinkBridge(){release();for(auto *p:findChildren<QProcess *>())if(p->state()!=QProcess::NotRunning){p->kill();p->waitForFinished(200);}}
bool NotionLinkBridge::validLink(const QUrl &u){return u.isValid() && u.scheme()=="notion" && u.userInfo().isEmpty() && u.port()==-1 && u.toEncoded().size()<=16384 && !u.toEncoded().contains('%'+QByteArray("00")) && !u.toEncoded().contains('%'+QByteArray("0A")) && !u.toEncoded().contains('%'+QByteArray("0D"));}
bool NotionLinkBridge::active()const{const auto s=state(m_paths);return s["token"]==m_token && s["pid"].toInteger()==QCoreApplication::applicationPid();}
bool NotionLinkBridge::activate(const QString &executable,QString &error){
    error.clear();
    if(active()){
        const auto s=state(m_paths);const auto entries=restoreEntries(s,m_paths);bool intact=!entries.isEmpty();
        for(const auto &entry:entries)intact=intact && MimeDocument(entry.external?readPublicMime(entry.path):read(entry.path)).value()==managedLine;
        if(intact){error=s["routingWarning"].toString();m_poll.start();return true;}
    }
    const QFileInfo binary(executable);
    if(!binary.isAbsolute() || !binary.isFile() || !binary.isExecutable() || executable.contains('\n') || executable.contains('\r')){error="Island's Notion link handler executable is unavailable.";return false;}
    if(!privateRoot(m_paths.root) || !QDir().mkpath(m_paths.applications) || !QDir().mkpath(QFileInfo(m_paths.mimeApps).absolutePath())){error="Cannot prepare the Notion return-link handler.";return false;}
    QLockFile lock(m_paths.root+"/edit.lock");if(!lock.tryLock(0)){error="Notion link routing is being updated. Retry shortly.";return false;}
    const auto desktop=m_paths.applications+"/dev-island-notion-bridge.desktop";
    if((!safeFile(m_paths.mimeApps) && MimeDocument(readPublicMime(m_paths.mimeApps)).value()!=managedLine) || !safeFile(desktop) || (QFileInfo::exists(desktop) && !read(desktop).contains(marker))){error="A custom or declarative Notion handler was preserved. To route desktop links to Island, set x-scheme-handler/notion to dev-island-notion-bridge.desktop in that configuration.";return false;}
    const auto previous=state(m_paths);
    const auto previousEntries=restoreEntries(previous,m_paths);
    QStringList targets{m_paths.mimeApps};
    const auto generic=QDir(QFileInfo(m_paths.mimeApps).absolutePath()).filePath("mimeapps.list");
    if(!targets.contains(generic))targets.append(generic);
    // An active owner can have registered another desktop-specific map. Carry
    // that original key through profile switches so it can also be restored.
    for(const auto &entry:previousEntries)if(!targets.contains(entry.path))targets.append(entry.path);
    if(targets.size()>32){error="Too many desktop MIME maps are already registered. Restore the previous Notion handler first.";return false;}
    struct Update {MimeRestore restore;QByteArray before,after;bool existed;};
    QList<Update> updates;QJsonArray records;QString warning;
    for(const auto &path:targets){
        const bool primary=path==m_paths.mimeApps;
        const bool externallyConfigured=!safeFile(path) && MimeDocument(readPublicMime(path)).value()==managedLine;
        if(!safeFile(path) && !externallyConfigured){
            if(primary){error="Declarative MIME defaults were preserved. Set x-scheme-handler/notion to dev-island-notion-bridge.desktop in your desktop configuration.";return false;}
            warning="Notion return links are registered for this desktop. A protected MIME defaults file was preserved; another browser/portal may still use its normal Notion handler.";continue;
        }
        const auto before=externallyConfigured?readPublicMime(path):read(path);MimeDocument mime(before);
        if(!mime.valid){if(primary){error="Ambiguous MIME defaults were preserved.";return false;}warning="Some browser MIME defaults are ambiguous and were preserved.";continue;}
        MimeRestore original{path,mime.value(),QFileInfo::exists(path),externallyConfigured};
        if(mime.value()==managedLine && !externallyConfigured){
            bool found=false;for(const auto &entry:previousEntries)if(entry.path==path){original=entry;found=true;break;}
            if(!found){error="Notion routing needs repair; its original default is unknown.";return false;}
        }
        records.append(QJsonObject{{"path",path},{"originalLine",QString::fromLatin1(original.original.toBase64())},{"existed",original.existed},{"external",original.external}});
        updates.append({original,before,mime.replace(managedLine),QFileInfo::exists(path)});
    }
    const auto entry=QString("[Desktop Entry]\nType=Application\nName=Notion in Dev Island\nExec=%1 --notion-link %u\nTerminal=false\nNoDisplay=true\nMimeType=x-scheme-handler/notion;\nX-DevIsland-Notion-Bridge=1\n").arg(quote(executable)).toUtf8();
    if(!save(desktop,entry)){error="Cannot save the Notion return-link launcher.";return false;}
    const auto primaryOriginal=updates.first().restore.original;
    const QJsonObject next{{"schemaVersion",1},{"token",m_token},{"pid",QCoreApplication::applicationPid()},{"originalLine",QString::fromLatin1(primaryOriginal.toBase64())},{"mimeApps",m_paths.mimeApps},{"mimeEntries",records},{"routingWarning",warning}};
    const auto oldOwner=read(m_paths.root+"/owner.json");
    if(!save(m_paths.root+"/owner.json",QJsonDocument(next).toJson(),true)){error="Cannot activate Notion return-link routing.";return false;}
    QList<Update> written;
    for(const auto &update:updates){
        if(update.restore.external)continue;
        if(!save(update.restore.path,update.after)){
            for(const auto &done:written){if(done.existed)save(done.restore.path,done.before);else QFile::remove(done.restore.path);}
            if(oldOwner.isEmpty())QFile::remove(m_paths.root+"/owner.json");else save(m_paths.root+"/owner.json",oldOwner,true);
            error="Cannot activate Notion return-link routing. Previous MIME defaults were restored.";return false;
        }
        written.append(update);
    }
    // KDE/GIO may cache desktop entry discovery. Refresh without blocking the
    // interface; MIME defaults remain reversible and are never reset wholesale.
    if(m_paths.applications==NotionBridgePaths::defaults().applications)for(const auto *name:{"update-desktop-database","kbuildsycoca6"}){
        const auto tool=QStandardPaths::findExecutable(name);if(tool.isEmpty())continue;
        auto *p=new QProcess(this);connect(p,qOverload<int,QProcess::ExitStatus>(&QProcess::finished),p,&QObject::deleteLater);
        p->setStandardOutputFile(QProcess::nullDevice());p->setStandardErrorFile(QProcess::nullDevice());
        p->start(tool,QString(name)=="kbuildsycoca6"?QStringList{"--noincremental"}:QStringList{m_paths.applications});
        QTimer::singleShot(10000,p,[p]{if(p->state()!=QProcess::NotRunning)p->kill();else p->deleteLater();});
    }
    error=warning;m_poll.start();return true;
}
void NotionLinkBridge::release(){
    m_poll.stop();if(!active())return;QLockFile lock(m_paths.root+"/edit.lock");if(!lock.tryLock(0))return;
    const auto s=state(m_paths);if(s["token"]!=m_token)return;
    QString error;if(!restoreDefaults(s,m_paths,error))return;
    QFile::remove(m_paths.root+"/owner.json");QFile::remove(m_paths.root+'/'+m_token+".json");
}
bool NotionLinkBridge::deliver(const QUrl &url,QString &error,const NotionBridgePaths &paths){
    if(!validLink(url)){error="Invalid Notion return link.";return false;}
    const auto s=state(paths);if(s["schemaVersion"]!=1 || !live(s)){QString recovery;if(!s.isEmpty())restore(recovery,paths);error="No active Island Notion can receive this link. Open its Notion page and retry sign-in.";return false;}
    const auto token=s["token"].toString();const auto path=paths.root+'/'+token+".json";
    const QJsonObject message{{"token",token},{"created",QDateTime::currentMSecsSinceEpoch()},{"url",url.toString(QUrl::FullyEncoded)}};
    if(!save(path,QJsonDocument(message).toJson(),true)){error="Cannot pass the return link to Island.";return false;}return true;
}
bool NotionLinkBridge::restore(QString &error,const NotionBridgePaths &paths){
    if(!QFileInfo::exists(paths.root+"/owner.json"))return true;
    QLockFile lock(paths.root+"/edit.lock");if(!lock.tryLock(0)){error="Notion link routing is busy.";return false;}
    const auto s=state(paths);if(!restoreDefaults(s,paths,error))return false;
    QFile::remove(paths.root+"/owner.json");return true;
}
void NotionLinkBridge::poll(){
    if(!active())return;const auto path=m_paths.root+'/'+m_token+".json";
    if(!QFileInfo::exists(path))return;
    const auto message=QJsonDocument::fromJson(read(path)).object();QFile::remove(path);
    const auto age=QDateTime::currentMSecsSinceEpoch()-message["created"].toInteger();
    const QUrl url(message["url"].toString());
    if(message["token"]==m_token && age>=0 && age<60000 && validLink(url))emit received(url);
}
