#include "PanelBackend.h"
#include "DesktopActivity.h"
#include "TerminalView.h"
#include <QQmlExtensionPlugin>
#include <qqml.h>

class IslandPanelPlugin : public QQmlExtensionPlugin {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID QQmlExtensionInterface_iid)
public:
    void registerTypes(const char *uri) override
    {
        registerTerminalTypes();
        qmlRegisterType<DesktopActivity>(uri, 1, 0, "DesktopActivity");
        qmlRegisterType<PanelBackend>(uri, 1, 0, "PanelBackend");
    }
};
#include "Plugin.moc"
