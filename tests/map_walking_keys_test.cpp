#include "map/core/map_walking_keys.h"

#include "config/gui_configuration.h"
#include "config/gui_preferences.h"

#include <QApplication>
#include <QJsonObject>
#include <QKeyEvent>
#include <QTemporaryDir>

#include <cstdio>

namespace
{
int failures = 0;
void check(bool ok, const char *what)
{
    if (ok)
        return;
    std::fprintf(stderr, "FAIL: %s\n", what);
    ++failures;
}

std::optional<GuiShortcutId> action(int key, Qt::KeyboardModifiers modifiers = Qt::NoModifier, quint32 scan_code = 0)
{
    return mapWalkingAction(QKeyEvent(QEvent::KeyPress, key, modifiers, scan_code, 0, 0));
}
}

int main(int argc, char **argv)
{
    // Never the settings of whoever runs this.
    QTemporaryDir home;
    qputenv("XDG_CONFIG_HOME", home.path().toUtf8());
    qputenv("XDG_DATA_HOME", home.path().toUtf8());
    qputenv("HOME", home.path().toUtf8());
    QApplication app(argc, argv);
    // Somebody with an AZERTY keyboard has set the map's keys before.
    check(GuiPreferences::update(guiShortcutPreferenceGroup(), QJsonObject{{"map_pan_up", "T"}, {"walk_left", "J"}}), "stored");
    GuiShortcutRegistry &keys = guiShortcutRegistry();
    using Id = GuiShortcutId;

    check(action(Qt::Key_T) == Id::WalkForward && !action(Qt::Key_W), "directions follow the map's keys");
    check(action(Qt::Key_J) == Id::WalkLeft, "unless they are set themselves");
    check(action(Qt::Key_C) == Id::WalkCamera && action(Qt::Key_C, Qt::ShiftModifier) == Id::WalkCamera
              && action(Qt::Key_C, Qt::ControlModifier) == Id::WalkCamera, "also while running and crouching");
    check(!action(Qt::Key_C, Qt::AltModifier), "not with other modifiers");
    check(action(Qt::Key_Tab) == Id::WalkMenu && action(Qt::Key_Backtab, Qt::ShiftModifier) == Id::WalkMenu, "Tab while running");
#ifdef Q_OS_LINUX
    check(action(Qt::Key_At, Qt::ShiftModifier, 11) == Id::WalkEntrance
              && action(Qt::Key_Eacute, Qt::NoModifier, 11) == Id::WalkEntrance, "digits on every layout");
#endif
    check(!action(Qt::Key_Return) && !action(Qt::Key_Enter), "Enter does nothing");

    QString error;
    check(!keys.setShortcut(Id::WalkCamera, QKeySequence(Qt::Key_M), &error) && !error.isEmpty(), "two actions on foot");
    check(!keys.setShortcut(Id::WalkCamera, QKeySequence(Qt::Key_F1), &error), "map providers work there too");
    check(keys.setShortcut(Id::WalkCamera, QKeySequence(Qt::Key_E), &error) && action(Qt::Key_E) == Id::WalkCamera
              && !action(Qt::Key_C), "keys of the map are free on foot");
    check(keys.setShortcut(Id::WalkLeave, QKeySequence(), &error) && action(Qt::Key_Escape) == Id::WalkLeave, "always a way back");
    check(keys.setShortcut(Id::WalkInteract, QKeySequence(Qt::Key_F), &error) && action(Qt::Key_F) == Id::WalkInteract, "a key besides the click");

    check(keys.setShortcut(Id::WalkCamera, QKeySequence(Qt::Key_Adiaeresis), &error) && action(Qt::Key_Adiaeresis) == Id::WalkCamera
              && !action(Qt::Key_E), "letters outside ASCII");
    check(mapWalkingAction(QKeyEvent(QEvent::KeyPress, Qt::Key_unknown, Qt::NoModifier, QStringLiteral("\u00e4"))) == Id::WalkCamera
              && mapWalkingAction(QKeyEvent(QEvent::KeyPress, Qt::Key_Adiaeresis, Qt::GroupSwitchModifier)) == Id::WalkCamera,
          "however the layout reports them");

    using Hold = GuiHoldModifierId;
    check(keys.holdModifier(Hold::WalkRun) == Qt::ShiftModifier, "Shift runs");
    check(!keys.setHoldModifier(Hold::WalkRun, Qt::ControlModifier, &error), "not the key for crouching");
    check(keys.setHoldModifier(Hold::WalkRun, Qt::AltModifier, &error), "the globe's key is free on foot");
    check(!keys.setHoldModifier(Hold::GlobeOrbit, Qt::ShiftModifier, &error), "Shift stays reserved on the globe");
    check(mapWalkingRunKey(QKeyEvent(QEvent::KeyPress, Qt::Key_Alt, Qt::NoModifier))
              && action(Qt::Key_X, Qt::AltModifier) == Id::WalkAllFours, "running with another key");
    keys.resetAllShortcuts();
    check(action(Qt::Key_C) == Id::WalkCamera && action(Qt::Key_W) == Id::WalkForward && !action(Qt::Key_F)
              && keys.holdModifier(Hold::WalkRun) == Qt::ShiftModifier, "reset");
    if (failures == 0)
        std::puts("Walking key tests passed");
    return failures == 0 ? 0 : 1;
}
