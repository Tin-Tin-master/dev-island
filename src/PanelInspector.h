#pragma once
#include <QStringList>
bool evaluatePlasmaScript(const QString &script, QString &output, QString &error);
bool inspectPanels(QString &output, QString &error);
QStringList legacyPanelClients(const QString &config, const QString &dataRoot, qint64 shellPid, bool installedApps);
