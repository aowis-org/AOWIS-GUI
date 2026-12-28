#include "drainage/storm_inspector_dock.h"

#include "common/_sizes.h"
#include "config/live_ui_text.h"
#include "config/shortcut_registry.h"
#include "drainage/storm_inspector.h"
#include "drainage/storm_store.h"

#include <QCloseEvent>

#include <functional>

StormInspectorDock::StormInspectorDock(StormInspector *inspector, StormStore *storms, QWidget *parent)
    : QDockWidget(parent), storms(storms)
{
    setObjectName(QStringLiteral("stormInspectorDock"));
    const std::function<void()> refresh = [this]
    {
        const QString shortcut = guiShortcutPresentation(GuiShortcutId::SidebarToggle);
        setWindowTitle(LiveUiText::translate(QT_TRANSLATE_NOOP("LiveUiText", "Storm Inspector  |  [%1] Toggle sidebar")).arg(shortcut));
        setToolTip(LiveUiText::translate(QT_TRANSLATE_NOOP("LiveUiText", "Press %1 to show or hide the right sidebar.")).arg(shortcut));
    };
    LiveUiText::bind(this, refresh);
    connect(&guiShortcutRegistry(), &GuiShortcutRegistry::shortcutChanged, this, [refresh](GuiShortcutId id)
    {
        if (id == GuiShortcutId::SidebarToggle)
            refresh();
    });
    setMinimumWidth(Sizes::SidebarRightWidth);
    setMaximumWidth(Sizes::SidebarRightWidth);
    setAllowedAreas(Qt::RightDockWidgetArea);
    setFeatures(QDockWidget::DockWidgetClosable | QDockWidget::DockWidgetMovable
                | QDockWidget::DockWidgetFloatable);
    setWidget(inspector);
    inspector->show();
    connect(storms, &StormStore::changed, this, &StormInspectorDock::updateVisibility);
    setVisible(false);
}

bool StormInspectorDock::shouldBeVisible() const
{
    return this->drainage_active && !this->closed && !this->storms->selectedId().isEmpty();
}

void StormInspectorDock::setDrainageActive(bool active)
{
    this->drainage_active = active;
    updateVisibility();
}

void StormInspectorDock::reveal()
{
    this->closed = false;
    updateVisibility();
    if (shouldBeVisible())
    {
        setVisible(true);
        raise();
    }
}

void StormInspectorDock::closeEvent(QCloseEvent *event)
{
    this->closed = true;
    this->wanted = false;
    QDockWidget::closeEvent(event);
}

void StormInspectorDock::updateVisibility()
{
    if (this->wanted == shouldBeVisible())
        return;
    this->wanted = shouldBeVisible();
    setVisible(this->wanted);
}
