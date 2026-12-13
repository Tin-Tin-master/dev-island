#include "PanelBackend.h"
#include <QMetaProperty>

PanelBackend::PanelBackend(QObject *parent)
    : QObject(parent), m_backend(configPath(), false, this, false)
{
    m_backend.setPanelContext(true);
    m_backend.nativeTelegramSession()->setRole("panel");
    m_backend.nativeNotionSession()->setRole("panel");
    m_backend.assistantSections()->configureRuntime(SessionControl::defaults(configPath(),false).executable,"panel");
    connect(&m_backend, &Backend::changed, this, &PanelBackend::changed);
    connect(&m_backend, &Backend::statusChanged, this, &PanelBackend::changed);
    connect(&m_backend, &Backend::applicationsChanged, this, &PanelBackend::applicationsChanged);
    connect(&m_backend, &Backend::embeddedAppRequested, this, &PanelBackend::embeddedAppRequested);
    connect(&m_backend, &Backend::activationFailed, this, &PanelBackend::activationFailed);
    connect(&m_backend, &Backend::jarvisPageRequested, this, &PanelBackend::jarvisPageRequested);
}
bool PanelBackend::supportsPanelWindow(QObject *window) const
{
    if (!window) return false;
    const int index = window->metaObject()->indexOfProperty("thickness");
    return index >= 0 && window->metaObject()->property(index).isWritable()
        && window->property("thickness").toInt() >= 16
        && window->property("thickness").toInt() <= 4096;
}
