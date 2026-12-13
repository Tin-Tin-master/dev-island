#include "PanelInspector.h"
#include <QCryptographicHash>
#include <QDir>
#include <QHash>
#include <QJsonArray>
#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusReply>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>

bool inspectPanels(QString &output, QString &error)
{
    QFile script(":/qt/qml/DevIsland/scripts/inspect-panels.js");
    if (!script.open(QIODevice::ReadOnly)) { error = "Embedded inspection script is missing."; return false; }
    return evaluatePlasmaScript(QString::fromUtf8(script.readAll()), output, error);
}

bool evaluatePlasmaScript(const QString &script, QString &output, QString &error)
{
    QDBusInterface shell("org.kde.plasmashell", "/PlasmaShell", "org.kde.PlasmaShell",
                         QDBusConnection::sessionBus());
    shell.setTimeout(5000);
    if (!shell.isValid()) { error = "Plasma is unavailable on the current session D-Bus."; return false; }
    const QDBusReply<QString> reply = shell.call("evaluateScript", script);
    if (!reply.isValid()) { error = reply.error().message(); return false; }
    output = reply.value().trimmed();
    QJsonParseError parse;
    const auto json = QJsonDocument::fromJson(output.toUtf8(), &parse);
    if (parse.error != QJsonParseError::NoError || !json.isObject()) {
        error = "Plasma returned a non-JSON response: " + output; return false;
    }
    if (json.object().contains("error")) { error = json.object().value("error").toString(); return false; }
    return true;
}

// These are the profile keys used by the already installed 0.30.1 and 0.31.0
// binaries. They keep the lock fd open until the child (or account window)
// exits. An idle retained compositor and a stale file have no such lease.
QStringList legacyPanelClients(const QString &config, const QString &dataRoot, qint64 shellPid, bool installedApps)
{
    const QString keyPrefix = QFileInfo(config).absoluteFilePath() + ":panel:";
    QHash<QString, QString> leases;
    const auto add = [&](const QString &collection, const QString &key, const QString &label) {
        const auto hash = QCryptographicHash::hash((keyPrefix + key).toUtf8(), QCryptographicHash::Sha256).toHex().left(16);
        leases.insert(QDir(dataRoot).filePath(collection + '/' + QString::fromLatin1(hash) + "/.island.lock"), label);
    };
    add("embedded-web", "web:youtube", "YouTube");
    add("embedded-web", "web:notion-web", "Notion Web");
    if (installedApps) {
        QFile file(config);
        if (file.open(QIODevice::ReadOnly) && file.size() <= 1024 * 1024) {
            const auto items = QJsonDocument::fromJson(file.readAll()).object().value("items").toArray();
            for (const auto &item : items) {
                const auto app = item.toObject();
                if (app.value("kind").toString() == "embedded")
                    add("installed-apps", "desktop:" + app.value("target").toString(), app.value("label").toString());
            }
        }
    }
    QStringList active;
    const QDir fds(QStringLiteral("/proc/%1/fd").arg(shellPid));
    for (const auto &fd : fds.entryInfoList(QDir::System | QDir::Files | QDir::NoDotAndDotDot)) {
        const auto lease = leases.constFind(fd.symLinkTarget());
        if (lease != leases.cend() && !active.contains(lease.value())) active.append(lease.value());
    }
    return active;
}
