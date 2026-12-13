#pragma once
#include <QObject>
#include <QTimer>
#include <QVariantList>

class QProcess;

class UtilityStore : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList tasks READ tasks NOTIFY changed)
    Q_PROPERTY(QString note READ note NOTIFY changed)
    Q_PROPERTY(qint64 started READ started NOTIFY changed)
    Q_PROPERTY(qint64 elapsed READ elapsed NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY changed)
public:
    explicit UtilityStore(QString path, QObject *parent = nullptr);
    void setOwner(bool owner);
    QVariantList tasks() const { return m_tasks; }
    QString note() const { return m_note; }
    qint64 started() const { return m_started; }
    qint64 elapsed() const { return m_elapsed; }
    QString status() const { return m_status; }
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void inspectGit(const QString &folder);
    Q_INVOKABLE bool add(QString title, int minutes = 0);
    Q_INVOKABLE bool finish(const QString &id);
    Q_INVOKABLE bool saveNote(const QString &text, const QString &original);
    Q_INVOKABLE bool stopwatch(const QString &operation);
signals:
    void changed();
    void reminder(const QString &title);
    void gitSummary(QString folder, QString summary);
private:
    void checkDue();
    bool failed(QString message);
    QString m_path, m_note, m_status;
    QVariantList m_tasks;
    QTimer m_timer;
    QProcess *m_git = nullptr;
    qint64 m_started = 0, m_elapsed = 0;
    bool m_owner = false;
};
