#include "config/controller_bindings.h"
#include "config/gui_preferences.h"
#include "settings/controller_input_edit.h"
#include "settings/keyboard_shortcuts_settings_widget.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QJsonObject>
#include <QKeyEvent>
#include <QPushButton>
#include <QShortcut>
#include <QTemporaryDir>
#include <QToolButton>

#include <cmath>
#include <cstdio>
#include <functional>

#ifdef AOWIS_HAS_GAMEPAD
#define SDL_MAIN_HANDLED
#include <SDL3/SDL.h>
#endif

namespace
{
using Input = GameControllerInput;
using Id = GuiShortcutId;
using Hold = GuiHoldModifierId;
using Camera = GuiCameraControlId;

int failures = 0;
void check(bool ok, const char *what)
{
    if (ok)
        return;
    std::fprintf(stderr, "FAIL: %s\n", what);
    ++failures;
}
bool near(double a, double b)
{
    return std::abs(a - b) < 0.01;
}
GameControllerState with(std::initializer_list<std::pair<Input, double>> values)
{
    GameControllerState state;
    for (const std::pair<Input, double> &value : values)
        state[value.first] = value.second;
    return state;
}
void testSticks(GameController &controller)
{
    controller.setDeadZone(0.2);
    controller.applyState(with({{Input::LeftStickUp, 0.15}}));
    check(controller.value(Input::LeftStickUp) == 0.0 && !controller.active(), "a stick that does not quite centre does nothing");
    controller.applyState(with({{Input::LeftStickUp, 0.58}}));
    check(near(controller.value(Input::LeftStickUp), 0.5), "gradual beyond the dead zone");
    controller.applyState(with({{Input::LeftStickUp, 0.7}, {Input::LeftStickRight, 0.7}}));
    check(near(std::hypot(controller.value(Input::LeftStickUp), controller.value(Input::LeftStickRight)), 1.0), "a full diagonal is not faster");
    controller.applyState(with({{Input::LeftStickUp, 0.9}, {Input::LeftStickRight, 0.1}}));
    check(controller.value(Input::LeftStickRight) > 0.05, "slight changes of direction get through");
    controller.applyState(with({{Input::RightTrigger, 1.0}}));
    check(near(controller.value(Input::RightTrigger), 1.0) && controller.pressed(Input::RightTrigger), "trigger");
    controller.applyState({});
}

void testBindings(GameController &controller, GuiControllerBindings &bindings)
{
    QVector<GuiControllerAction> done;
    const QMetaObject::Connection connection = QObject::connect(&bindings, &GuiControllerBindings::triggered,
        [&done](const GuiControllerAction &action) { done.append(action); });
    const std::function<void(Input)> push = [&](Input input)
    {
        controller.applyState(with({{input, 1.0}}));
        controller.applyState({});
    };
    push(Input::Start);
    check(done == QVector<GuiControllerAction>{Camera::MapStartWalking}, "Start walks on the map");
    done.clear();
    QObject view;
    bindings.setWalking(&view, true);
    push(Input::Start);
    push(Input::South);
    check(done == QVector<GuiControllerAction>{Id::WalkLeave, Id::WalkJump}, "and leaves the first-person view");
    controller.applyState(with({{Input::RightTrigger, 1.0}, {Input::LeftStickLeft, 0.58}}));
    check(near(bindings.value(Id::WalkForward), 1.0) && near(bindings.value(Id::WalkLeft), 0.5), "trigger and stick drive");
    check(bindings.valueOf(Id::WalkForward, [](Input input) { return input == Input::LeftStickUp; }) == 0.0, "told apart");
    check(bindings.value(Id::MapZoomIn) == 0.0 && !bindings.held(Id::MapZoomIn), "nothing of the map on foot");
    QObject other;
    bindings.setWalking(&other, false);
    check(bindings.walking(), "another map does not end it");
    bindings.setWalking(&view, false);
    check(near(bindings.value(Id::MapZoomIn), 1.0) && bindings.value(Id::WalkForward) == 0.0, "the same trigger zooms the map");
    controller.applyState({});

    QString error;
    check(!bindings.setInputs(Id::Fullscreen, {Input::Start}, &error) && !error.isEmpty(), "one meaning on the map");
    check(bindings.setInputs(Id::Fullscreen, {Input::South}, &error), "a button of the first-person view is free there");
    check(!bindings.setInputs(Id::WalkEntrance, {Input::North}, &error), "one meaning on foot");
    check(bindings.setInputs(Id::MapZoomIn, {Input::DpadUp, Input::RightTrigger}, &error)
              && bindings.displayText(Id::MapZoomIn) == QStringLiteral("D-pad ↑ / RT"), "two inputs");
    check(GuiPreferences::value(QStringLiteral("controller_shortcuts"), QStringLiteral("map_zoom_in")).toString()
              == QStringLiteral("DpadUp,RightTrigger"), "stored by name");
    check(bindings.setInputs(Hold::GlobeLook, {}, &error) && bindings.displayText(Hold::GlobeLook).isEmpty(), "none");
    check(bindings.definition(Hold::GlobeOrbit) == nullptr, "the orbit key needs no button");

    QWidget window;
    QShortcut shortcut(&window);
    int activated = 0;
    QObject::connect(&shortcut, &QShortcut::activated, [&activated]() { ++activated; });
    guiControllerActivates(&shortcut, Id::Fullscreen);
    push(Input::South);
    check(activated == 0, "nothing in hidden windows");
    window.show();
    push(Input::South);
    shortcut.setEnabled(false);
    push(Input::South);
    check(activated == 1, "as the keyboard shortcut, if that is enabled");

    bindings.setDeadZone(0.3);
    bindings.setLookSpeed(1.5);
    GuiControllerBindings again(&controller);
    check(again.inputs(Id::Fullscreen) == QVector<Input>{Input::South} && again.inputs(Hold::GlobeLook).isEmpty()
              && near(again.lookSpeed(), 1.5) && near(again.deadZone(), 0.3) && again.inputs(Id::WalkJump) == QVector<Input>{Input::South},
          "kept for the next start");
    bindings.resetAll();
    check(bindings.inputs(Id::Fullscreen).isEmpty() && bindings.inputs(Id::MapZoomIn) == QVector<Input>{Input::RightTrigger}, "reset");

    // No two defaults in each other's way, and every name can be stored.
    for (const GuiControllerDefinition &definition : bindings.definitions())
        for (const Input input : definition.defaults)
            check(bindings.conflictDisplayName(definition.action, input).isEmpty(), definition.config_key.toUtf8().constData());
    for (int i = 0; i < int(GameControllerInputCount); ++i)
        check(GameController::fromConfigName(GameController::configName(Input(i))) == Input(i)
                  && !controller.displayName(Input(i)).isEmpty(), "names");
    QObject::disconnect(connection);
}

void testSettingsPage(GameController &controller, GuiControllerBindings &bindings)
{
    KeyboardShortcutsSettingsWidget page;
    page.resize(1100, 800);
    page.show();
    ControllerInputEdit *fullscreen = nullptr;
    int fields = 0;
    for (ControllerInputEdit *editor : page.findChildren<ControllerInputEdit *>())
    {
        ++fields;
        if (editor->action() == GuiControllerAction(Id::Fullscreen))
            fullscreen = editor;
    }
    check(fields == bindings.definitions().size() && fullscreen != nullptr, "a field for every action");
    if (fullscreen == nullptr)
        return;
    int triggered = 0;
    const QMetaObject::Connection connection = QObject::connect(&bindings, &GuiControllerBindings::triggered, [&triggered]() { ++triggered; });
    QPushButton *const choose = fullscreen->findChild<QPushButton *>();
    choose->click();
    check(controller.capturing(), "waits for the controller");
    controller.applyState(with({{Input::RightStickPress, 1.0}}));
    QCoreApplication::processEvents();
    check(!controller.capturing() && bindings.inputs(Id::Fullscreen) == QVector<Input>{Input::RightStickPress} && triggered == 0,
          "takes the button without performing it");
    controller.applyState({});
    fullscreen->findChildren<QToolButton *>().at(0)->click();
    controller.applyState(with({{Input::DpadRight, 1.0}}));
    QCoreApplication::processEvents();
    controller.applyState({});
    check(bindings.inputs(Id::Fullscreen) == QVector<Input>{Input::RightStickPress, Input::DpadRight}, "a second one");
    choose->click();
    controller.applyState(with({{Input::Start, 1.0}}));
    QCoreApplication::processEvents();
    controller.applyState({});
    check(bindings.inputs(Id::Fullscreen).size() == 2, "not one that is taken");
    if (qEnvironmentVariableIsSet("AOWIS_TEST_PICTURE"))
        page.grab().save(qEnvironmentVariable("AOWIS_TEST_PICTURE"));
    choose->click();
    page.hide();
    check(!controller.capturing(), "never left waiting");
    fullscreen->findChildren<QToolButton *>().at(1)->click();
    check(bindings.inputs(Id::Fullscreen).isEmpty(), "removed");
    QObject::disconnect(connection);
}

#ifdef AOWIS_HAS_GAMEPAD
bool waitFor(const std::function<bool()> &done, int longest_ms = 4000)
{
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < longest_ms)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
    return done();
}

