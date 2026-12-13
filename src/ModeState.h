#pragma once
#include <QObject>
#include <QFileSystemWatcher>

class ModeState final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString mode READ mode NOTIFY changed)
    Q_PROPERTY(int panelId READ panelId NOTIFY changed)
    Q_PROPERTY(int lastPanelId READ lastPanelId NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(bool canEdit READ canEdit NOTIFY changed)
public:
    explicit ModeState(QString path = defaultPath(), QObject *parent = nullptr);
    static QString defaultPath();
    QString mode() const { return m_mode; }
    int panelId() const { return m_panelId; }
    int lastPanelId() const {return m_lastPanelId;}
    QString revision() const { return m_revision; }
    QString status() const { return m_status; }
    bool canEdit() const { return m_canEdit; }
    bool reload();
    bool select(const QString &mode, int panelId = 0, const QString &expected = {}, bool guarded = false);
signals:
    void changed();
private:
    bool read(QString &mode, int &panelId, QString &revision, QString &error) const;
    void watch();
    int readLastPanel() const;
    void rememberPanel(int panelId);
    QString m_path, m_mode = "floating", m_revision, m_status;
    int m_panelId = 0;
    int m_lastPanelId = 0;
    bool m_canEdit = true;
    QFileSystemWatcher m_watcher;
};
