#pragma once
#include <QString>
bool managePanelWidget(int panelId, bool remove, QString &output, QString &error, bool fullPanel = false);
bool checkLegacyPanelSessions(int targetPanel, int previousPanel, const QString &config, QString &error);
