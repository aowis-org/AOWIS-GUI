#include "map/core/map_provider_selector.h"

#include "config/controller_bindings.h"

#include "config/shortcut_registry.h"
#include "map/core/gui_available_map_provider_directory.h"
#include "map/core/map_model.h"

#include <QEvent>
#include <QKeyEvent>
#include <QKeySequence>
#include <QMenu>
#include <QShortcut>
#include <QSignalBlocker>
#include <QStringList>

#include <iterator>

#ifdef Q_OS_WASM
#include "widgets/wasm_popup_menu.h"
#endif

namespace
{
struct ProviderPreset
{
    GuiShortcutId shortcut;
    // Provider UUID, not Render's legacy four-element MapProvider enum.
    // Custom provider identities stay unaffected.
    const char *provider_id;
};

// Shortcut slot and drop-down order.
constexpr ProviderPreset Presets[] = {
    {GuiShortcutId::MapProviderGoogleSatellite, GuiAvailableMapProviderDirectory::DefaultProviderId},
    {GuiShortcutId::MapProviderOpenStreetMap, "0381bc44-67e9-5af9-aeb0-023ccba36658"},
    {GuiShortcutId::MapProviderOpenTopoMap, "178a60e6-178a-507b-af86-f45427150986"},
    {GuiShortcutId::MapProviderCycloOsm, "49bda1b9-15aa-55e6-8933-2172c785e775"},
    {GuiShortcutId::MapProviderArcGisSat, "a0d790c2-f231-55fd-b95e-23c9bd6cb3fc"}
};

bool isPreset(const QString &provider_id)
{
    for (const ProviderPreset &preset : Presets)
        if (provider_id == QLatin1String(preset.provider_id))
            return true;
    return false;
}
}

MapProviderSelector::MapProviderSelector(MapModel *map_model, GuiAvailableMapProviderDirectory *directory,
                                         QWidget *parent)
    : QComboBox(parent), map_model(map_model), directory(directory)
{
    static_assert(std::size(Presets) == ShortcutCount);
    setObjectName(QStringLiteral("mapProviderSelector"));
    // A long provider name must not widen the sidebar.
    setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setContextMenuPolicy(Qt::CustomContextMenu);
    connect(this, &QWidget::customContextMenuRequested, this, &MapProviderSelector::showShortcutMenu);

    for (int index = 0; index < ShortcutCount; ++index)
    {
        this->shortcuts[index] = new QShortcut(this);
        this->shortcuts[index]->setContext(Qt::WindowShortcut);
        connect(this->shortcuts[index], &QShortcut::activated, this,
                [this, index] { selectByShortcut(index); });
    }
    connect(&guiShortcutRegistry(), &GuiShortcutRegistry::shortcutChanged,
            this, [this](GuiShortcutId) { refreshShortcuts(); });
    connect(&guiControllerBindings(), &GuiControllerBindings::triggered, this, [this](const GuiControllerAction &action)
    {
        for (int index = 0; isVisible() && isEnabled() && index < ShortcutCount; ++index)
            if (action == GuiControllerAction(Presets[index].shortcut) && findData(QString::fromLatin1(Presets[index].provider_id)) >= 0)
                selectByShortcut(index);
    });
    connect(this, &QComboBox::activated, this, [this](int index)
    {
        if (index < 0)
            return;
        emit selectionRequested();
        this->map_model->setProviderId(itemData(index).toString());
    });
    connect(this->directory, &GuiAvailableMapProviderDirectory::catalogChanged,
            this, &MapProviderSelector::refreshChoices);
    connect(this->map_model, &MapModel::providerIdChanged,
            this, [this](const QString &) { refreshChoices(); });
    refreshChoices();
}

