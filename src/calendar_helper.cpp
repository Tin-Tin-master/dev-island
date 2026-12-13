#include <QCoreApplication>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QTimeZone>
#include <QUrl>
#include <algorithm>
#include <cstdio>
#include <KCalendarCore/Event>
#include <KCalendarCore/ICalFormat>
#include <KCalendarCore/MemoryCalendar>
#include <KCalendarCore/OccurrenceIterator>
#include <KCalendarCore/Recurrence>

namespace {
struct Result { QVariantList entries; QString status; };
bool safeWebLink(const QUrl &url)
{
    return url.isValid() && (url.scheme() == "https" || url.scheme() == "http")
        && !url.host().isEmpty() && url.userInfo().isEmpty();
}
QUrl meetingLink(const KCalendarCore::Event::Ptr &event)
{
    // RFC 7986 CONFERENCE explicitly designates a conferencing endpoint.
    for (const auto &conference : event->conferences())
        if (safeWebLink(conference.uri())) return conference.uri();

    const auto provider = [](const QUrl &url) {
        static const QStringList domains{"meet.google.com", "zoom.us", "zoom.com", "teams.microsoft.com",
                                         "teams.live.com", "webex.com", "meet.jit.si", "whereby.com"};
        if (!safeWebLink(url)) return false;
        for (const auto &domain : domains)
            if (url.host() == domain || url.host().endsWith('.' + domain)) return true;
        return false;
    };
    if (provider(event->url())) return event->url();
    const auto text = event->location().left(4096) + ' ' + event->description().left(8192);
    static const QRegularExpression pattern(QStringLiteral(R"(https?://[^\s<>"'\)]+)"), QRegularExpression::CaseInsensitiveOption);
    auto matches = pattern.globalMatch(text);
    while (matches.hasNext()) {
        auto captured = matches.next().captured().replace("&amp;", "&");
        while (captured.endsWith('.') || captured.endsWith(',')) captured.chop(1);
        const QUrl url(captured, QUrl::StrictMode);
        if (provider(url)) return url;
    }
    return {};
}

Result readEvents(const QString &path, const QDateTime &start)
{
    constexpr int maxBytes = 2 * 1024 * 1024, rowLimit = 12;
    const QFileInfo info(path);
    if (!info.isAbsolute() || !info.isFile()) return {{}, QObject::tr("The selected calendar file is unavailable.")};
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return {{}, QObject::tr("Could not open the selected calendar.")};
    if (file.size() > maxBytes) return {{}, QObject::tr("Choose an iCalendar file smaller than 2 MiB.")};
    const auto bytes = file.read(maxBytes + 1);
    if (bytes.size() > maxBytes || file.error() != QFile::NoError) return {{}, QObject::tr("Could not read this calendar within the 2 MiB limit.")};

    const auto calendar = KCalendarCore::MemoryCalendar::Ptr::create(start.timeZone());
    KCalendarCore::ICalFormat format;
    if (bytes.isEmpty() || !format.fromRawString(calendar, bytes))
        return {{}, QObject::tr("This file is not a readable iCalendar calendar.")};
    const auto events = calendar->rawEvents();
    if (events.size() > 4096) return {{}, QObject::tr("Choose a calendar with at most 4096 events.")};

    const auto end = start.date().addDays(7).startOfDay(start.timeZone()).addMSecs(-1);
    struct Row { QString id; QDateTime start; QVariantMap data; };
    QList<Row> best;
    auto byStart = [](const Row &a, const Row &b) {
        return a.start == b.start ? a.id < b.id : a.start < b.start;
    };
    for (const auto &event : events) {
        if (event->hasRecurrenceId() || event->status() == KCalendarCore::Incidence::StatusCanceled) continue;
        if (!event->recurs()) {
            const bool outside = event->allDay()
                ? event->dtStart().date() > end.date() || event->dtEnd().date() < start.date()
                : event->dtStart() > end || event->dtEnd() < start;
            if (outside) continue;
        }
        bool dense = false;
        if (event->recurs()) for (const auto *rule : event->recurrence()->rRules()) {
            dense |= rule->recurrenceType() == KCalendarCore::RecurrenceRule::rSecondly
                || rule->recurrenceType() == KCalendarCore::RecurrenceRule::rMinutely
                || !rule->bySeconds().isEmpty() || rule->byMinutes().size() > 1;
        }
        // The KDE iterator expands its interval eagerly. Limit dense rules to one hour per pass.
        for (auto cursor = start; cursor <= end; ) {
            if (best.size() == rowLimit && cursor > best.last().start && cursor != start) break;
            const auto until = dense ? qMin(end, cursor.addSecs(3600).addMSecs(-1)) : end;
            KCalendarCore::OccurrenceIterator occurrences(*calendar, event, cursor, until);
            while (occurrences.hasNext()) {
                occurrences.next();
                const auto instance = occurrences.incidence().dynamicCast<KCalendarCore::Event>();
                if (!instance || instance->status() == KCalendarCore::Incidence::StatusCanceled) continue;
                const auto begins = occurrences.occurrenceStartDate();
                const auto ends = occurrences.occurrenceEndDate();
                const bool outside = instance->allDay()
                    ? begins.date() > end.date() || (ends.isValid() ? ends.date() : begins.date()) < start.date()
                    : begins > end || (ends.isValid() && ends > begins ? ends <= start : begins < start);
                if (!begins.isValid() || outside) continue;
                const auto key = instance->uid() + '/' + QString::number(begins.toMSecsSinceEpoch());
                if (std::any_of(best.cbegin(), best.cend(), [&](const Row &row){return row.id == key;})) continue;
                Row row{key, begins, {}};
                const auto position = std::lower_bound(best.begin(), best.end(), row, byStart);
                if (best.size() == rowLimit && position == best.end()) continue;
                const auto url = meetingLink(instance);
                row.data = {{"title", instance->summary().left(512)}, {"allDay", instance->allDay()},
                            {"starts", begins.toLocalTime()}, {"day", instance->allDay() ? begins.date() : begins.toLocalTime().date()},
                            {"meeting", url}, {"host", url.host()}};
                best.insert(position, std::move(row));
                if (best.size() > rowLimit) best.removeLast();
            }
            cursor = until.addMSecs(1);
        }
    }
    Result result;
    for (auto &row : best) result.entries.append(std::move(row.data));
    if (result.entries.isEmpty()) result.status = QObject::tr("No upcoming events in these seven days.");
    return result;
}
}

int main(int argc, char **argv)
{
#ifdef ISLAND_CALENDAR_ZONEINFO
    if (qEnvironmentVariableIsEmpty("TZDIR")) qputenv("TZDIR", QByteArrayLiteral(ISLAND_CALENDAR_ZONEINFO));
#endif
    QCoreApplication app(argc, argv);
    // KDE parser diagnostics may include raw malformed input. This helper owns
    // its whole logging context and sends only the bounded agenda over stdout.
    qInstallMessageHandler([](QtMsgType, const QMessageLogContext &, const QString &) {});
    QFile input;
    if (!input.open(stdin, QIODevice::ReadOnly)) return 1;
    const auto request = QJsonDocument::fromJson(input.read(16385)).object();
    const auto day = QDate::fromString(request.value("day").toString(), Qt::ISODate);
    if (!day.isValid()) return 1;
    const auto now = QDateTime::currentDateTime();
    const auto start = day == now.date() ? now : day.startOfDay(QTimeZone::systemTimeZone());
    if (!start.isValid()) return 1;
    const auto result = readEvents(request.value("path").toString(), start);
    const auto response = QJsonDocument::fromVariant(QVariantMap{{"entries", result.entries}, {"status", result.status}}).toJson(QJsonDocument::Compact);
    return std::fwrite(response.constData(), 1, response.size(), stdout) == size_t(response.size()) ? 0 : 1;
}
