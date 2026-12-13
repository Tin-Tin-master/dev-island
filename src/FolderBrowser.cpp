#include "FolderBrowser.h"
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QtConcurrentRun>
#include <algorithm>

QVariant FolderBrowser::data(const QModelIndex &i,int role)const{
    if(!i.isValid() || i.row()<0 || i.row()>=m_entries.size())return {};
    const auto &e=m_entries[i.row()];return role==Qt::UserRole?e.name:role==Qt::UserRole+1?QVariant(e.path):role==Qt::UserRole+2?QVariant(e.directory):QVariant();
}
QString FolderBrowser::homeDirectory()const{return QDir::homePath();}
QString FolderBrowser::parentDirectory()const{if(m_directory.isEmpty())return {};QDir d(m_directory);d.cdUp();return d.absolutePath();}
void FolderBrowser::setShowHidden(bool value){if(m_hidden==value)return;m_hidden=value;emit changed();navigate(m_requested.isEmpty()?homeDirectory():m_requested);}
void FolderBrowser::navigate(QString path){
    if(path=="~")path=homeDirectory();else if(path.startsWith("~/"))path=homeDirectory()+path.mid(1);
    const auto generation=++m_generation;m_requested=path;m_busy=true;m_status.clear();emit changed();
    struct Result{QString path,error;QList<Entry> entries;bool limited=false;};
    auto *watcher=new QFutureWatcher<Result>(this);
    connect(watcher,&QFutureWatcher<Result>::finished,this,[this,watcher,generation]{
        const auto result=watcher->result();watcher->deleteLater();if(generation!=m_generation)return;
        m_busy=false;
        if(!result.error.isEmpty()){m_status=result.error;emit changed();return;}
        beginResetModel();m_directory=result.path;m_entries=result.entries;endResetModel();
        m_status=result.limited?"Folder list limited. Enter a full path to navigate directly.":QString();emit changed();
    });
    const bool hidden=m_hidden,includeFiles=m_includeFiles;const auto filters=m_filters;
    watcher->setFuture(QtConcurrent::run([path,hidden,includeFiles,filters]{
        Result result;
        if(!QDir::isAbsolutePath(path)){result.error="Enter an absolute folder path, or ~/…";return result;}
        const QFileInfo info(path);result.path=info.canonicalFilePath();
        if(result.path.isEmpty() || !info.isDir() || !info.isReadable()){result.error="Cannot open that folder. Check the path and access permissions.";return result;}
        auto flags=QDir::Dirs|QDir::NoDotAndDotDot|QDir::Readable;if(hidden)flags|=QDir::Hidden;if(includeFiles)flags|=QDir::Files;
        QDirIterator it(result.path,flags,QDirIterator::NoIteratorFlags);
        while(it.hasNext()){
            it.next();const auto entry=it.fileInfo();if(!entry.isDir() && !filters.isEmpty() && !QDir::match(filters,entry.fileName()))continue;result.entries.append({entry.fileName(),entry.absoluteFilePath(),entry.isDir()});
            if(result.entries.size()>=2000){result.limited=it.hasNext();break;}
        }
        std::sort(result.entries.begin(),result.entries.end(),[](const Entry &a,const Entry &b){return a.directory!=b.directory?a.directory:QString::localeAwareCompare(a.name,b.name)<0;});
        return result;
    }));
}
QString FolderBrowser::chosenDirectory(){
    if(!canChoose())return {};
    const QFileInfo info(m_directory);const auto canonical=info.canonicalFilePath();
    if(canonical.isEmpty() || !info.isDir() || !info.isReadable()){m_status="This folder is no longer available. Choose another folder.";emit changed();return {};}
    return canonical;
}

QString FolderBrowser::chosenFile(QString path){
    if(!m_includeFiles)return {};
    if(path.startsWith("~/"))path=homeDirectory()+path.mid(1);
    const QFileInfo info(path);const auto canonical=info.canonicalFilePath();
    if(!QDir::isAbsolutePath(path) || !info.isFile() || !info.isReadable() || canonical.isEmpty() || (!m_filters.isEmpty() && !QDir::match(m_filters,info.fileName()))){m_status="Choose a readable file of the selected type.";emit changed();return {};}
    return canonical;
}
