#include <QCoreApplication>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTimer>
#include <unistd.h>
int main(int argc,char **argv) {
    QCoreApplication app(argc,argv);
    const auto arguments=app.arguments().mid(1);
    if(arguments==QStringList{"info","0"}){QTimer::singleShot(5000,&app,&QCoreApplication::quit);return app.exec();}
    if(arguments.value(0)=="kill") {
        QFile result(qEnvironmentVariable("DEV_ISLAND_NATIVE_FIXTURE")+".kill");
        return result.open(QIODevice::WriteOnly) && result.write(QJsonDocument(QJsonArray::fromStringList(arguments)).toJson())>0?0:1;
    }
    QJsonObject o{{"args",QJsonArray::fromStringList(app.arguments().mid(1))},{"pid",qint64(QCoreApplication::applicationPid())},
        {"display",qEnvironmentVariable("WAYLAND_DISPLAY")},{"platform",qEnvironmentVariable("QT_QPA_PLATFORM")},
        {"audioDriver",qEnvironmentVariable("ALSOFT_DRIVERS")},{"outerDisplay",qEnvironmentVariable("DISPLAY")},{"qtPluginPath",qEnvironmentVariable("QT_PLUGIN_PATH")}};
    bool link=false;for(const auto &arg:arguments)if(arg.startsWith("notion:"))link=true;
    QFile f(qEnvironmentVariable("DEV_ISLAND_NATIVE_FIXTURE")+(link?".link":""));
    if(arguments.contains("--instance-id-fd=200")){
        const auto id=qEnvironmentVariableIsSet("DEV_ISLAND_NATIVE_INSTANCE_FIXTURE")?qgetenv("DEV_ISLAND_NATIVE_INSTANCE_FIXTURE"):QByteArray("123456789");
        if(::write(200,id.constData(),size_t(id.size()))!=id.size())return 2;
    }
    if(!f.open(QIODevice::WriteOnly) || f.write(QJsonDocument(o).toJson())<=0)return 1;
    f.close();
    if(link){bool ok=false;const auto code=qgetenv("DEV_ISLAND_NATIVE_LINK_EXIT_FIXTURE").toInt(&ok);if(ok && code>0 && code<126)return code;}
    if(arguments.contains("--instance-id-fd=200")){QTimer::singleShot(5000,&app,&QCoreApplication::quit);return app.exec();}
    if(qEnvironmentVariableIsSet("DEV_ISLAND_NATIVE_HOLD_BROWSER")){
        QTimer closeWindow;const auto normalClose=qEnvironmentVariable("DEV_ISLAND_NATIVE_CLOSE_FILE");
        if(!normalClose.isEmpty()){closeWindow.setInterval(10);QObject::connect(&closeWindow,&QTimer::timeout,&app,[&]{if(QFile::exists(normalClose))app.quit();});closeWindow.start();}
        QTimer::singleShot(30000,&app,&QCoreApplication::quit);return app.exec();
    }
    return 0;
}
