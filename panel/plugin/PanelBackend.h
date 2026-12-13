#pragma once
#include "Backend.h"

// Both presentation modes use the same validated, locked, atomic writer.
class PanelBackend : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList entries READ entries NOTIFY changed)
    Q_PROPERTY(QStringList groups READ groups NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(bool hasError READ hasError NOTIFY changed)
    Q_PROPERTY(bool canEdit READ canEdit NOTIFY changed)
    Q_PROPERTY(QString configPath READ configPath CONSTANT)
    Q_PROPERTY(QObject *utilities READ utilities CONSTANT)
    Q_PROPERTY(QObject *fileShelf READ fileShelf CONSTANT)
    Q_PROPERTY(QObject *accounts READ accounts CONSTANT)
    Q_PROPERTY(QObject *preferences READ preferences CONSTANT)
    Q_PROPERTY(QObject *sessionControl READ sessionControl CONSTANT)
    Q_PROPERTY(QObject *modeState READ modeState CONSTANT)
    Q_PROPERTY(QObject *media READ media CONSTANT)
    Q_PROPERTY(QObject *artwork READ artwork CONSTANT)
    Q_PROPERTY(QObject *lyrics READ lyrics CONSTANT)
    Q_PROPERTY(QObject *spotify READ spotify CONSTANT)
    Q_PROPERTY(bool webAvailable READ webAvailable CONSTANT)
    Q_PROPERTY(QObject *telegramPolicy READ telegramPolicy CONSTANT)
    Q_PROPERTY(QObject *notionPolicy READ notionPolicy CONSTANT)
    Q_PROPERTY(QObject *nativeTelegram READ nativeTelegram CONSTANT)
    Q_PROPERTY(QObject *nativeNotion READ nativeNotion CONSTANT)
    Q_PROPERTY(QObject *assistants READ assistants CONSTANT)
    Q_PROPERTY(QObject *terminal READ terminal CONSTANT)
    Q_PROPERTY(QObject *jarvis READ jarvis CONSTANT)
    Q_PROPERTY(QVariantList applications READ applications NOTIFY applicationsChanged)
    Q_PROPERTY(bool applicationsLoading READ applicationsLoading NOTIFY applicationsChanged)
    Q_PROPERTY(QString applicationsStatus READ applicationsStatus NOTIFY applicationsChanged)
public:
    explicit PanelBackend(QObject *parent = nullptr);
    QVariantList entries() const { return m_backend.entries(); }
    QStringList groups() const { return m_backend.groups(); }
    QString status() const { return m_backend.status(); }
    bool hasError() const { return m_backend.hasError(); }
    bool canEdit() const { return m_backend.canEdit(); }
    QString configPath() const { return Backend::defaultConfigPath(); }
    QObject *utilities() { return m_backend.utilities(); }
    QObject *fileShelf() { return m_backend.fileShelf(); }
    QObject *accounts() { return m_backend.accounts(); }
    QObject *preferences() { return m_backend.preferences(); }
    QObject *sessionControl() { return m_backend.sessionControl(); }
    QObject *modeState() {return m_backend.modeObject();}
    QObject *media() {return m_backend.mediaObject();}
    QObject *artwork() {return m_backend.artworkObject();}
    QObject *lyrics() {return m_backend.lyricsObject();}
    QObject *spotify() {return m_backend.spotifyObject();}
    bool webAvailable() const {return false;} // WebEngine is initialized only by the standalone host.
    QObject *telegramPolicy() {return m_backend.telegramPolicyObject();}
    QObject *notionPolicy() {return m_backend.notionPolicyObject();}
    QObject *nativeTelegram() {return m_backend.nativeTelegramObject();}
    QObject *nativeNotion() {return m_backend.nativeNotionObject();}
    QObject *assistants(){return m_backend.assistantsObject();}
    QObject *jarvis(){return m_backend.jarvisObject();}
    QObject *terminal() {return m_backend.terminalObject();}
    QVariantList applications() const { return m_backend.applications(); }
    bool applicationsLoading() const { return m_backend.applicationsLoading(); }
    QString applicationsStatus() const { return m_backend.applicationsStatus(); }
    Q_INVOKABLE void refreshApplications() { m_backend.refreshApplications(); }
    Q_INVOKABLE QVariantMap outsidePlan(const QString &page){return m_backend.outsidePlan(page);}
    Q_INVOKABLE QObject *embeddedAppFor(const QString &id){return m_backend.embeddedAppFor(id);}
    Q_INVOKABLE bool openSectionOutside(const QString &page){return m_backend.openSectionOutside(page);}
    Q_INVOKABLE void acknowledgeJarvisPage(const QString &id,const QString &page,bool selected,bool accountView=false){m_backend.acknowledgeJarvisPage(id,page,selected,accountView);}
    Q_INVOKABLE QUrl localFileUrl(const QString &path)const{return m_backend.localFileUrl(path);}
    Q_INVOKABLE bool reload() { return m_backend.reload(); }
    Q_INVOKABLE bool activate(const QString &id, bool dryRun = false) { return m_backend.activate(id, dryRun); }
    Q_INVOKABLE bool activateProject(const QString &id, const QString &action, bool dryRun = false) { return m_backend.activateProject(id, action, dryRun); }
    Q_INVOKABLE bool prepareProjectTerminal(const QString &id) {return m_backend.prepareProjectTerminal(id);}
    Q_INVOKABLE QString folderPath(const QUrl &url) const { return m_backend.folderPath(url); }
    Q_INVOKABLE bool saveItem(const QVariantMap &draft, const QVariantMap &original = {}) { return m_backend.saveItem(draft, original); }
    Q_INVOKABLE bool removeItem(const QString &id, const QVariantMap &original = {}) { return m_backend.removeItem(id, original); }
    Q_INVOKABLE bool moveItem(const QString &id, int direction) { return m_backend.moveItem(id, direction); }
    Q_INVOKABLE bool moveItemInGroup(const QString &id, int direction, const QString &expectedGroup) { return m_backend.moveItemInGroup(id, direction, expectedGroup); }
    Q_INVOKABLE bool renameGroup(const QString &name, const QString &replacement, const QStringList &expectedMembers) { return m_backend.renameGroup(name, replacement, expectedMembers); }
    Q_INVOKABLE bool removeGroup(const QString &name, const QStringList &expectedMembers) { return m_backend.removeGroup(name, expectedMembers); }
    Q_INVOKABLE bool supportsPanelWindow(QObject *window) const;
    Q_INVOKABLE bool activatePanel(int panelId) {
        if (!m_backend.sessionManager()->activatePanel(panelId)) return false;
        return m_backend.modeState()->reload();
    }
signals:
    void changed();
    void applicationsChanged();
    void activationFailed();
    void embeddedAppRequested(QString id);
    void jarvisPageRequested(QString requestId,QString page);
private:
    Backend m_backend;
};