bool MapProviderSelector::triggerShortcut(const QKeyEvent *event)
{
    if (event == nullptr || event->isAutoRepeat() || !isEnabled())
        return false;
    const QKeySequence pressed(event->keyCombination());
    for (int index = 0; index < ShortcutCount; ++index)
    {
        if (!this->shortcuts[index]->isEnabled()
            || this->shortcuts[index]->key().matches(pressed) != QKeySequence::ExactMatch)
            continue;
        selectByShortcut(index);
        return true;
    }
    return false;
}

void MapProviderSelector::changeEvent(QEvent *event)
{
    QComboBox::changeEvent(event);
    if (event->type() == QEvent::LanguageChange)
        refreshChoices();
}

void MapProviderSelector::selectByShortcut(int index)
{
    emit selectionRequested();
    this->map_model->setProviderId(QString::fromLatin1(Presets[index].provider_id));
    emit shortcutActivated();
}

void MapProviderSelector::refreshChoices()
{
    const QSignalBlocker blocker(this);
    clear();
    const auto addProvider = [this](const MapProviderEntry &entry)
    {
        addItem(entry.name, entry.id);
        setItemData(count() - 1, this->directory->isInherited(entry.id)
            ? tr("Inherited from MAP upstream: %1").arg(this->directory->upstreams(entry.id).join(", "))
            : entry.name, Qt::ToolTipRole);
    };
    // Keep the presets in shortcut order regardless of a previously saved
    // MAP catalog's order. All additional providers follow.
    for (const ProviderPreset &preset : Presets)
    {
        const MapProviderEntry *entry = this->directory->provider(QString::fromLatin1(preset.provider_id));
        if (entry != nullptr && entry->enabled)
            addProvider(*entry);
    }
    for (const MapProviderEntry &entry : this->directory->providers())
        if (entry.enabled && !isPreset(entry.id))
            addProvider(entry);
    setCurrentIndex(findData(this->map_model->providerId()));
    refreshShortcuts();
}

void MapProviderSelector::refreshShortcuts()
{
    QStringList lines;
    for (int index = 0; index < ShortcutCount; ++index)
    {
        const GuiShortcutId shortcut_id = Presets[index].shortcut;
        QShortcut *shortcut = this->shortcuts[index];
        shortcut->setKey(guiShortcutRegistry().keySequence(shortcut_id));
        const int item = findData(QString::fromLatin1(Presets[index].provider_id));
        shortcut->setEnabled(item >= 0 && !shortcut->key().isEmpty());
        if (item < 0)
            continue;
        const QString hotkey = guiShortcutPresentation(shortcut_id);
        setItemData(item, tr("%1\nKeyboard shortcut: %2").arg(itemText(item), hotkey), Qt::ToolTipRole);
        lines.append(QStringLiteral("%1: %2").arg(hotkey, itemText(item)));
    }
    setToolTip(tr("Select a map layer advertised by the server."
        "\nKeyboard shortcuts:\n%1\nRight-click to edit shortcuts.").arg(lines.join(QLatin1Char('\n'))));
}

void MapProviderSelector::showShortcutMenu(const QPoint &position)
{
#ifdef Q_OS_WASM
    WasmPopupMenu *menu = new WasmPopupMenu(this);
    menu->setDeleteOnClose(true);
#else
    QMenu *menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
#endif
    for (int index = 0; index < ShortcutCount; ++index)
    {
        const GuiShortcutId shortcut_id = Presets[index].shortcut;
        const MapProviderEntry *provider =
            this->directory->provider(QString::fromLatin1(Presets[index].provider_id));
        const QString name = provider == nullptr
            ? tr("Map provider %1").arg(index + 1) : provider->name;
        const QString text = tr("Edit %1 shortcut (%2)…").arg(name, guiShortcutPresentation(shortcut_id));
#ifdef Q_OS_WASM
        menu->addAction(text, [shortcut_id] { guiShortcutRegistry().requestEdit(shortcut_id); });
#else
        QAction *action = menu->addAction(text);
        connect(action, &QAction::triggered, this,
                [shortcut_id] { guiShortcutRegistry().requestEdit(shortcut_id); });
#endif
    }
    menu->popup(mapToGlobal(position));
}
