#include "input/game_controller.h"

#include <QApplication>
#include <QEvent>
#include <QPointer>
#include <QTimer>

#include <algorithm>
#include <cmath>

#ifdef AOWIS_HAS_GAMEPAD
#define SDL_MAIN_HANDLED
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#endif

namespace
{
using Input = GameControllerInput;

constexpr int PollMs = 8;
constexpr int SearchMs = 1000;
// A stick or trigger counts as pressed from here on, and as released again below.
constexpr double PressedFrom = 0.5;
constexpr double ReleasedBelow = 0.35;
// The last bit of the way: many sticks do not quite reach their end.
constexpr double FullFrom = 0.96;
constexpr double TriggerDeadZone = 0.05;

struct InputName
{
    Input input;
    const char *name;
};
constexpr InputName InputNames[] = {
    {Input::South, "South"}, {Input::East, "East"}, {Input::West, "West"}, {Input::North, "North"},
    {Input::LeftShoulder, "LeftShoulder"}, {Input::RightShoulder, "RightShoulder"},
    {Input::LeftTrigger, "LeftTrigger"}, {Input::RightTrigger, "RightTrigger"},
    {Input::LeftStickUp, "LeftStickUp"}, {Input::LeftStickDown, "LeftStickDown"},
    {Input::LeftStickLeft, "LeftStickLeft"}, {Input::LeftStickRight, "LeftStickRight"},
    {Input::LeftStickPress, "LeftStickPress"},
    {Input::RightStickUp, "RightStickUp"}, {Input::RightStickDown, "RightStickDown"},
    {Input::RightStickLeft, "RightStickLeft"}, {Input::RightStickRight, "RightStickRight"},
    {Input::RightStickPress, "RightStickPress"},
    {Input::DpadUp, "DpadUp"}, {Input::DpadDown, "DpadDown"}, {Input::DpadLeft, "DpadLeft"}, {Input::DpadRight, "DpadRight"},
    {Input::Back, "Back"}, {Input::Start, "Start"},
};
static_assert(std::size(InputNames) == GameControllerInputCount);

// Both directions of both axes of a stick together, so that a diagonal is not
// eaten up axis by axis.
void applyStickDeadZone(GameControllerState &state, Input up, Input down, Input left, Input right, double dead_zone)
{
    const double x = state[right] - state[left];
    const double y = state[up] - state[down];
    const double length = std::hypot(x, y);
    const double scaled = std::clamp((length - dead_zone) / (FullFrom - dead_zone), 0.0, 1.0);
    const double share = length > 1e-6 ? scaled / length : 0.0;
    state[right] = std::max(0.0, x * share);
    state[left] = std::max(0.0, -x * share);
    state[up] = std::max(0.0, y * share);
    state[down] = std::max(0.0, -y * share);
}
}

#ifdef AOWIS_HAS_GAMEPAD
// All SDL is in here. It neither opens windows nor sees Qt's events.
struct GameController::Device
{
    bool started = false;
    SDL_Gamepad *pad = nullptr;

    Device()
    {
        // Ctrl+C and the like stay with the program; SDL has no window of ours
        // that could be in front.
        SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");
        SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
        SDL_SetMainReady();
        this->started = SDL_InitSubSystem(SDL_INIT_GAMEPAD);
        if (!this->started)
        {
            qWarning("Game controllers are not available: %s", SDL_GetError());
            return;
        }
        // The state is read directly.
        SDL_SetGamepadEventsEnabled(false);
        SDL_SetJoystickEventsEnabled(false);
    }
    ~Device()
    {
        if (this->pad != nullptr)
            SDL_CloseGamepad(this->pad);
        if (this->started)
            SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
    }

