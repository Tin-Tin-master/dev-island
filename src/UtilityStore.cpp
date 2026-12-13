#include "UtilityStore.h"
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QLockFile>
#include <QSettings>
#include <QProcess>
#include <QUuid>
#include <algorithm>
#include <limits>
#include <memory>

UtilityStore::UtilityStore(QString path, QObject *parent) : QObject(parent), m_path(std::move(path))
{
    m_timer.setSingleShot(true);
    connect(&m_timer, &QTimer::timeout, this, &UtilityStore::checkDue);
}

void UtilityStore::setOwner(bool owner)
{
    if (m_owner == owner) return;
    m_owner = owner;
    refresh();
}

bool UtilityStore::failed(QString message)
{
    m_status = std::move(message);
    emit changed();
    return false;
}

void UtilityStore::refresh()
{
    QSettings settings(m_path, QSettings::IniFormat);
    m_tasks.clear();
    m_timer.stop();
    m_started = settings.value("watch/start").toLongLong();
    m_elapsed = settings.value("watch/elapsed").toLongLong();
    m_note = settings.value("note").toString();
    qint64 next = 0;
    settings.beginGroup("tasks");
    for (const auto &id : settings.childKeys()) {
        auto row = settings.value(id).toMap();
        row.insert("id", id);
        const auto due = row.value("due").toLongLong();
        if (due && !row.value("notified").toBool() && (!next || due < next)) next = due;
        m_tasks.append(row);
    }
    std::sort(m_tasks.begin(), m_tasks.end(), [](const QVariant &a, const QVariant &b) {
        return a.toMap().value("created").toLongLong() < b.toMap().value("created").toLongLong();
    });
    if (m_owner && next) {
        const qint64 delay = next - QDateTime::currentMSecsSinceEpoch();
        m_timer.start(int(std::clamp<qint64>(delay, 0, std::numeric_limits<int>::max())));
    }
    m_status = settings.status() == QSettings::NoError ? QString() : tr("Could not read your tools.");
    emit changed();
}

bool UtilityStore::add(QString title, int minutes)
{
    title = title.trimmed();
    if (title.isEmpty() || title.size() > 500 || minutes < 0 || minutes > 525600)
        return failed(tr("Enter a task and a valid duration."));
    if (!QDir().mkpath(QFileInfo(m_path).absolutePath())) return failed(tr("Cannot create the tools folder."));
    QSettings settings(m_path, QSettings::IniFormat);
    const auto now = QDateTime::currentMSecsSinceEpoch();
    const QVariantMap row{{"title", title}, {"created", now}, {"due", minutes ? now + qint64(minutes) * 60000 : 0}};
    settings.setValue("tasks/" + QUuid::createUuid().toString(QUuid::WithoutBraces), row);
    settings.sync();
    if (settings.status() != QSettings::NoError) return failed(tr("Could not save your task."));
    refresh();
    return true;
}

bool UtilityStore::finish(const QString &id)
{
    if (QUuid::fromString(id).isNull()) return false;
    QLockFile lock(m_path + ".reminders-lock");
    if (!lock.tryLock(0)) return failed(tr("This reminder is being updated. Try again."));
    QSettings settings(m_path, QSettings::IniFormat);
    settings.remove("tasks/" + id);
    settings.sync();
    if (settings.status() != QSettings::NoError) return failed(tr("Could not finish this task."));
    refresh();
    return true;
}

bool UtilityStore::saveNote(const QString &text, const QString &original)
{
    QDir().mkpath(QFileInfo(m_path).absolutePath());
    QLockFile lock(m_path + ".notes-lock");
    if (!lock.tryLock(0)) return failed(tr("The note is being edited. Retry in a moment."));
    QSettings settings(m_path, QSettings::IniFormat);
    if (settings.value("note").toString() != original) {
        refresh();
        return failed(tr("The saved note changed elsewhere. Reload before saving."));
    }
    settings.setValue("note", text);
    settings.sync();
    if (settings.status() != QSettings::NoError) return failed(tr("Could not save this note."));
    refresh();
    return true;
}

bool UtilityStore::stopwatch(const QString &operation)
{
    QDir().mkpath(QFileInfo(m_path).absolutePath());
    QLockFile lock(m_path + ".watch-lock");
    if (!lock.tryLock(0)) return failed(tr("The stopwatch is busy. Try again."));
    QSettings settings(m_path, QSettings::IniFormat);
    const auto start = settings.value("watch/start").toLongLong();
    const auto now = QDateTime::currentMSecsSinceEpoch();
    if (operation == "start" && !start) settings.setValue("watch/start", now);
    else if (operation == "pause" && start) {
        settings.setValue("watch/elapsed", settings.value("watch/elapsed").toLongLong() + std::max<qint64>(0, now-start));
        settings.remove("watch/start");
    } else if (operation == "reset") settings.remove("watch");
    else return false;
    settings.sync();
    if (settings.status() != QSettings::NoError) return failed(tr("Could not save the stopwatch."));
    refresh();
    return true;
}

