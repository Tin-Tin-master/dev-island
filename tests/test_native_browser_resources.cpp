#include "NativeBrowserResources.h"
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

class NativeBrowserResourceTests:public QObject {
    Q_OBJECT
    static QByteArray bytes(const QString &path){QFile file(path);return file.open(QIODevice::ReadOnly)?file.readAll():QByteArray();}
    static void write(const QString &path,const QByteArray &data){QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));QCOMPARE(file.write(data),data.size());}
private slots:
    void balancedDoesNotCreateOrRewriteAnything(){
        QTemporaryDir directory;const auto prefs=directory.filePath("prefs.js");write(prefs,"// untouched\nuser_pref(\"custom.preference\", 91);\n");const auto original=bytes(prefs);
        const auto result=configureOwnedFirefoxResources(directory.path(),"balanced");QVERIFY(!result.changed);QVERIFY(!result.managed);QVERIFY(!QFileInfo::exists(directory.filePath("user.js")));QCOMPARE(bytes(prefs),original);
    }
    void lowMemoryUsesOnlyOnePreferenceAndBalancedRestoresOriginalDefault(){
        QTemporaryDir directory;const auto prefs=directory.filePath("prefs.js"),user=directory.filePath("user.js");write(prefs,"user_pref(\"fission.autostart\", true);\nuser_pref(\"security.sandbox.content.level\", 6);\n");const auto original=bytes(prefs);
        const auto low=configureOwnedFirefoxResources(directory.path(),"low-memory");QVERIFY(low.changed);QVERIFY(low.managed);const auto managed=bytes(user);
        QVERIFY(managed.contains("Original value: true"));QVERIFY(managed.contains("Original source: Firefox160-default"));QVERIFY(managed.contains("user_pref(\"dom.ipc.processPrelaunch.enabled\", false);"));
        QCOMPARE(managed.count("user_pref("),1);QCOMPARE(bytes(prefs),original);
        const auto permissions=QFileInfo(user).permissions();QVERIFY(permissions.testFlag(QFileDevice::ReadOwner));QVERIFY(permissions.testFlag(QFileDevice::WriteOwner));QVERIFY(!(permissions&(QFileDevice::ReadGroup|QFileDevice::WriteGroup|QFileDevice::ReadOther|QFileDevice::WriteOther)));
        // Firefox may persist the low-memory value to prefs.js. Restoration
        // must override it before launch, not just remove the managed file.
        write(prefs,original+"user_pref(\"dom.ipc.processPrelaunch.enabled\", false);\n");
        const auto balanced=configureOwnedFirefoxResources(directory.path(),"balanced");QVERIFY(balanced.changed);QVERIFY(balanced.managed);
        QVERIFY(bytes(user).contains("user_pref(\"dom.ipc.processPrelaunch.enabled\", true);"));QCOMPARE(bytes(prefs),original+"user_pref(\"dom.ipc.processPrelaunch.enabled\", false);\n");
        const auto secondLow=configureOwnedFirefoxResources(directory.path(),"low-memory");QVERIFY(secondLow.changed);QVERIFY(bytes(user).contains("Original value: true"));
    }
    void originalFalseIsNotReplacedByAnAssumedTrue(){
        QTemporaryDir directory;write(directory.filePath("prefs.js"),"user_pref(\"dom.ipc.processPrelaunch.enabled\", false);\n");
        QVERIFY(configureOwnedFirefoxResources(directory.path(),"low-memory").managed);QVERIFY(configureOwnedFirefoxResources(directory.path(),"balanced").managed);
        const auto user=bytes(directory.filePath("user.js"));QVERIFY(user.contains("Original source: prefs.js"));QVERIFY(user.contains("Original value: false"));QVERIFY(user.contains("user_pref(\"dom.ipc.processPrelaunch.enabled\", false);"));
    }
    void customUserFileAndLinksStayUntouched(){
        QTemporaryDir directory;const auto user=directory.filePath("user.js"),target=directory.filePath("elsewhere.js");
        const QByteArray custom="// custom\nuser_pref(\"fission.autostart\", true);\n";write(user,custom);
        QVERIFY(!configureOwnedFirefoxResources(directory.path(),"low-memory").managed);QCOMPARE(bytes(user),custom);QVERIFY(QFile::remove(user));write(target,custom);QVERIFY(QFile::link(target,user));
        QVERIFY(!configureOwnedFirefoxResources(directory.path(),"low-memory").managed);QVERIFY(QFileInfo(user).isSymLink());QCOMPARE(bytes(target),custom);
    }
    void modifiedManagedFileBecomesCustomAndIsNotOverwritten(){
        QTemporaryDir directory;const auto user=directory.filePath("user.js");QVERIFY(configureOwnedFirefoxResources(directory.path(),"low-memory").managed);
        const auto custom=bytes(user)+"user_pref(\"my.custom.value\", 2);\n";write(user,custom);
        QVERIFY(!configureOwnedFirefoxResources(directory.path(),"balanced").managed);QCOMPARE(bytes(user),custom);
    }
    void ambiguousOrNonBooleanOriginalsStayUntouched(){
        for(const QByteArray &preference:{QByteArray("user_pref(\"dom.ipc.processPrelaunch.enabled\", 1);\n"),QByteArray("user_pref(\"dom.ipc.processPrelaunch.enabled\", true);\nuser_pref(\"dom.ipc.processPrelaunch.enabled\", false);\n"),QByteArray("/*\nuser_pref(\"dom.ipc.processPrelaunch.enabled\", false);\n*/\n")}){
            QTemporaryDir directory;write(directory.filePath("prefs.js"),preference);
            QVERIFY(!configureOwnedFirefoxResources(directory.path(),"low-memory").managed);QVERIFY(!QFileInfo::exists(directory.filePath("user.js")));QCOMPARE(bytes(directory.filePath("prefs.js")),preference);
        }
    }
    void repeatedApplicationIsIdempotentAndBoundsFiles(){
        QTemporaryDir directory;QVERIFY(configureOwnedFirefoxResources(directory.path(),"low-memory").changed);
        const auto first=bytes(directory.filePath("user.js"));QVERIFY(!configureOwnedFirefoxResources(directory.path(),"low-memory").changed);QCOMPARE(bytes(directory.filePath("user.js")),first);
        QVERIFY(QFile::remove(directory.filePath("user.js")));write(directory.filePath("prefs.js"),QByteArray(1024*1024+1,'x'));
        QVERIFY(!configureOwnedFirefoxResources(directory.path(),"low-memory").managed);QVERIFY(!QFileInfo::exists(directory.filePath("user.js")));
    }
};
QTEST_GUILESS_MAIN(NativeBrowserResourceTests)
#include "test_native_browser_resources.moc"
