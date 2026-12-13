#include "AccountService.h"
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QStandardPaths>
#include <utility>

static bool supported(const QString &service) {
    return service == "telegram" || service == "notion";
}

static QString accountScript() {
    return QFileInfo(QStringLiteral(ISLAND_JARVIS_SERVICE_SCRIPT)).dir().filePath("account_service.py");
}

bool AccountService::startSetup(const QString &service) {
    if (m_preview || !supported(service) || m_pending.contains(service)) return false;
    const auto terminal = QStandardPaths::findExecutable("konsole");
    if (terminal.isEmpty()) return false;
    auto *process = new QProcess(this);
    m_pending.insert(service, process);
    const auto finished = [this, service, process](bool success) {
        if (m_pending.value(service) != process) return;
        m_pending.remove(service);
        process->deleteLater();
        emit setupFinished(service, success && connected(service));
    };
    connect(process, &QProcess::finished, this, [finished](int code, QProcess::ExitStatus status) {
        finished(status == QProcess::NormalExit && code == 0);
    });
    connect(process, &QProcess::errorOccurred, this, [finished](auto error) {
        if (error == QProcess::FailedToStart) finished(false);
    });
    process->start(terminal, {"--separate", "-e", QStringLiteral(ISLAND_JARVIS_PYTHON),
                               "-B", accountScript(), "--connect", service});
    return true;
}

AccountService::~AccountService() {
    for (auto *worker : std::as_const(m_pending)) {
        disconnect(worker, nullptr, this, nullptr);
        worker->kill();
    }
}

bool AccountService::connected(const QString &service) const {
    const auto data = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    return !m_preview && supported(service) && QFileInfo::exists(data + "/dev-island/accounts/" + service + ".json");
}

bool AccountService::request(const QString &service, const QVariantMap &parameters) {
    if (m_preview || !supported(service) || m_pending.contains(service)) return false;
    auto *worker = new QProcess(this);
    m_pending.insert(service, worker);
    const auto finish = [this, service, worker] {
        if (m_pending.value(service) != worker) return;
        m_pending.remove(service);
        auto result = QJsonDocument::fromJson(worker->readAllStandardOutput()).toVariant().toMap();
        if (result.isEmpty()) result.insert("error", tr("Account service could not complete the request."));
        worker->deleteLater();
        emit completed(service, result);
    };
    connect(worker, &QProcess::finished, this, finish);
    connect(worker, &QProcess::errorOccurred, this, [finish](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) finish();
    });
    worker->start(QStringLiteral(ISLAND_JARVIS_PYTHON), {"-B", accountScript()});
    auto payload = parameters;
    payload.insert("service", service);
    worker->write(QJsonDocument::fromVariant(payload).toJson(QJsonDocument::Compact));
    worker->closeWriteChannel();
    return true;
}
