#include <QCoreApplication>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    const auto args = app.arguments();
    const bool explicitOutput = args.size() >= 3 && args[1] == "--record";
    const auto output = explicitOutput ? args[2] : QString::fromUtf8(qgetenv("DEV_ISLAND_TEST_RECORD_PATH"));
    if (output.isEmpty()) return 2;
    QSaveFile file(output);
    const auto bytes = QJsonDocument(QJsonObject{{"arguments", QJsonArray::fromStringList(args.mid(explicitOutput ? 3 : 1))},
        {"directory", QDir::currentPath()}}).toJson();
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit() ? 0 : 1;
}
