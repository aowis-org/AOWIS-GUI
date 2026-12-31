#include "map/core/map_walking_keys.h"

#include "config/gui_configuration.h"

#include <QKeyEvent>

namespace
{
// Scan code of a digit in the row above the letters, 0 where it is unknown.
// Which character it types depends on the layout and on Shift.
quint32 digitScanCode(int key)
{
    if (key < Qt::Key_0 || key > Qt::Key_9)
        return 0;
    const quint32 place = key == Qt::Key_0 ? 10 : quint32(key - Qt::Key_0);
#if defined(Q_OS_WIN)
    return place + 1;
#elif defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
    return place + 9;
#else
    Q_UNUSED(place)
    return 0;
#endif
}
}

bool mapWalkingKeyMatches(const QKeyEvent &event, GuiShortcutId id)
{
    const GuiShortcutRegistry &registry = guiShortcutRegistry();
    const QKeySequence sequence = registry.keySequence(id);
    if (sequence.count() != 1)
    {
        // There is always a way back.
        return id == GuiShortcutId::WalkLeave && event.key() == Qt::Key_Escape;
    }
    const Qt::Key key = sequence[0].key();
    const quint32 digit = digitScanCode(key);
    // Some layouts and input methods report another key for a letter than the
    // settings page got, but it still types the same.
    const QString typed = event.text();
    const bool same_text = typed.size() == 1 && typed.at(0).isPrint() && key < Qt::Key_Escape
        && typed.at(0).toUpper() == QChar(char16_t(key)).toUpper();
    if (event.key() != key && !same_text && !(key == Qt::Key_Tab && event.key() == Qt::Key_Backtab)
        && !(key == Qt::Key_Return && event.key() == Qt::Key_Enter)
        && (digit == 0 || event.nativeScanCode() != digit))
        return false;
    const Qt::KeyboardModifiers wanted = sequence[0].keyboardModifiers();
    const Qt::KeyboardModifiers held = event.modifiers();
    const Qt::KeyboardModifiers extra = Qt::ShiftModifier | Qt::KeypadModifier | Qt::GroupSwitchModifier
        | registry.holdModifier(GuiHoldModifierId::WalkRun) | registry.holdModifier(GuiHoldModifierId::WalkCrouch);
    return (held & wanted) == wanted && (held & ~(wanted | extra)) == Qt::NoModifier;
}

std::optional<GuiShortcutId> mapWalkingAction(const QKeyEvent &event)
{
    for (const GuiShortcutDefinition &definition : guiShortcutRegistry().definitions())
        if (guiShortcutIsWalking(definition.id) && mapWalkingKeyMatches(event, definition.id))
            return definition.id;
    return std::nullopt;
}

bool mapWalkingRunKey(const QKeyEvent &event)
{
    return event.key() == guiShortcutRegistry().holdModifierKey(GuiHoldModifierId::WalkRun);
}

bool mapWalkingCrouchKey(const QKeyEvent &event)
{
    return event.key() == guiShortcutRegistry().holdModifierKey(GuiHoldModifierId::WalkCrouch);
}
