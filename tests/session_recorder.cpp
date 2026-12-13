#include <QCoreApplication>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QTextStream>
#include <QThread>

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    const auto path = qEnvironmentVariable("DEV_ISLAND_SESSION_FIXTURE");
    if (path.isEmpty()) return 2;
    QFile input(path); if (!input.open(QIODevice::ReadOnly)) return 2;
    auto state = QJsonDocument::fromJson(input.readAll()).object(); input.close();
    const auto args = app.arguments().mid(1);
    QFile calls(path + ".calls"); if (!calls.open(QIODevice::Append)) return 2;
    calls.write(QJsonDocument(QJsonArray::fromStringList(args)).toJson(QJsonDocument::Compact) + '\n'); calls.close();
    if (state["delayMs"].toInt() > 0) QThread::msleep(state["delayMs"].toInt());
    if (args.value(0) == "--add-root") {
        if (state["failRoot"].toBool()) { QTextStream(stderr) << "fixture root failed"; return 1; }
        if (state["mutateStartupPath"].isString()) {
            QFile other(state["mutateStartupPath"].toString());
            if (!other.open(QIODevice::WriteOnly)) return 2; other.write("external startup edit");
        }
        return 0;
    }
    if (args.value(0) == "--inspect-panels") {
        if (state["failInspect"].toBool()) { QTextStream(stderr) << "fixture Plasma unavailable"; return 1; }
        if (state["badInspect"].toBool()) { QTextStream(stdout) << "bad-json"; return 0; }
        QTextStream(stdout) << QJsonDocument(QJsonObject{{"panels", state["panels"]}}).toJson(QJsonDocument::Compact);
        return 0;
    }
    if (args.value(0) == "--enable-panel-mode" || args.value(0) == "--disable-panel-mode") {
        if (state["failOperation"].toBool()) { QTextStream(stderr) << "fixture operation refused"; return 1; }
        auto panels = state["panels"].toArray();
        for (int i = 0; i < panels.size(); ++i) {
            auto panel = panels[i].toObject();
            if (panel["id"].toInt() != args.value(1).toInt()) continue;
            panel["widgets"] = args[0] == "--enable-panel-mode"
                ? QJsonArray{QJsonObject{{"type", "com.tigran.devisland.fullpanel.v090"}}} : QJsonArray{};
            panels[i] = panel;
        }
        state["panels"] = panels;
        QSaveFile out(path); if (!out.open(QIODevice::WriteOnly)) return 2;
        out.write(QJsonDocument(state).toJson()); if (!out.commit()) return 2;
        QTextStream(stdout) << "{\"action\":\"fixture\"}\nBackup: private-fixture-backup";
        return 0;
    }
    if (args.contains("--show") && args.contains("--request-token") && !state["failShow"].toBool()) {
        const auto config = args.value(args.indexOf("--config")+1);
        const auto nonce = args.value(args.indexOf("--request-token")+1);
        QSaveFile ack(config+".show-ack.json");if(!ack.open(QIODevice::WriteOnly))return 2;
        ack.write(QJsonDocument(QJsonObject{{"nonce",nonce},{"version","0.35.0"}}).toJson());
        if(!ack.commit())return 2;
    }
    return args.contains("--show") || args.contains("--reuse") || args.contains("--startup") ? 0 : 2;
}