    static double axis(SDL_Gamepad *pad, SDL_GamepadAxis axis)
    {
        return std::clamp(double(SDL_GetGamepadAxis(pad, axis)) / 32767.0, -1.0, 1.0);
    }
    static GameControllerState read(SDL_Gamepad *pad)
    {
        GameControllerState state;
        struct Button
        {
            Input input;
            SDL_GamepadButton button;
        };
        constexpr Button buttons[] = {
            {Input::South, SDL_GAMEPAD_BUTTON_SOUTH}, {Input::East, SDL_GAMEPAD_BUTTON_EAST},
            {Input::West, SDL_GAMEPAD_BUTTON_WEST}, {Input::North, SDL_GAMEPAD_BUTTON_NORTH},
            {Input::LeftShoulder, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER}, {Input::RightShoulder, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER},
            {Input::LeftStickPress, SDL_GAMEPAD_BUTTON_LEFT_STICK}, {Input::RightStickPress, SDL_GAMEPAD_BUTTON_RIGHT_STICK},
            {Input::DpadUp, SDL_GAMEPAD_BUTTON_DPAD_UP}, {Input::DpadDown, SDL_GAMEPAD_BUTTON_DPAD_DOWN},
            {Input::DpadLeft, SDL_GAMEPAD_BUTTON_DPAD_LEFT}, {Input::DpadRight, SDL_GAMEPAD_BUTTON_DPAD_RIGHT},
            {Input::Back, SDL_GAMEPAD_BUTTON_BACK}, {Input::Start, SDL_GAMEPAD_BUTTON_START},
        };
        for (const Button &button : buttons)
            state[button.input] = SDL_GetGamepadButton(pad, button.button) ? 1.0 : 0.0;
        state[Input::LeftTrigger] = std::max(0.0, axis(pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER));
        state[Input::RightTrigger] = std::max(0.0, axis(pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER));
        const double left_x = axis(pad, SDL_GAMEPAD_AXIS_LEFTX), left_y = axis(pad, SDL_GAMEPAD_AXIS_LEFTY);
        const double right_x = axis(pad, SDL_GAMEPAD_AXIS_RIGHTX), right_y = axis(pad, SDL_GAMEPAD_AXIS_RIGHTY);
        state[Input::LeftStickLeft] = std::max(0.0, -left_x);
        state[Input::LeftStickRight] = std::max(0.0, left_x);
        state[Input::LeftStickUp] = std::max(0.0, -left_y);
        state[Input::LeftStickDown] = std::max(0.0, left_y);
        state[Input::RightStickLeft] = std::max(0.0, -right_x);
        state[Input::RightStickRight] = std::max(0.0, right_x);
        state[Input::RightStickUp] = std::max(0.0, -right_y);
        state[Input::RightStickDown] = std::max(0.0, right_y);
        return state;
    }
    static GameControllerFamily familyOf(SDL_Gamepad *pad)
    {
        switch (SDL_GetGamepadButtonLabel(pad, SDL_GAMEPAD_BUTTON_SOUTH))
        {
            case SDL_GAMEPAD_BUTTON_LABEL_CROSS: return GameControllerFamily::PlayStation;
            case SDL_GAMEPAD_BUTTON_LABEL_B: return GameControllerFamily::Nintendo;
            default: return GameControllerFamily::Xbox;
        }
    }
};
#else
struct GameController::Device
{
};
#endif

GameController::GameController(QObject *parent)
    : QObject(parent)
{
    this->poll_timer = new QTimer(this);
    connect(this->poll_timer, &QTimer::timeout, this, &GameController::poll);
#ifdef AOWIS_HAS_GAMEPAD
    this->device = std::make_unique<Device>();
    if (this->device->started)
    {
        this->poll_timer->setTimerType(Qt::PreciseTimer);
        this->poll_timer->start(SearchMs);
        QTimer::singleShot(0, this, &GameController::poll);
    }
#endif
    if (qApp != nullptr)
        qApp->installEventFilter(this);
}

GameController::~GameController() = default;

bool GameController::supported()
{
#ifdef AOWIS_HAS_GAMEPAD
    return true;
#else
    return false;
#endif
}

