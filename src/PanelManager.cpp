#include "PanelManager.h"
#include "PanelInspector.h"
#include <QDateTime>
#include <QDBusConnectionInterface>
#include <QDBusReply>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSaveFile>
#include <QStandardPaths>

static bool saveFile(const QString &path, const QByteArray &data)
{
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size() && file.commit();
}

bool checkLegacyPanelSessions(int targetPanel, int previousPanel, const QString &config, QString &error)
{
    QString snapshot;
    if (!inspectPanels(snapshot, error)) return false;
    bool legacy = false, installedApps = false;
    const auto panels = QJsonDocument::fromJson(snapshot.toUtf8()).object().value("panels").toArray();
    for (const auto &entry : panels) {
        const auto panel = entry.toObject();
        const auto id = panel.value("id").toInt(-1);
        if (id != targetPanel && id != previousPanel) continue;
        for (const auto &widget : panel.value("widgets").toArray()) {
            const auto type = widget.toObject().value("type").toString();
            if (type == "com.tigran.devisland.fullpanel.v0310") installedApps = true;
            if (installedApps || type == "com.tigran.devisland.fullpanel.v0301") legacy = true;
        }
    }
    if (!legacy) return true;
    auto *bus = QDBusConnection::sessionBus().interface();
    if (!bus) { error = "Cannot identify the running Plasma session."; return false; }
    const QDBusReply<uint> owner = bus->servicePid("org.kde.plasmashell");
    if (!owner.isValid()) { error = owner.error().message(); return false; }
    const auto data = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/dev-island";
    const auto clients = legacyPanelClients(config, data, owner.value(), installedApps);
    if (clients.isEmpty()) return true;
    error = QStringLiteral("Save your work in %1. In each listed Island page use the options menu (⋯) "
                           "and stop its session. If a separate sign-in window is open, finish or close "
                           "it first, then stop the resumed Island session. Retry the panel operation.")
                .arg(clients.join(", "));
    return false;
}