void UtilityStore::checkDue()
{
    if (!m_owner) return;
    QLockFile lock(m_path + ".reminders-lock");
    if (!lock.tryLock(0)) { m_timer.start(500); return; }
    QSettings settings(m_path, QSettings::IniFormat);
    settings.beginGroup("tasks");
    const auto now = QDateTime::currentMSecsSinceEpoch();
    QStringList due;
    for (const auto &id : settings.childKeys()) {
        auto row = settings.value(id).toMap();
        const auto deadline = row.value("due").toLongLong();
        if (!deadline || deadline > now || row.value("notified").toBool()) continue;
        due.append(row.value("title").toString());
        row.insert("notified", true);
        settings.setValue(id, row);
    }
    settings.sync();
    if (settings.status() != QSettings::NoError) {
        failed(tr("Could not update the reminder."));
        m_timer.start(30000);
        return;
    }
    for (const auto &title : due) emit reminder(title);
    refresh();
}


void UtilityStore::inspectGit(const QString &folder)
{
    if (m_git) { emit gitSummary(folder, tr("Another Git status check is running.")); return; }
    if (!QDir::isAbsolutePath(folder) || !QFileInfo(folder).isDir()) {
        emit gitSummary(folder, tr("The project folder is unavailable."));
        return;
    }
    auto *process = new QProcess(this);
    m_git = process;
    process->setWorkingDirectory(folder);
    process->setStandardErrorFile(QProcess::nullDevice());
    auto env = QProcessEnvironment::systemEnvironment();
    for (const auto &key : env.keys())
        if (key.startsWith("GIT_")) env.remove(key);
    env.insert("GIT_TERMINAL_PROMPT", "0");
    env.insert("GIT_ALLOW_PROTOCOL", "");
    env.insert("GIT_NO_LAZY_FETCH", "1");
    process->setProcessEnvironment(env);

    auto finish = [this, folder, process](const QString &message) {
        if (m_git != process) return;
        m_git = nullptr;
        process->deleteLater();
        emit gitSummary(folder, message);
    };
    // Consume the NUL-delimited porcelain records as they arrive. Keep only
    // counts and the branch, including for paths containing tabs or newlines.
    struct Summary {
        QByteArray partial;
        QString branch;
        int staged = 0, changed = 0, untracked = 0;
        bool skipOriginal = false;
        bool stopped = false;
    };
    auto state = std::make_shared<Summary>();
    auto read = [state, process] {
        state->partial += process->readAllStandardOutput();
        qsizetype start = 0, end = 0;
        while ((end = state->partial.indexOf('\0', start)) >= 0) {
            const auto record = QByteArrayView(state->partial).sliced(start, end - start);
            start = end + 1;
            if (state->skipOriginal) { state->skipOriginal = false; continue; }
            if (record.startsWith("# branch.head ")) {
                state->branch = QString::fromUtf8(record.sliced(14)).left(256);
            } else if (record.startsWith("? ")) {
                ++state->untracked;
            } else if (record.size() >= 5 && (record.startsWith("1 ") || record.startsWith("2 ") || record.startsWith("u "))) {
                state->staged += record[2] != '.';
                state->changed += record[3] != '.';
                state->skipOriginal = record[0] == '2';
            }
        }
        state->partial.remove(0, start);
    };
    connect(process, &QProcess::readyReadStandardOutput, this, read);
    connect(process, &QProcess::errorOccurred, this, [finish, this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) finish(tr("Git is unavailable."));
    });
    connect(process, &QProcess::finished, this, [this, read, state, finish](int code, QProcess::ExitStatus exit) {
        read();
        if (state->stopped) { finish(tr("Git status timed out.")); return; }
        if (exit != QProcess::NormalExit || code != 0 || state->branch.isEmpty()) {
            finish(tr("No readable Git work tree here."));
            return;
        }
        finish(tr("%1 · %2 staged · %3 modified · %4 untracked").arg(state->branch).arg(state->staged)
               .arg(state->changed).arg(state->untracked));
    });
    QTimer::singleShot(7500, process, [process, state] {
        if (process->state() != QProcess::NotRunning) { state->stopped = true; process->kill(); }
    });
#ifdef ISLAND_GIT_EXECUTABLE
    process->setProgram(QString::fromUtf8(ISLAND_GIT_EXECUTABLE));
#else
    process->setProgram("git");
#endif
    process->setArguments({"--no-optional-locks", "-c", "core.hooksPath=/dev/null", "-c", "core.fsmonitor=false",
                           "status", "--porcelain=v2", "--branch", "--no-ahead-behind", "--ignore-submodules=all",
                           "--untracked-files=all", "-z", "--", "."});
    process->start();
}
