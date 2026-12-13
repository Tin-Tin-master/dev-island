#pragma once
#include <QAbstractListModel>
#include <QStringList>

// An in-scene, read-only directory chooser. Enumeration runs outside the GUI
// thread; stale replies cannot replace a newer navigation request.
class FolderBrowser: public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(QString directory READ directory NOTIFY changed)
    Q_PROPERTY(QString parentDirectory READ parentDirectory NOTIFY changed)
    Q_PROPERTY(QString homeDirectory READ homeDirectory CONSTANT)
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(bool canChoose READ canChoose NOTIFY changed)
    Q_PROPERTY(bool includeFiles MEMBER m_includeFiles NOTIFY changed)
    Q_PROPERTY(QStringList nameFilters MEMBER m_filters NOTIFY changed)
    Q_PROPERTY(bool showHidden READ showHidden WRITE setShowHidden NOTIFY changed)
public:
    explicit FolderBrowser(QObject *parent=nullptr):QAbstractListModel(parent){}
    int rowCount(const QModelIndex &parent={})const override{return parent.isValid()?0:m_entries.size();}
    QVariant data(const QModelIndex &,int)const override;
    QHash<int,QByteArray> roleNames()const override{return {{Qt::UserRole,"folderName"},{Qt::UserRole+1,"folderPath"},{Qt::UserRole+2,"isDirectory"}};}
    QString directory()const{return m_directory;}
    QString parentDirectory()const;
    QString homeDirectory()const;
    QString status()const{return m_status;}
    bool busy()const{return m_busy;}
    bool canChoose()const{return !m_directory.isEmpty() && !m_busy;}
    bool showHidden()const{return m_hidden;}
    void setShowHidden(bool);
    Q_INVOKABLE void navigate(QString directory);
    Q_INVOKABLE QString chosenDirectory();
    Q_INVOKABLE QString chosenFile(QString path);
signals:
    void changed();
private:
    struct Entry {QString name,path;bool directory=true;};
    QList<Entry> m_entries;
    QString m_directory,m_requested,m_status;
    quint64 m_generation=0;
    bool m_busy=false,m_hidden=false,m_includeFiles=false;
    QStringList m_filters;
};
