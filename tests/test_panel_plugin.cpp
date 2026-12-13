#include <QGuiApplication>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QDebug>
#include <QUrl>
#include <QTemporaryDir>
#include <QDir>
#include <QFile>
#include <QVariant>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    QTemporaryDir config;
    if (!config.isValid() || !QDir().mkpath(config.path() + "/dev-island")) return 1;
    qputenv("XDG_CONFIG_HOME", config.path().toUtf8());
    QFile items(config.path() + "/dev-island/items.json");
    if (!items.open(QIODevice::WriteOnly)) return 1;
    const QJsonArray fixtures{
        QJsonObject{{"id", "fixture"}, {"label", "Fixture"}, {"kind", "url"}, {"target", "https://example.org"},
                    {"arguments", QJsonArray{}}, {"group", "Development"}},
        QJsonObject{{"id", "project-fixture"}, {"label", "Project"}, {"kind", "project"}, {"target", config.path()},
                    {"arguments", QJsonArray{}}, {"project", QJsonObject{{"ide", ""}, {"terminal", ""},
                        {"repositoryUrl", "https://example.org/project"}, {"notesUrl", ""}}}}};
    items.write(QJsonDocument(QJsonObject{{"schemaVersion", 1}, {"items", fixtures}}).toJson());
    items.close();
    QQmlEngine engine;
#ifdef ISLAND_SECOND_PANEL_DIR
    // Plasma can retain the legacy preview's plugin after its widget is removed.
    // Prove that both libraries can register and coexist in the same engine.
    QQmlComponent previous(&engine);
    previous.setData("import QtQuick\nimport \"backend\" as Island\nItem { Island.PanelBackend {} }",
        QUrl::fromLocalFile(QStringLiteral(ISLAND_SECOND_PANEL_DIR) + "/previous.qml"));
    auto *previousObject = previous.create();
    if (!previousObject) { qWarning() << previous.errors(); return 1; }
#endif
    QQmlComponent component(&engine);
    component.setData("import QtQuick\nimport \"backend\" as Island\nItem { Island.PanelBackend { objectName: \"backendUnderTest\" } }",
        QUrl::fromLocalFile(QStringLiteral(ISLAND_TEST_PANEL_DIR) + "/smoke.qml"));
    auto *object = component.create();
    if (!object) { qWarning() << component.errors(); return 1; }
    auto *backend = object->findChild<QObject *>("backendUnderTest");
    if (!backend || backend->metaObject()->indexOfProperty("canEdit") < 0
        || backend->metaObject()->indexOfProperty("applications") < 0
        || backend->metaObject()->indexOfProperty("groups") < 0
        || backend->metaObject()->indexOfProperty("preferences") < 0
        || backend->metaObject()->indexOfProperty("sessionControl") < 0
        || backend->metaObject()->indexOfProperty("modeState") < 0
        || backend->metaObject()->indexOfProperty("media") < 0
        || backend->metaObject()->indexOfProperty("artwork") < 0
        || backend->metaObject()->indexOfProperty("lyrics") < 0
        || backend->metaObject()->indexOfProperty("spotify") < 0
        || backend->metaObject()->indexOfProperty("webAvailable") < 0
        || backend->metaObject()->indexOfProperty("terminal") < 0
        || backend->metaObject()->indexOfMethod("activateProject(QString,QString,bool)") < 0
        || backend->metaObject()->indexOfMethod("saveItem(QVariantMap,QVariantMap)") < 0) {
        qWarning() << "The loaded plugin lacks the current editor API"; return 1;
    }
    const auto entries = backend->property("entries").toList();
    auto *preferences = qvariant_cast<QObject *>(backend->property("preferences"));
    auto *session = qvariant_cast<QObject *>(backend->property("sessionControl"));
    auto *media = qvariant_cast<QObject *>(backend->property("media"));
    auto *lyrics = qvariant_cast<QObject *>(backend->property("lyrics"));
    auto *spotify = qvariant_cast<QObject *>(backend->property("spotify"));
    if(!spotify || spotify->metaObject()->indexOfMethod("connectAccount()")<0 || spotify->metaObject()->indexOfMethod("search(QString)")<0 || spotify->property("redirectUri").toString()!="http://127.0.0.1:43821/callback") {qWarning()<<"The loaded plugin lacks Spotify account integration";return 1;}
    if(!media || media->metaObject()->indexOfProperty("position")<0 || media->metaObject()->indexOfMethod("seekBy(double)")<0
        || !lyrics || lyrics->metaObject()->indexOfMethod("enableAutomaticLookup()")<0 || lyrics->metaObject()->indexOfMethod("setPosition(double)")<0){
        qWarning()<<"The loaded plugin lacks the current timed Music API";return 1;
    }
    if (!session || !session->property("panelContext").toBool()
        || session->metaObject()->indexOfProperty("webSupported") < 0
        || session->metaObject()->indexOfMethod("openSpotifyWeb()") < 0
        || session->metaObject()->indexOfMethod("closePresentation(bool)") < 0
        || session->metaObject()->indexOfMethod("setPanelReady(int,bool)") < 0
        || backend->metaObject()->indexOfMethod("activatePanel(int)") < 0
        || session->metaObject()->indexOfMethod("setAutostart(bool)") < 0) {
        qWarning() << "The loaded plugin lacks the current session API"; return 1;
    }
    if (!preferences || preferences->property("values").toMap().value("theme").toString() != "dark"
        || preferences->metaObject()->indexOfMethod("save(QVariantMap,QVariantMap)") < 0) {
        qWarning() << "The loaded plugin lacks the current settings API"; return 1;
    }
    if (entries.size() != 2 || entries.first().toMap().value("group").toString() != "Development"
        || entries.last().toMap().value("project").toMap().value("repositoryUrl").toString() != "https://example.org/project") {
        qWarning() << "The loaded plugin did not read grouped project data"; return 1;
    }
    delete object;
    QQmlComponent pointer(&engine);
    pointer.setData("import QtQuick\nimport DevIslandFeaturesV0350 1.0\nPointerPresence {}",QUrl("file:///pointer-smoke.qml"));
    auto *presence=pointer.create();if(!presence){qWarning()<<pointer.errors();return 1;}delete presence;
#ifdef ISLAND_SECOND_PANEL_DIR
    delete previousObject;
#endif
    return 0;
}
