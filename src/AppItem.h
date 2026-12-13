#pragma once
#include <QJsonObject>
#include <QStringList>

struct ProjectSettings {
    QString ide = "clion";
    QString terminal = "konsole";
    QString repositoryUrl;
    QString notesUrl;
    QJsonObject toJson() const;
    static bool fromJson(const QJsonObject &json, ProjectSettings &out, QString &error);
    bool validate(QString &error) const;
};

struct AppItem {
    QString id;
    QString label;
    QString kind;
    QString target;
    QStringList arguments;
    QString group = "General";
    ProjectSettings project{};
    QJsonObject toJson() const;
    static bool fromJson(const QJsonObject &json, AppItem &out, QString &error);
    static bool validate(const AppItem &item, QString &error);
    static bool validateGroup(const QString &name, QString &error);
};