void testDevice(GameController &controller, GuiControllerBindings &bindings)
{
    controller.setConnected(false);
    SDL_VirtualJoystickDesc description;
    SDL_INIT_INTERFACE(&description);
    description.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    description.naxes = SDL_GAMEPAD_AXIS_COUNT;
    description.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    description.name = "Test controller";
    const SDL_JoystickID id = SDL_AttachVirtualJoystick(&description);
    check(id != 0, "virtual controller");
    if (id == 0 || !waitFor([&]() { return controller.connected(); }))
    {
        check(false, "found while running");
        return;
    }
    SDL_Joystick *const joystick = SDL_OpenJoystick(id);
    SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, -32768);
    SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, -32768);
    SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_LEFTY, -32768);
    check(waitFor([&]() { return near(bindings.value(Id::MapPanUp), 1.0); }), "stick up moves the map up");
    check(bindings.value(Id::MapZoomIn) == 0.0 && controller.usedLast(), "triggers rest");
    QKeyEvent key(QEvent::KeyPress, Qt::Key_A, Qt::NoModifier);
    QCoreApplication::sendEvent(qApp, &key);
    check(!controller.usedLast(), "the keyboard was used last");
    int walks = 0;
    const QMetaObject::Connection connection = QObject::connect(&bindings, &GuiControllerBindings::triggered,
        [&walks](const GuiControllerAction &action) { walks += action == GuiControllerAction(Camera::MapStartWalking); });
    SDL_SetJoystickVirtualButton(joystick, SDL_GAMEPAD_BUTTON_START, true);
    check(waitFor([&]() { return walks == 1; }), "a button");
    SDL_SetJoystickVirtualButton(joystick, SDL_GAMEPAD_BUTTON_START, false);
    QObject::disconnect(connection);
    SDL_CloseJoystick(joystick);
    SDL_DetachVirtualJoystick(id);
    check(waitFor([&]() { return !controller.connected(); }) && bindings.value(Id::MapPanUp) == 0.0, "pulled out with the stick pushed");
}
#endif
}

int main(int argc, char **argv)
{
    // Never the settings of whoever runs this.
    QTemporaryDir home;
    qputenv("XDG_CONFIG_HOME", home.path().toUtf8());
    qputenv("XDG_DATA_HOME", home.path().toUtf8());
    qputenv("HOME", home.path().toUtf8());
    QApplication app(argc, argv);
    GameController &controller = gameController();
    GuiControllerBindings &bindings = guiControllerBindings();
    controller.setAlwaysActing(true);
    controller.setConnected(true, QStringLiteral("Test"));
    testSticks(controller);
    testBindings(controller, bindings);
    testSettingsPage(controller, bindings);
#ifdef AOWIS_HAS_GAMEPAD
    testDevice(controller, bindings);
#endif
    if (failures == 0)
        std::puts("Game controller tests passed");
    return failures == 0 ? 0 : 1;
}
