#include "CalendarAgenda.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QTimer>
#include <QUrl>

bool CalendarAgenda::supported() const
{
    return ISLAND_WITH_KCALENDAR;
}

CalendarAgenda::~CalendarAgenda()
{
    if (m_process) {
        m_process->disconnect(this);
        m_process->kill();
        m_process->waitForFinished(300);
    }
}

void CalendarAgenda::load(const QString &path, const QDate &day)
{
    m_path = path;
    m_day = day;
    ++m_generation;
    m_entries.clear();
    m_status.clear();
    if (!m_process) start();
    else if (m_process->state() == QProcess::Running) m_process->kill();
    emit changed();
}

void CalendarAgenda::start()
{
#if ISLAND_WITH_KCALENDAR
    if (m_path.isEmpty() || !m_day.isValid()) return;
    const auto local = QCoreApplication::applicationDirPath() + "/dev-island-calendar";
    const auto helper = QFileInfo(ISLAND_CALENDAR_EXECUTABLE).isExecutable() ? QStringLiteral(ISLAND_CALENDAR_EXECUTABLE) : local;
    const auto generation = m_generation;
    auto *process = new QProcess(this);
    m_process = process;
    process->setStandardErrorFile(QProcess::nullDevice());
    const auto request = QJsonDocument(QJsonObject{{"path", m_path}, {"day", m_day.toString(Qt::ISODate)}}).toJson(QJsonDocument::Compact);
    connect(process, &QProcess::started, this, [process, request] {
        process->write(request);
        process->closeWriteChannel();
    });
    auto finish = [this, process, generation](bool success) {
        if (m_process != process) return;
        m_process = nullptr;
        const auto bytes = process->readAllStandardOutput();
        process->deleteLater();
        if (generation != m_generation) {
            start();
        } else {
            const auto response = QJsonDocument::fromJson(bytes).object();
            if (!success || !response.value("entries").isArray()) {
                m_status = tr("The calendar could not be read within the available limits.");
            } else {
                for (const auto &entry : response.value("entries").toArray()) {
                    auto row = entry.toObject().toVariantMap();
                    row["starts"] = QDateTime::fromString(row["starts"].toString(), Qt::ISODateWithMs).toLocalTime();
                    row["day"] = QDate::fromString(row["day"].toString(), Qt::ISODate);
                    m_entries.append(row);
                }
                m_status = response.value("status").toString();
            }
        }
        emit changed();
    };
    connect(process, &QProcess::finished, this, [finish](int code, QProcess::ExitStatus status) {finish(code == 0 && status == QProcess::NormalExit);});
    connect(process, &QProcess::errorOccurred, this, [finish](QProcess::ProcessError error) {if (error == QProcess::FailedToStart) finish(false);});
    QTimer::singleShot(6000, process, [process] {if (process->state() != QProcess::NotRunning) process->kill();});
    process->start(helper, {});
#else
    m_status = tr("KDE CalendarCore is unavailable in this build.");
#endif
}

bool CalendarAgenda::join(int index)
{
    if (index < 0 || index >= m_entries.size()) return false;
    const auto url = m_entries.at(index).toMap().value("meeting").toUrl();
    if (!url.isValid() || (url.scheme() != "https" && url.scheme() != "http") || url.host().isEmpty() || !url.userInfo().isEmpty()) return false;
    if (QDesktopServices::openUrl(url)) return true;
    m_status = tr("Could not open the meeting in your browser.");
    emit changed();
    return false;
}
