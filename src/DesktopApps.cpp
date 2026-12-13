// Include GIO before Qt: Qt's signals macro conflicts with GDBus declarations.
#include <gio/gdesktopappinfo.h>
#include "DesktopApps.h"
#include <QCollator>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QSet>
#include <QStandardPaths>
#include <QUrl>
#include <algorithm>
#include <memory>
#include <functional>

namespace {
struct Unref { void operator()(gpointer p) const { if (p) g_object_unref(p); } };
using AppInfo = std::unique_ptr<GDesktopAppInfo, Unref>;
AppInfo openApplication(const QString &path)
{
    const QFileInfo file(path);
    if (!file.isFile() || file.size() > 1024 * 1024) return {};
    return AppInfo(g_desktop_app_info_new_from_filename(QFile::encodeName(path).constData()));
}
bool visible(GDesktopAppInfo *info)
{
    return info && !g_desktop_app_info_get_is_hidden(info) && g_app_info_should_show(G_APP_INFO(info));
}
QString text(const char *value) { return QString::fromUtf8(value ? value : ""); }
DesktopApps::Application describe(GDesktopAppInfo *info, QString id, const QString &path)
{
    auto *app = G_APP_INFO(info);
    DesktopApps::Application result{std::move(id), text(g_app_info_get_display_name(app)),
        text(g_app_info_get_description(app)), "application-x-executable", {}, path};
    GIcon *icon = g_app_info_get_icon(app); // borrowed
    if (icon && G_IS_THEMED_ICON(icon)) {
        const gchar *const *names = g_themed_icon_get_names(G_THEMED_ICON(icon));
        if (names && names[0]) result.iconName = text(names[0]);
    } else if (icon && G_IS_FILE_ICON(icon)) {
        gchar *file = g_file_get_path(g_file_icon_get_file(G_FILE_ICON(icon)));
        if (file) { result.iconName.clear(); result.iconSource = QUrl::fromLocalFile(text(file)).toString(); g_free(file); }
    }
    const QString generic = text(g_desktop_app_info_get_generic_name(info));
    if (result.description.isEmpty()) result.description = generic;
    return result;
}
QString desktopId(const QString &root, const QString &path)
{
    return QDir(root).relativeFilePath(path).replace('/', '-');
}
constexpr int scanLimit = 20000;
}

