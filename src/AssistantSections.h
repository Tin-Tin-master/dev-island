#pragma once
#include "TerminalSession.h"
#include "AssistantChat.h"
#include "ServiceWebPolicy.h"
#include "NativeAppSession.h"
#include <QObject>
#include <QVariantList>
#include <QFileSystemWatcher>
#include <QHash>
#include <QPointer>
#include <QTimer>
#include <QStringList>
#include <QAbstractListModel>

// Provider adapters are defined here; users decide which sections to add.
class AssistantSections final:public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(QVariantList sections READ sections NOTIFY changed)
    Q_PROPERTY(QVariantList providers READ providers CONSTANT)
    Q_PROPERTY(QString status READ status NOTIFY stateChanged)
    Q_PROPERTY(bool canEdit READ canEdit NOTIFY stateChanged)
    Q_PROPERTY(QAbstractItemModel *pageModel READ pageModel CONSTANT)
    Q_PROPERTY(quint64 discoveryRevision READ discoveryRevision NOTIFY discoveryChanged)
    Q_PROPERTY(bool embeddedWebAvailable READ embeddedWebAvailable CONSTANT)
public:
    AssistantSections(QString configPath,bool preview,QObject *parent=nullptr);
    QVariantList sections()const{return m_sections;}
    static QVariantList providers();
    QString status()const{return m_status;}
    bool canEdit()const{return m_editable;}
    static bool validId(const QString &id);
    Q_INVOKABLE bool isWeb(const QString &id)const;
    Q_INVOKABLE bool contains(const QString &id)const;
    QAbstractItemModel *pageModel(){return this;}
    int rowCount(const QModelIndex &parent={})const override{return parent.isValid()?0:int(m_sections.size());}
    QVariant data(const QModelIndex &index,int role)const override;
    QHash<int,QByteArray> roleNames()const override;
    Q_INVOKABLE bool add(QString provider,QString title={},QString mode={});
    Q_INVOKABLE bool setMode(QString id,QString mode);
    Q_INVOKABLE QString modeFor(QString id)const;
    Q_INVOKABLE QString resolvedMode(QString id)const;
    Q_INVOKABLE bool supportsTerminal(const QString &id)const;
    Q_INVOKABLE QString executableFor(QString id)const;
    Q_INVOKABLE void refreshExecutables();
    quint64 discoveryRevision()const{return m_discoveryRevision;}
    void setExecutableSearchPaths(QStringList paths){m_searchPaths=std::move(paths);m_customSearch=true;refreshExecutables();}
    Q_INVOKABLE bool remove(QString id);
    Q_INVOKABLE bool move(QString id,int direction);
    Q_INVOKABLE bool setDirectory(QString id,QString directory);
    Q_INVOKABLE bool setFolderUrl(QString id,const QUrl &url){return url.isLocalFile() && setDirectory(std::move(id),url.toLocalFile());}
    Q_INVOKABLE QVariantMap outsidePlan(const QString &id);
    Q_INVOKABLE bool start(QString id);
    Q_INVOKABLE QObject *terminalFor(QString id);
    Q_INVOKABLE QObject *chatFor(QString id);
    Q_INVOKABLE QObject *policyFor(QString id);
    Q_INVOKABLE QObject *webFor(QString id);
    bool embeddedWebAvailable()const{return NativeAppSession::embeddedWebSupported() && !m_preview;}
    void configureRuntime(QString executable,QString role);
    void setHelperExecutable(QString helper);
    bool reload();
signals:
    void changed();
    void discoveryChanged();
    void stateChanged();
    void externalLinkRequested(QUrl url);
private:
    int sectionIndex(const QString &id)const;
    bool commit(const QVariantList &sections);
    void state(QString message,bool editable);
    void watch();
    QString m_path,m_status,m_helper;
    QByteArray m_snapshot;
    QVariantList m_sections;
    bool m_preview=false,m_editable=true;
    QFileSystemWatcher m_watch;
    QTimer m_refresh;
    QHash<QString,QPointer<TerminalSession>> m_terminals;
    QHash<QString,QPointer<AssistantChat>> m_chats;
    QHash<QString,QPointer<ServiceWebPolicy>> m_policies;
    QHash<QString,QPointer<NativeAppSession>> m_webSessions;
    QString m_runtime,m_role="floating",m_config;
    QHash<QString,QString> m_detected;
    QStringList m_searchPaths;
    bool m_customSearch=false;
    quint64 m_discoveryRevision=0;
};
