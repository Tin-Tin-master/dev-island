#include "CalendarAgenda.h"
#include <QDesktopServices>
#include <QFile>
#include <QTemporaryDir>
#include <QTimeZone>
#include <QUrl>
#include <QtTest>

namespace {
QByteArray calendarFile(const QByteArray &events)
{
    return "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//Dev Island//Calendar Test//EN\r\n"
        + events + "END:VCALENDAR\r\n";
}
QByteArray calendarEvent(const QByteArray &id, const QByteArray &fields)
{
    return "BEGIN:VEVENT\r\nUID:" + id + "\r\nDTSTAMP:20300101T000000Z\r\n" + fields + "END:VEVENT\r\n";
}
bool save(const QString &path, const QByteArray &data)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
}
}

class CalendarTests : public QObject {
    Q_OBJECT
    QUrl opened;
public slots:
    void receive(const QUrl &url) { opened = url; }
private slots:
    void standardParserHonorsTimeZonesRecurrenceExclusionsAndChangedInstances() {
        QTemporaryDir dir;
        const auto path = dir.filePath("work.ics");
        const auto repeated = calendarEvent("daily", "SUMMARY:Team\r\nDTSTART;TZID=America/New_York:20300308T090000\r\n"
            "DTEND;TZID=America/New_York:20300308T093000\r\nRRULE:FREQ=DAILY;COUNT=5\r\n"
            "EXDATE;TZID=America/New_York:20300309T090000\r\nCONFERENCE;VALUE=URI:https://conference.example.org/room\r\n");
        const auto changed = calendarEvent("daily", "SUMMARY:Updated\r\nRECURRENCE-ID;TZID=America/New_York:20300311T090000\r\n"
            "DTSTART;TZID=America/New_York:20300311T110000\r\nDTEND;TZID=America/New_York:20300311T113000\r\nLOCATION:https://meet.google.com/test-room\r\n");
        const auto unsafe = calendarEvent("personal", "SUMMARY:All day\r\nDTSTART;VALUE=DATE:20300312\r\nDTEND;VALUE=DATE:20300313\r\n"
            "CONFERENCE;VALUE=URI:file:///tmp/never\r\nURL:https://meet.google.com.example.org/impostor\r\n");
        QVERIFY(save(path, calendarFile(repeated + changed + unsafe)));
        CalendarAgenda model;
        QVERIFY(model.supported());
        model.load(path, QDate(2030, 3, 8));
        QTRY_VERIFY(!model.loading());
        QCOMPARE(model.entries().size(), 5); // Friday, Sunday, changed Monday, Tuesday plus the all-day event.
        const auto first = model.entries().first().toMap();
        QCOMPARE(first["starts"].toDateTime().toUTC().time(), QTime(14,0));
        QCOMPARE(first["host"].toString(), QString("conference.example.org"));
        QCOMPARE(model.entries()[1].toMap()["starts"].toDateTime().toUTC().time(), QTime(13,0)); // US DST.
        int changedRow=-1, allDayRow=-1;
        for (int i=0; i<model.entries().size(); ++i) {
            const auto row=model.entries()[i].toMap();
            if (row["title"]=="Updated") changedRow=i;
            if (row["allDay"].toBool()) allDayRow=i;
        }
        QVERIFY(changedRow>=0 && allDayRow>=0);
        QCOMPARE(model.entries()[changedRow].toMap()["starts"].toDateTime().toUTC().time(),QTime(15,0));
        QVERIFY(model.entries()[allDayRow].toMap()["host"].toString().isEmpty());
        QVERIFY(!model.join(allDayRow));
        QVERIFY(opened.isEmpty());
        QDesktopServices::setUrlHandler("https",this,"receive");
        const auto reset=qScopeGuard([]{QDesktopServices::unsetUrlHandler("https");});
        QVERIFY(model.join(changedRow));
        QCOMPARE(opened,QUrl("https://meet.google.com/test-room"));
    }

    void allDayTodayRemainsVisibleAndTimedDatesUseTheLaptopTimeZone() {
        QTemporaryDir dir;
        const auto path=dir.filePath("dates.ics");
        const auto today=QDate::currentDate();
        const auto stamp=[](QDate date){return date.toString("yyyyMMdd").toLatin1();};
        const auto allDay=calendarEvent("today","SUMMARY:Today\r\nDTSTART;VALUE=DATE:"+stamp(today)+"\r\nDTEND;VALUE=DATE:"+stamp(today.addDays(1))+"\r\n");
        const auto timed=calendarEvent("date-line","SUMMARY:Different zone\r\nDTSTART;TZID=Pacific/Kiritimati:"+stamp(today.addDays(3))+"T000500\r\nDURATION:PT15M\r\n");
        QVERIFY(save(path,calendarFile(allDay+timed)));
        CalendarAgenda model;model.load(path,today);QTRY_VERIFY(!model.loading());
        QCOMPARE(model.entries().size(),2);
        QCOMPARE(model.entries()[0].toMap()["day"].toDate(),today);
        const auto row=model.entries()[1].toMap();
        QCOMPARE(row["day"].toDate(),row["starts"].toDateTime().toLocalTime().date());
    }

    void highFrequencyResultsAreBoundedAndOnlyLatestRequestCanBePublished() {
        QTemporaryDir dir;
        const auto path=dir.filePath("rapid.ics");
        QVERIFY(save(path,calendarFile(calendarEvent("rapid","SUMMARY:Minute\r\nDTSTART:20320601T100000Z\r\nDURATION:PT1S\r\nRRULE:FREQ=SECONDLY\r\n"))));
        CalendarAgenda model;
        model.load(path,QDate(2032,6,1));
        QTRY_VERIFY(!model.loading());
        QCOMPARE(model.entries().size(),12);
        QCOMPARE(model.entries().first().toMap()["starts"].toDateTime().secsTo(model.entries().last().toMap()["starts"].toDateTime()),11);
        model.load(path,QDate(2032,6,1));
        model.load({},QDate(2032,6,1));
        QTRY_VERIFY(!model.loading());
        QVERIFY(model.entries().isEmpty());
        QVERIFY(model.status().isEmpty());
        QFile large(dir.filePath("large.ics"));QVERIFY(large.open(QIODevice::WriteOnly));QVERIFY(large.resize(3*1024*1024));large.close();
        model.load(large.fileName(),QDate(2032,6,1));
        QTRY_VERIFY(!model.loading());QVERIFY(model.entries().isEmpty());QVERIFY(model.status().contains("2 MiB"));
        const auto broken=dir.filePath("broken.ics");QVERIFY(save(broken,"not calendar data"));
        model.load(broken,QDate(2032,6,1));
        QTRY_VERIFY(!model.loading());QVERIFY(model.entries().isEmpty());QVERIFY(!model.status().isEmpty());
    }
};
QTEST_MAIN(CalendarTests)
#include "test_calendar_agenda.moc"
