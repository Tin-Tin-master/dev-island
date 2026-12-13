#include "AppItem.h"
#include "DesktopApps.h"
#include <QJsonArray>
#include <QUrl>
#include <QDir>

QJsonObject ProjectSettings::toJson() const
{
    return {{"ide", ide}, {"terminal", terminal}, {"repositoryUrl", repositoryUrl}, {"notesUrl", notesUrl}};
}
bool ProjectSettings::fromJson(const QJsonObject &json, ProjectSettings &out, QString &error)
{
    out = {};
    for (const auto *key : {"ide", "terminal", "repositoryUrl", "notesUrl"})
        if (json.contains(QLatin1String(key)) && !json.value(QLatin1String(key)).isString()) {
            error = QString("Project field '%1' must be a string.").arg(QLatin1String(key)); return false;
        }
    if (json.contains("ide")) out.ide = json["ide"].toString().trimmed();
    if (json.contains("terminal")) out.terminal = json["terminal"].toString().trimmed();
    out.repositoryUrl = json["repositoryUrl"].toString().trimmed();
    out.notesUrl = json["notesUrl"].toString().trimmed();
    return out.validate(error);
}
bool ProjectSettings::validate(QString &error) const
{
    if (ide.contains(QChar::Null) || terminal.contains(QChar::Null)) {
        error = "Project executables cannot contain a null character."; return false;
    }
    for (const auto &address : {repositoryUrl, notesUrl}) {
        if (address.isEmpty()) continue;
        const QUrl url(address, QUrl::StrictMode);
        if (address.contains(QChar::Null) || !url.isValid() || url.host().isEmpty() || !url.userInfo().isEmpty()
            || (url.scheme() != "https" && url.scheme() != "http")) {
            error = "Use http:// or https:// project links without embedded credentials."; return false;
        }
    }
    return true;
}

QJsonObject AppItem::toJson() const
{
    QJsonObject result{{"id", id}, {"label", label}, {"kind", kind}, {"target", target},
                       {"arguments", QJsonArray::fromStringList(arguments)}};
    if (group != "General") result["group"] = group;
    if (kind == "project") result["project"] = project.toJson();
    return result;
}

bool AppItem::validateGroup(const QString &name, QString &error)
{
    if (name.isEmpty() || name != name.trimmed() || name.size() > 48) {
        error = "Use a group name of 1–48 characters."; return false;
    }
    for (const auto character : name) if (character.category() == QChar::Other_Control) {
        error = "Group names cannot contain control characters."; return false;
    }
    return true;
}

bool AppItem::validate(const AppItem &item, QString &error)
{
    if (item.id.trimmed().isEmpty() || item.label.trimmed().isEmpty() || item.label.size() > 128) {
        error = "Each item needs an ID and a label of 1–128 characters.";
        return false;
    }
    if (item.target.trimmed().isEmpty() || item.target.contains(QChar::Null)) {
        error = "The website or executable cannot be empty.";
        return false;
    }
    if (item.kind == "url") {
        const QUrl url(item.target, QUrl::StrictMode);
        if (!url.isValid() || url.host().isEmpty()
            || (url.scheme() != "https" && url.scheme() != "http")
            || !url.userInfo().isEmpty() || !item.arguments.isEmpty()) {
            error = "Use an http:// or https:// website without embedded credentials or arguments.";
            return false;
        }
    } else if (item.kind == "desktop" || item.kind == "embedded") {
        if (!DesktopApps::validId(item.target) || !item.arguments.isEmpty()) {
            error = "Choose an installed application. Desktop shortcuts cannot have custom arguments.";
            return false;
        }
    } else if (item.kind == "project") {
        if (!QDir::isAbsolutePath(item.target)) {
            error = "Choose an absolute project folder, or use ~/ for your home folder."; return false;
        }
        if (!item.project.validate(error)) return false;
    } else if (item.kind != "command") {
        error = "Unknown item kind. Use url, command, desktop, embedded or project.";
        return false;
    }
    for (const auto &argument : item.arguments) {
        if (argument.contains(QChar::Null)) {
            error = "Arguments cannot contain a null character.";
            return false;
        }
    }
    return validateGroup(item.group, error);
}

bool AppItem::fromJson(const QJsonObject &json, AppItem &out, QString &error)
{
    for (const auto *key : {"id", "label", "kind", "target"}) {
        if (!json.value(QLatin1String(key)).isString()) {
            error = QString("Item field '%1' must be a string.").arg(QLatin1String(key));
            return false;
        }
    }
    out = {json["id"].toString(), json["label"].toString(), json["kind"].toString(),
           json["target"].toString(), {}};
    const auto group = json.value("group");
    if (!group.isUndefined() && !group.isString()) {
        error = "Item group must be a string."; return false;
    }
    out.group = group.toString().trimmed();
    if (out.group.isEmpty()) out.group = "General";
    const auto args = json.value("arguments");
    if (!args.isUndefined() && !args.isArray()) {
        error = "Item arguments must be an array of strings.";
        return false;
    }
    for (const auto &arg : args.toArray()) {
        if (!arg.isString()) { error = "Each argument must be a string."; return false; }
        out.arguments.append(arg.toString());
    }
    const auto settings = json.value("project");
    if (out.kind == "project") {
        if (!settings.isUndefined() && !settings.isObject()) { error = "Project settings must be an object."; return false; }
        if (!ProjectSettings::fromJson(settings.toObject(), out.project, error)) return false;
    } else if (!settings.isUndefined()) {
        error = "Project settings require a project shortcut."; return false;
    }
    return validate(out, error);
}