bool managePanelWidget(int panelId, bool remove, QString &output, QString &error, bool fullPanel)
{
    const QString pluginId = fullPanel ? QStringLiteral(ISLAND_FULL_PANEL_PLUGIN_ID) : "com.tigran.devisland";
    const QString packageVersion = fullPanel ? "1.0.0" : "0.2.0";
    QString before;
    if (!inspectPanels(before, error)) return false;
    const auto snapshot = QJsonDocument::fromJson(before.toUtf8()).object();
    QJsonObject target;
    for (const auto &value : snapshot.value("panels").toArray()) {
        if (value.toObject().value("id").toInt(-1) == panelId) target = value.toObject();
    }
    if (target.isEmpty() || target.value("type") != "org.kde.panel" || target.value("location") != "top") {
        error = "Expected an existing native top panel. Run --inspect-panels to check its ID."; return false;
    }
    int currentCount = 0, fullCount = 0;
    for (const auto &value : target.value("widgets").toArray()) {
        const auto type = value.toObject().value("type").toString();
        if (type == pluginId) ++currentCount;
        if (type == "com.tigran.devisland.fullpanel.v0350" || type == "com.tigran.devisland.fullpanel.v0340" || type == "com.tigran.devisland.fullpanel.v0331" || type == "com.tigran.devisland.fullpanel.v0330" || type == "com.tigran.devisland.fullpanel.v0322" || type == "com.tigran.devisland.fullpanel.v0321" || type == "com.tigran.devisland.fullpanel.v0320" || type == "com.tigran.devisland.fullpanel.v0311" || type == "com.tigran.devisland.fullpanel.v0310" || type == "com.tigran.devisland.fullpanel.v0301" || type == "com.tigran.devisland.fullpanel.v0300" || type == "com.tigran.devisland.fullpanel.v02910" || type == "com.tigran.devisland.fullpanel.v0299" || type == "com.tigran.devisland.fullpanel.v0298" || type == "com.tigran.devisland.fullpanel.v0297" || type == "com.tigran.devisland.fullpanel.v0296" || type == "com.tigran.devisland.fullpanel.v0295" || type == "com.tigran.devisland.fullpanel.v0294" || type == "com.tigran.devisland.fullpanel.v0293" || type == "com.tigran.devisland.fullpanel.v0292" || type == "com.tigran.devisland.fullpanel.v0291" || type == "com.tigran.devisland.fullpanel.v0290" || type == "com.tigran.devisland.fullpanel.v0285" || type == "com.tigran.devisland.fullpanel.v0284" || type == "com.tigran.devisland.fullpanel.v0283" || type == "com.tigran.devisland.fullpanel.v0282" || type == "com.tigran.devisland.fullpanel.v0281" || type == "com.tigran.devisland.fullpanel.v0280" || type == pluginId || type == "com.tigran.devisland.fullpanel" || type == "com.tigran.devisland.fullpanel.v032" || type == "com.tigran.devisland.fullpanel.v033" || type == "com.tigran.devisland.fullpanel.v040" || type == "com.tigran.devisland.fullpanel.v050" || type == "com.tigran.devisland.fullpanel.v051" || type == "com.tigran.devisland.fullpanel.v060" || type == "com.tigran.devisland.fullpanel.v070" || type == "com.tigran.devisland.fullpanel.v080" || type == "com.tigran.devisland.fullpanel.v090" || type == "com.tigran.devisland.fullpanel.v0100" || type == "com.tigran.devisland.fullpanel.v0110" || type == "com.tigran.devisland.fullpanel.v0120" || type == "com.tigran.devisland.fullpanel.v0130" || type == "com.tigran.devisland.fullpanel.v0140" || type == "com.tigran.devisland.fullpanel.v0150" || type == "com.tigran.devisland.fullpanel.v0151" || type == "com.tigran.devisland.fullpanel.v0160" || type == "com.tigran.devisland.fullpanel.v0161" || type == "com.tigran.devisland.fullpanel.v0162" || type == "com.tigran.devisland.fullpanel.v0163" || type == "com.tigran.devisland.fullpanel.v0170") ++fullCount;
    }
    if (currentCount > 1 || (fullPanel && fullCount > 1)) {
        error = "Multiple Dev Island widgets found. Remove the extra one in Plasma Edit Mode."; return false;
    }
    const int count = fullPanel && remove ? fullCount : currentCount;
    if ((!remove && !fullPanel && count == 1) || (remove && count == 0)) {
        output = remove ? "Dev Island is already absent from this panel." : "Dev Island is already present in this panel.";
        return true;
    }

    // Save before changing anything in Plasma. Backups stay on this machine.
    const auto configDir = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
    const auto backupDir = configDir + "/dev-island/panel-backups/"
        + QDateTime::currentDateTimeUtc().toString("yyyyMMdd-HHmmss-zzz");
    if (!QDir().mkpath(backupDir) || !saveFile(backupDir + "/panels.json", before.toUtf8())) {
        error = "Cannot write the panel backup; no panel changes were made."; return false;
    }
    for (const auto *name : {"plasma-org.kde.plasma.desktop-appletsrc", "plasmashellrc"}) {
        const auto path = configDir + '/' + QLatin1String(name);
        if (QFileInfo::exists(path) && !QFile::copy(path, backupDir + '/' + QLatin1String(name))) {
            error = "Cannot copy the Plasma configuration; no panel changes were made."; return false;
        }
    }
    if (!remove) {
        const QString package = fullPanel ? QStringLiteral(ISLAND_FULL_PANEL_PACKAGE_DIR)
                                          : QStringLiteral(ISLAND_PANEL_PACKAGE_DIR);
        if (!QFileInfo::exists(package + "/metadata.json")) {
            error = "The native panel package is unavailable in this build. Use nix run ."; return false;
        }
        const auto tool = QStandardPaths::findExecutable("kpackagetool6");
        if (tool.isEmpty()) { error = "kpackagetool6 is unavailable. Use the project's Nix app."; return false; }
        // A library copied to ~/.local/share is not a Nix GC root. Keep its
        // entire runtime closure alive after the temporary `nix run` ends.
        const QString prefix = QStringLiteral(ISLAND_INSTALL_PREFIX);
        if (prefix.startsWith("/nix/store/")) {
            const auto runtimeDir = configDir + "/dev-island/panel-runtimes";
            const auto root = runtimeDir + '/' + QFileInfo(prefix).fileName();
            if (QFileInfo(root).canonicalFilePath() != QFileInfo(prefix).canonicalFilePath()) {
                const auto nixStore = QStandardPaths::findExecutable("nix-store");
                if (nixStore.isEmpty() || !QDir().mkpath(runtimeDir)) {
                    error = "Cannot create the Nix runtime root for the panel plugin."; return false;
                }
                QProcess keepRuntime;
                keepRuntime.start(nixStore, {"--add-root", root, "--indirect", "--realise", prefix});
                if (!keepRuntime.waitForStarted(5000) || !keepRuntime.waitForFinished(30000)
                    || keepRuntime.exitStatus() != QProcess::NormalExit || keepRuntime.exitCode() != 0) {
                    keepRuntime.kill(); keepRuntime.waitForFinished(1000);
                    error = "Cannot preserve the native plugin's Nix dependencies: "
                        + QString::fromUtf8(keepRuntime.readAllStandardError()); return false;
                }
            }
        }
        const auto installed = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
            + "/plasma/plasmoids/" + pluginId;
        if (QFileInfo::exists(installed)) {
            // Never replace a native library already loaded into plasmashell.
            QFile metadata(installed + "/metadata.json");
            if (!metadata.open(QIODevice::ReadOnly)
                || QJsonDocument::fromJson(metadata.readAll()).object().value("KPlugin").toObject()
                    .value("Version").toString() != packageVersion) {
                error = "An incompatible Dev Island package exists. Remove it in Plasma before installing this version.";
                return false;
            }
        } else {
            QProcess installer;
            installer.start(tool, {"--type", "Plasma/Applet", "--install", package});
            if (!installer.waitForStarted(5000) || !installer.waitForFinished(30000)
                || installer.exitStatus() != QProcess::NormalExit || installer.exitCode() != 0) {
                installer.kill(); installer.waitForFinished(1000);
                error = "Plasma package installation failed: " + QString::fromUtf8(installer.readAllStandardError());
                return false;
            }
        }
    }
    QFile script(":/qt/qml/DevIsland/scripts/manage-panel-widget.js");
    if (!script.open(QIODevice::ReadOnly)) { error = "Embedded panel script is missing."; return false; }
    const QString prelude = "var islandPanelId = " + QString::number(panelId)
        + "; var islandRemove = " + (remove ? "true" : "false")
        + "; var islandFullPanel = " + (fullPanel ? "true" : "false")
        + "; var islandFullPanelPluginId = \"" + QStringLiteral(ISLAND_FULL_PANEL_PLUGIN_ID) + "\""
        + "; var islandExpected = " + QString::fromUtf8(QJsonDocument(target.value("widgets").toArray()).toJson(QJsonDocument::Compact)) + ";\n";
    QString response;
    if (!evaluatePlasmaScript(prelude + QString::fromUtf8(script.readAll()), response, error)) {
        error += "\nBackup: " + backupDir; return false;
    }
    output = response + "\nBackup: " + backupDir;
    if (fullPanel && !remove)
        output += "\nHover or click Dev Island to expand the whole native panel."
                  "\nRollback: dev-island --disable-panel-mode " + QString::number(panelId);
    return true;
}
