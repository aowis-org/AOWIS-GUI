#pragma once

#include <QComboBox>

class GuiAvailableMapProviderDirectory;
class MapModel;
class QKeyEvent;
class QKeySequence;
class QPoint;
class QShortcut;

// Drop-down of the available map providers with their keyboard shortcuts.
// Every map mode's sidebar has its own; all of them select on the one shared
// MapModel and follow it. Qt ignores shortcuts of hidden widgets, so only the
// visible sidebar's selector answers a key. When fullscreen hides the sidebar,
// the map forwards its key presses to triggerShortcut().
class MapProviderSelector final : public QComboBox
{
    Q_OBJECT
public:
    MapProviderSelector(MapModel *map_model, GuiAvailableMapProviderDirectory *directory,
                        QWidget *parent = nullptr);

    bool triggerShortcut(const QKeyEvent *event);

signals:
    // The user chose a provider, by list or by key.
    void selectionRequested();
    // The user chose it by key: the owner gives the map the keyboard focus.
    void shortcutActivated();

protected:
    void changeEvent(QEvent *event) override;

private:
    static constexpr int ShortcutCount = 5;

    void refreshChoices();
    void refreshShortcuts();
    void showShortcutMenu(const QPoint &position);
    void selectByShortcut(int index);

    MapModel *map_model = nullptr;
    GuiAvailableMapProviderDirectory *directory = nullptr;
    QShortcut *shortcuts[ShortcutCount] = {};
};