void GameController::poll()
{
#ifdef AOWIS_HAS_GAMEPAD
    if (!this->device || !this->device->started)
        return;
    SDL_UpdateGamepads();
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    Device &own = *this->device;
    if (own.pad != nullptr && !SDL_GamepadConnected(own.pad))
    {
        SDL_CloseGamepad(own.pad);
        own.pad = nullptr;
        applyState({});
        setConnected(false);
        this->poll_timer->setInterval(SearchMs);
    }
    if (own.pad == nullptr)
    {
        int count = 0;
        SDL_JoystickID *const ids = SDL_GetGamepads(&count);
        for (int i = 0; ids != nullptr && i < count && own.pad == nullptr; ++i)
            own.pad = SDL_OpenGamepad(ids[i]);
        SDL_free(ids);
        if (own.pad == nullptr)
            return;
        setConnected(true, QString::fromUtf8(SDL_GetGamepadName(own.pad)), Device::familyOf(own.pad));
        this->poll_timer->setInterval(PollMs);
    }
    applyState(Device::read(own.pad));
#endif
}

bool GameController::mayAct() const
{
    if (this->always_acting)
        return true;
    return QGuiApplication::applicationState() == Qt::ApplicationActive
        && QApplication::activeModalWidget() == nullptr && QApplication::activePopupWidget() == nullptr;
}

double GameController::value(GameControllerInput input) const
{
    if (input == Input::Count || this->is_capturing || !this->is_connected || !mayAct())
        return 0.0;
    return this->state[input];
}

bool GameController::pressed(GameControllerInput input) const
{
    return value(input) > 0.0 && this->down[std::size_t(input)];
}

bool GameController::active() const
{
    return this->is_connected && !this->is_capturing && mayAct()
        && std::any_of(this->state.values.begin(), this->state.values.end(), [](double value) { return value > 0.0; });
}

void GameController::setDeadZone(double share)
{
    if (std::isfinite(share))
        this->dead_zone = std::clamp(share, 0.0, 0.5);
}

void GameController::setCapturing(bool capturing)
{
    this->is_capturing = capturing;
}

void GameController::setConnected(bool connected, const QString &name, GameControllerFamily family)
{
    if (this->is_connected == connected && this->controller_name == name && this->controller_family == family)
        return;
    this->is_connected = connected;
    this->controller_name = connected ? name : QString();
    if (connected)
        this->controller_family = family;
    else
        setUsedLast(false);
    emit connectionChanged();
}

void GameController::applyState(const GameControllerState &raw)
{
    GameControllerState next = raw;
    applyStickDeadZone(next, Input::LeftStickUp, Input::LeftStickDown, Input::LeftStickLeft, Input::LeftStickRight, this->dead_zone);
    applyStickDeadZone(next, Input::RightStickUp, Input::RightStickDown, Input::RightStickLeft, Input::RightStickRight, this->dead_zone);
    for (const Input trigger : {Input::LeftTrigger, Input::RightTrigger})
        next[trigger] = std::clamp((next[trigger] - TriggerDeadZone) / (FullFrom - TriggerDeadZone), 0.0, 1.0);

    const bool changed = next.values != this->state.values;
    this->state = next;
    QVector<Input> pushed_now;
    for (std::size_t i = 0; i < GameControllerInputCount; ++i)
    {
        const bool now = next.values[i] > (this->down[i] ? ReleasedBelow : PressedFrom);
        if (now && !this->down[i])
            pushed_now.append(Input(i));
        this->down[i] = now;
    }
    if (!changed || !mayAct())
        return;
    if (this->is_capturing)
    {
        if (!pushed_now.isEmpty())
            emit captured(pushed_now.constFirst());
        return;
    }
    if (std::any_of(next.values.begin(), next.values.end(), [](double value) { return value > 0.0; }))
    {
        setUsedLast(true);
        emit stirred();
    }
    for (const Input input : pushed_now)
        emit pushed(input);
}

