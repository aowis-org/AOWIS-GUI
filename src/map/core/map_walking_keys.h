#ifndef MAP_WALKING_KEYS_H
#define MAP_WALKING_KEYS_H

#include "config/shortcut_registry.h"

#include <QtGlobal>

#include <optional>

class QKeyEvent;

// Which configured action of the first-person view a key stands for. Held
// modifiers of running and crouching never get in the way, nor does the
// keyboard layout for digits and Tab.
std::optional<GuiShortcutId> mapWalkingAction(const QKeyEvent &event);
bool mapWalkingKeyMatches(const QKeyEvent &event, GuiShortcutId id);
// The keys held for running and crouching.
bool mapWalkingRunKey(const QKeyEvent &event);
bool mapWalkingCrouchKey(const QKeyEvent &event);

#endif // MAP_WALKING_KEYS_H
