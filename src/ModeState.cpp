#include "ModeState.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUuid>

QString ModeState::defaultPath() { return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + "/dev-island/mode.json"; }
ModeState::ModeState(QString path, QObject *parent) : QObject(parent), m_path(std::move(path)) {
    connect(&m_watcher,&QFileSystemWatcher::fileChanged,this,[this] { reload(); });
    connect(&m_watcher,&QFileSystemWatcher::directoryChanged,this,[this] { reload(); }); reload();
}
int ModeState::readLastPanel() const {
    QFile file(m_path+".last-panel.json");
    if(QFileInfo(file.fileName()).isSymLink() || !file.open(QIODevice::ReadOnly) || file.size()>4096)return 0;
    QJsonParseError error;const auto doc=QJsonDocument::fromJson(file.readAll(),&error);const auto object=doc.object();
    const auto value=object.value("panelId");const int id=value.toInt(-1);
    return error.error==QJsonParseError::NoError && doc.isObject() && object.size()==2 && object.value("schemaVersion")==QJsonValue(1)
        && id>0 && value==QJsonValue(id)?id:0;
}
void ModeState::rememberPanel(int id) {
    if(id<=0)return;
    const auto path=m_path+".last-panel.json";const QFileInfo info(path);
    // The mode lock is held by select(). Corrupt or foreign history is preserved.
    if(info.isSymLink() || (info.exists() && readLastPanel()==0))return;
    const auto data=QJsonDocument(QJsonObject{{"schemaVersion",1},{"panelId",id}}).toJson();
    QSaveFile file(path);if(file.open(QIODevice::WriteOnly) && file.write(data)==data.size())file.commit();
}
bool ModeState::read(QString &mode,int &id,QString &revision,QString &error) const {
    QFile f(m_path);
    if (!QFileInfo::exists(m_path) && !QFileInfo(m_path).isSymLink()) { mode="floating"; id=0; revision.clear(); return true; }
    if (!f.open(QIODevice::ReadOnly) || f.size()>4096) { error="Cannot read the saved mode. File preserved."; return false; }
    QJsonParseError parse; const auto doc=QJsonDocument::fromJson(f.readAll(),&parse); const auto o=doc.object();
    mode=o["mode"].toString(); id=o["panelId"].toInt(-1); revision=o["revision"].toString();
    if (parse.error!=QJsonParseError::NoError || !doc.isObject() || o.size()!=4 || o["schemaVersion"]!=QJsonValue(1)
        || (mode!="floating" && mode!="panel") || (mode=="panel" ? id<=0 : id!=0) || QUuid(revision).isNull()) {
        error="Invalid saved mode. Repair mode.json; its contents were preserved."; return false;
    } return true;
}
void ModeState::watch() {
    auto dir=QFileInfo(m_path).absolutePath();
    while (!QFileInfo(dir).isDir()) { auto parent=QFileInfo(dir).absolutePath(); if(parent==dir)break; dir=parent; }
    if(m_watcher.directories()!=QStringList{dir}) { if(!m_watcher.directories().isEmpty())m_watcher.removePaths(m_watcher.directories()); m_watcher.addPath(dir); }
    if(QFileInfo(m_path).isFile() && !m_watcher.files().contains(m_path))m_watcher.addPath(m_path);
}
bool ModeState::reload() {
    QString mode,revision,error; int id=0; const bool ok=read(mode,id,revision,error);
    const int last=ok && mode=="panel"?id:readLastPanel();
    const bool differs=m_canEdit!=ok || last!=m_lastPanelId || (ok && (mode!=m_mode || id!=m_panelId || revision!=m_revision)) || (!ok && error!=m_status);
    m_canEdit=ok;
    m_lastPanelId=last;
    if(ok) { m_mode=mode;m_panelId=id;m_revision=revision; } else m_status=error;
    watch(); if(differs)emit changed(); return ok;
}
bool ModeState::select(const QString &mode,int id,const QString &expected,bool guarded) {
    auto fail=[this](const QString &error) { m_status=error;emit changed();return false; };
    if((mode!="floating" && mode!="panel") || (mode=="panel" ? id<=0 : id!=0))return fail("Invalid mode selection.");
    if(!QDir().mkpath(QFileInfo(m_path).absolutePath()))return fail("Cannot create the mode folder.");
    QLockFile lock(m_path+".lock");if(!lock.tryLock(0))return fail("Mode is changing elsewhere. Try again.");
    QString current,revision,error;int oldId=0;
    if(!read(current,oldId,revision,error))return fail(error);
    if(guarded && revision!=expected)return fail("Mode changed while the panel operation was running. Your newer selection was kept.");
    const auto nonce=QUuid::createUuid().toString(QUuid::WithoutBraces);
    const auto data=QJsonDocument(QJsonObject{{"schemaVersion",1},{"mode",mode},{"panelId",id},{"revision",nonce}}).toJson();
    QSaveFile f(m_path);if(!f.open(QIODevice::WriteOnly) || f.write(data)!=data.size() || !f.commit())return fail("Cannot save mode. The previous mode was kept.");
    if(mode=="panel")rememberPanel(id);else if(current=="panel")rememberPanel(oldId);
    m_lastPanelId=mode=="panel"?id:readLastPanel();
    m_mode=mode;m_panelId=id;m_revision=nonce;m_canEdit=true;m_status.clear();watch();emit changed();return true;
}