void GameController::setUsedLast(bool controller)
{
    if (this->used_last == controller)
        return;
    this->used_last = controller;
    emit usedLastChanged(controller);
}

bool GameController::eventFilter(QObject *watched, QEvent *event)
{
    if (this->used_last && (event->type() == QEvent::KeyPress || event->type() == QEvent::MouseButtonPress))
        setUsedLast(false);
    return QObject::eventFilter(watched, event);
}

QString GameController::configName(GameControllerInput input)
{
    for (const InputName &entry : InputNames)
        if (entry.input == input)
            return QString::fromLatin1(entry.name);
    return QString();
}

GameControllerInput GameController::fromConfigName(const QString &name)
{
    for (const InputName &entry : InputNames)
        if (name.compare(QLatin1String(entry.name), Qt::CaseInsensitive) == 0)
            return entry.input;
    return Input::Count;
}

QString GameController::displayName(GameControllerInput input) const
{
    const bool sony = this->controller_family == GameControllerFamily::PlayStation;
    const bool nintendo = this->controller_family == GameControllerFamily::Nintendo;
    switch (input)
    {
        case Input::South: return sony ? QStringLiteral("✕") : nintendo ? QStringLiteral("B") : QStringLiteral("A");
        case Input::East: return sony ? QStringLiteral("○") : nintendo ? QStringLiteral("A") : QStringLiteral("B");
        case Input::West: return sony ? QStringLiteral("□") : nintendo ? QStringLiteral("Y") : QStringLiteral("X");
        case Input::North: return sony ? QStringLiteral("△") : nintendo ? QStringLiteral("X") : QStringLiteral("Y");
        case Input::LeftShoulder: return sony ? QStringLiteral("L1") : nintendo ? QStringLiteral("L") : QStringLiteral("LB");
        case Input::RightShoulder: return sony ? QStringLiteral("R1") : nintendo ? QStringLiteral("R") : QStringLiteral("RB");
        case Input::LeftTrigger: return sony ? QStringLiteral("L2") : nintendo ? QStringLiteral("ZL") : QStringLiteral("LT");
        case Input::RightTrigger: return sony ? QStringLiteral("R2") : nintendo ? QStringLiteral("ZR") : QStringLiteral("RT");
        case Input::LeftStickUp: return tr("Left stick %1").arg(QStringLiteral("↑"));
        case Input::LeftStickDown: return tr("Left stick %1").arg(QStringLiteral("↓"));
        case Input::LeftStickLeft: return tr("Left stick %1").arg(QStringLiteral("←"));
        case Input::LeftStickRight: return tr("Left stick %1").arg(QStringLiteral("→"));
        case Input::LeftStickPress: return tr("Press left stick");
        case Input::RightStickUp: return tr("Right stick %1").arg(QStringLiteral("↑"));
        case Input::RightStickDown: return tr("Right stick %1").arg(QStringLiteral("↓"));
        case Input::RightStickLeft: return tr("Right stick %1").arg(QStringLiteral("←"));
        case Input::RightStickRight: return tr("Right stick %1").arg(QStringLiteral("→"));
        case Input::RightStickPress: return tr("Press right stick");
        case Input::DpadUp: return tr("D-pad %1").arg(QStringLiteral("↑"));
        case Input::DpadDown: return tr("D-pad %1").arg(QStringLiteral("↓"));
        case Input::DpadLeft: return tr("D-pad %1").arg(QStringLiteral("←"));
        case Input::DpadRight: return tr("D-pad %1").arg(QStringLiteral("→"));
        case Input::Back: return sony ? tr("Create") : nintendo ? QStringLiteral("−") : tr("View");
        case Input::Start: return sony ? tr("Options") : nintendo ? QStringLiteral("+") : tr("Menu");
        case Input::Count: break;
    }
    return QString();
}

GameController &gameController()
{
    static QPointer<GameController> controller;
    if (!controller)
        controller = new GameController(qApp);
    return *controller;
}