QVariantMap DesktopApps::Application::toVariant() const
{
    return {{"desktopId", id}, {"name", name}, {"description", description},
            {"iconName", iconName}, {"iconSource", iconSource}};
}
bool DesktopApps::validId(const QString &id)
{
    return id.endsWith(".desktop") && id.size() > 8 && id.size() <= 1024
        && !id.contains('/') && !id.contains('\\') && !id.contains(QChar::Null);
}
QStringList DesktopApps::dataLocations()
{
    auto paths = QStandardPaths::standardLocations(QStandardPaths::GenericDataLocation);
    paths.removeDuplicates();
    return paths;
}
DesktopApps::ScanResult DesktopApps::scan(const QStringList &locations)
{
    ScanResult result;
    QSet<QString> seen;
    int count = 0;
    for (const auto &location : locations) {
        const auto root = location + "/applications";
        QDirIterator files(root, {"*.desktop"}, QDir::Files,
                           QDirIterator::Subdirectories | QDirIterator::FollowSymlinks);
        // A deterministic order also resolves same-directory flattened-ID collisions.
        QStringList candidates;
        while (files.hasNext()) {
            if (++count > scanLimit) { result.limited = true; break; }
            candidates.append(files.next());
        }
        candidates.sort();
        for (const auto &path : candidates) {
            const auto id = desktopId(root, path);
            if (!validId(id) || seen.contains(id)) continue;
            // Hidden, invalid and NoDisplay user overrides suppress lower-priority entries too.
            seen.insert(id);
            auto info = openApplication(path);
            if (visible(info.get())) result.applications.append(describe(info.get(), id, path));
        }
        if (result.limited) break;
    }
    QCollator collator; collator.setCaseSensitivity(Qt::CaseInsensitive); collator.setNumericMode(true);
    std::sort(result.applications.begin(), result.applications.end(), [&](const auto &a, const auto &b) {
        const int comparison = collator.compare(a.name, b.name);
        return comparison == 0 ? a.id < b.id : comparison < 0;
    });
    return result;
}
std::optional<DesktopApps::Application> DesktopApps::resolve(const QString &id, const QStringList &locations)
{
    if (!validId(id)) return {};
    int count = 0;
    for (const auto &location : locations) {
        const auto root = location + "/applications";
        // Flattened desktop IDs can encode subdirectories at hyphens. Probe
        // only possible paths for this ID, retaining scan's lexical precedence.
        QStringList candidates;
        std::function<void(QString,QString)> probe = [&](QString directory,QString rest) {
            if (rest.startsWith('.') || ++count > scanLimit) return;
            const auto exact = directory + '/' + rest;
            if (QFileInfo(exact).isFile()) candidates << exact;
            for (qsizetype i = rest.indexOf('-'); i >= 0; i = rest.indexOf('-',i+1)) {
                if (i == 0) continue;
                const auto subdirectory = directory + '/' + rest.left(i);
                if (QFileInfo(subdirectory).isDir()) probe(subdirectory,rest.mid(i+1));
            }
        };
        probe(root,id);
        if (count > scanLimit) return {};
        candidates.sort();
        if (candidates.isEmpty()) continue;
        auto info = openApplication(candidates.first());
        if (!visible(info.get())) return {};
        return describe(info.get(), id, candidates.first());
    }
    return {};
}
DesktopApps::EmbeddedCommand DesktopApps::embeddedCommand(const Application &app)
{
    EmbeddedCommand command;
    auto info = openApplication(app.path);
    if (!visible(info.get())) {
        command.error = "This installed application is no longer available.";
        return command;
    }
    const auto *exec = g_app_info_get_commandline(G_APP_INFO(info.get()));
    gchar **words = nullptr;
    if (!exec || !g_shell_parse_argv(exec, nullptr, &words, nullptr)) {
        command.error = "This entry does not provide an executable for an embedded session.";
        return command;
    }
    // Expand desktop-entry fields as arguments. No files or URLs were selected.
    QStringList argv;
    for (int i = 0; words[i]; ++i) {
        QString arg = text(words[i]);
        if (arg == "%i") {
            auto *icon = g_desktop_app_info_get_string(info.get(), "Icon");
            if (icon && *icon) argv << "--icon" << text(icon);
            g_free(icon);
            continue;
        }
        QString value;
        bool omitted = false;
        for (qsizetype j = 0; j < arg.size(); ++j) {
            if (arg[j] != '%') { value += arg[j]; continue; }
            const auto field = ++j < arg.size() ? arg[j] : QChar();
            if (field == '%') value += '%';
            else if (field == 'c') value += app.name;
            else if (field == 'k') value += app.path;
            else if (QStringLiteral("fFuUdDnNvm").contains(field)) omitted = true;
            else { command.error = "The application's Exec entry contains an unsupported field code."; break; }
        }
        if (!command.error.isEmpty()) break;
        if (!value.isEmpty() || !omitted) argv << value;
    }
    g_strfreev(words);
    if (!command.error.isEmpty()) return command;
    if (!argv.isEmpty()) command.program = QStandardPaths::findExecutable(argv.takeFirst());
    if (command.program.isEmpty()) {
        command.error = "The desktop entry's executable could not be found.";
        return command;
    }
    if (g_desktop_app_info_get_boolean(info.get(), "Terminal")) {
        argv.prepend(command.program);
        argv.prepend("-e");
        argv.prepend("--separate");
        command.program = QStandardPaths::findExecutable("konsole");
        if (command.program.isEmpty()) command.error = "Install Konsole to host this terminal application.";
    }
    gchar *path = g_desktop_app_info_get_string(info.get(), "Path");
    command.directory = text(path);
    g_free(path);
    if (command.directory.isEmpty()) command.directory = QDir::homePath();
    command.arguments = std::move(argv);
    return command;
}
DesktopApps::LaunchResult DesktopApps::launch(const QString &id, const QStringList &locations)
{
    const auto app = resolve(id, locations);
    if (!app) return {false, "This application is unavailable. Refresh Installed apps or choose another application."};
    auto info = openApplication(app->path);
    if (!visible(info.get())) return {false, "The application entry is no longer available."};
    // A private GLib context runs in the worker. This also completes D-Bus
    // activation/fallback without depending on Qt using a GLib event dispatcher.
    auto *mainContext = g_main_context_new();
    g_main_context_push_thread_default(mainContext);
    auto *loop = g_main_loop_new(mainContext, false);
    auto *context = g_app_launch_context_new();
    auto *cancel = g_cancellable_new();
    struct State { GMainLoop *loop; LaunchResult result; } state{loop, {}};
    auto *timeout = g_timeout_source_new_seconds(15);
    g_source_set_callback(timeout, [](gpointer pointer) -> gboolean {
        g_cancellable_cancel(G_CANCELLABLE(pointer)); return G_SOURCE_REMOVE;
    }, cancel, nullptr);
    g_source_attach(timeout, mainContext);
    // GIO interprets Exec field codes, quoting, Terminal and D-Bus activation.
    g_app_info_launch_uris_async(G_APP_INFO(info.get()), nullptr, context, cancel,
        [](GObject *object, GAsyncResult *result, gpointer pointer) {
            auto *state = static_cast<State *>(pointer);
            GError *error = nullptr;
            state->result.ok = g_app_info_launch_uris_finish(G_APP_INFO(object), result, &error);
            if (error) { state->result.error = text(error->message); g_error_free(error); }
            g_main_loop_quit(state->loop);
        }, &state);
    g_main_loop_run(loop);
    g_source_destroy(timeout); g_source_unref(timeout);
    g_object_unref(cancel); g_object_unref(context);
    g_main_loop_unref(loop);
    g_main_context_pop_thread_default(mainContext); g_main_context_unref(mainContext);
    return state.result;
}
