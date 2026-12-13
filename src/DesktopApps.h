#pragma once
#include <QStringList>
#include <QVariantMap>
#include <optional>

namespace DesktopApps {
struct Application {
    QString id, name, description, iconName, iconSource, path;
    QVariantMap toVariant() const;
};
struct EmbeddedCommand {
    QString program, directory, error;
    QStringList arguments;
};
EmbeddedCommand embeddedCommand(const Application &app);
struct ScanResult { QList<Application> applications; bool limited = false; };
struct LaunchResult { bool ok = false; QString error; };
bool validId(const QString &id);
QStringList dataLocations();
ScanResult scan(const QStringList &locations);
std::optional<Application> resolve(const QString &id, const QStringList &locations);
LaunchResult launch(const QString &id, const QStringList &locations);
}
