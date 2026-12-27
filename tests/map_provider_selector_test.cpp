#include "map/core/map_provider_selector.h"

#include "config/shortcut_registry.h"
#include "map/core/gui_available_map_provider_directory.h"
#include "map/core/map_model.h"

#include <QApplication>
#include <QKeyEvent>
#include <QShortcut>
#include <QStackedWidget>

#include <cstdio>

namespace
{
bool require(bool condition, const char *reason)
{
    if (!condition)
        std::fprintf(stderr, "FAILED: %s\n", reason);
    return condition;
}

QKeyEvent keyPress(GuiShortcutId id, bool auto_repeat = false)
{
    const QKeyCombination keys = guiShortcutRegistry().keySequence(id)[0];
    return QKeyEvent(QEvent::KeyPress, keys.key(), keys.keyboardModifiers(), QString(), auto_repeat);
}

QShortcut *shortcutFor(const MapProviderSelector &selector, GuiShortcutId id)
{
    for (QShortcut *shortcut : selector.findChildren<QShortcut *>())
        if (shortcut->key() == guiShortcutRegistry().keySequence(id))
            return shortcut;
    return nullptr;
}
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    MapProviderCatalog local;
    MapInheritedProviderClient inherited;
    GuiAvailableMapProviderDirectory directory(local, inherited);
    MapModel model(&directory);

    // Two map modes: one page each in the sidebar stack, on one shared model.
    QStackedWidget sidebar;
    MapProviderSelector *monitor = new MapProviderSelector(&model, &directory);
    MapProviderSelector *editor = new MapProviderSelector(&model, &directory);
    sidebar.addWidget(monitor);
    sidebar.addWidget(editor);
    sidebar.show();

    int enabled_count = 0;
    for (const MapProviderEntry &entry : directory.providers())
        enabled_count += entry.enabled ? 1 : 0;
    if (!require(enabled_count > 1 && monitor->count() == enabled_count
                     && editor->count() == enabled_count,
                 "every selector lists all enabled providers")) return 1;
    if (!require(monitor->currentData().toString() == model.providerId(),
                 "the active provider is selected")) return 1;

    int requests = 0;
    int shortcuts = 0;
    QObject::connect(editor, &MapProviderSelector::selectionRequested, &app, [&requests] { ++requests; });
    QObject::connect(editor, &MapProviderSelector::shortcutActivated, &app, [&shortcuts] { ++shortcuts; });

    // Choosing in one mode is visible in the others.
    const int other = editor->currentIndex() == 0 ? 1 : 0;
    editor->setCurrentIndex(other);
    emit editor->activated(other);
    if (!require(model.providerId() == editor->itemData(other).toString()
                     && monitor->currentIndex() == other,
                 "a choice reaches the model and the other selectors")) return 1;
    if (!require(requests == 1 && shortcuts == 0,
                 "a choice in the list leaves the keyboard focus alone")) return 1;

    // Keys: a preset the catalog offers, and not the active one.
    const QString osm = QStringLiteral("0381bc44-67e9-5af9-aeb0-023ccba36658");
    const QString topo = QStringLiteral("178a60e6-178a-507b-af86-f45427150986");
    if (!require(editor->findData(osm) >= 0 && editor->findData(topo) >= 0,
                 "the built-in catalog offers the presets")) return 1;
    model.setProviderId(topo);
    QKeyEvent repeated = keyPress(GuiShortcutId::MapProviderOpenStreetMap, true);
    if (!require(!editor->triggerShortcut(&repeated) && model.providerId() == topo,
                 "auto-repeat is ignored")) return 1;
    QKeyEvent pressed = keyPress(GuiShortcutId::MapProviderOpenStreetMap);
    if (!require(editor->triggerShortcut(&pressed) && model.providerId() == osm
                     && monitor->currentData().toString() == osm && shortcuts == 1,
                 "a forwarded key selects its provider")) return 1;
    QKeyEvent unrelated(QEvent::KeyPress, Qt::Key_Q, Qt::NoModifier);
    if (!require(!editor->triggerShortcut(&unrelated), "other keys pass through")) return 1;

    // Only the shown page may answer a key: Qt skips hidden widgets, and two
    // visible owners of one key would make it ambiguous.
    for (int page = 0; page < sidebar.count(); ++page)
    {
        sidebar.setCurrentIndex(page);
        if (!require(monitor->isVisible() == (page == 0) && editor->isVisible() == (page == 1),
                     "one selector is visible per mode")) return 1;
    }
    QShortcut *shortcut = shortcutFor(*editor, GuiShortcutId::MapProviderOpenTopoMap);
    if (!require(shortcut != nullptr && shortcut->isEnabled()
                     && shortcut->context() == Qt::WindowShortcut,
                 "an offered provider has a window shortcut")) return 1;
    emit shortcut->activated();
    if (!require(model.providerId() == topo && shortcuts == 2, "the shortcut selects its provider")) return 1;
    return 0;
}
