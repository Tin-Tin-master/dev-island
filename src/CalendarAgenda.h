#pragma once

#include <QDate>
#include <QObject>
#include <QVariantList>

class QProcess;

class CalendarAgenda : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool supported READ supported CONSTANT)
    Q_PROPERTY(bool loading READ loading NOTIFY changed)
    Q_PROPERTY(QVariantList entries READ entries NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY changed)
public:
    using QObject::QObject;
    ~CalendarAgenda() override;
    bool supported() const;
    bool loading() const { return m_process != nullptr; }
    QVariantList entries() const { return m_entries; }
    QString status() const { return m_status; }
    Q_INVOKABLE void load(const QString &path, const QDate &day);
    Q_INVOKABLE bool join(int index);
signals:
    void changed();
private:
    void start();
    QProcess *m_process = nullptr;
    quint64 m_generation = 0;
    QString m_path, m_status;
    QDate m_day;
    QVariantList m_entries;
};
