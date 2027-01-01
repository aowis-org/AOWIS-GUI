#pragma once

#include <QObject>
#include <QString>
#include <QVector>

#include <array>
#include <memory>

class QTimer;

// Everything on a game controller that can be assigned. The directions of a
// stick and the triggers are gradual, the rest is pressed or not. South, east,
// west and north are the four buttons under the right thumb, whatever is
// printed on them.
enum class GameControllerInput
{
    South,
    East,
    West,
    North,
    LeftShoulder,
    RightShoulder,
    LeftTrigger,
    RightTrigger,
    LeftStickUp,
    LeftStickDown,
    LeftStickLeft,
    LeftStickRight,
    LeftStickPress,
    RightStickUp,
    RightStickDown,
    RightStickLeft,
    RightStickRight,
    RightStickPress,
    DpadUp,
    DpadDown,
    DpadLeft,
    DpadRight,
    Back,
    Start,
    Count
};

inline constexpr std::size_t GameControllerInputCount = std::size_t(GameControllerInput::Count);

// How far each is pushed, 0 .. 1, as the device reports it (no dead zone yet).
struct GameControllerState
{
    std::array<double, GameControllerInputCount> values{};

    double &operator[](GameControllerInput input) { return this->values[std::size_t(input)]; }
    double operator[](GameControllerInput input) const { return this->values[std::size_t(input)]; }
};

// What is printed on the buttons.
enum class GameControllerFamily
{
    Xbox,
    PlayStation,
    Nintendo
};

// The connected game controller, if this build supports any (SDL, see
// cmake/aowis_gamepad.cmake). It only acts while the program is in front and no
// dialog or menu is open. GUI thread only.
class GameController : public QObject
{
    Q_OBJECT

public:
    explicit GameController(QObject *parent = nullptr);
    ~GameController() override;

    // Whether this build can use one at all.
    static bool supported();
    bool connected() const { return this->is_connected; }
    QString name() const { return this->controller_name; }
    GameControllerFamily family() const { return this->controller_family; }

    // 0 .. 1 after the dead zone; 0 while it must not act.
    double value(GameControllerInput input) const;
    bool pressed(GameControllerInput input) const;
    // Something is held.
    bool active() const;

    // Share of a stick's way that does nothing, 0 .. 0.5.
    void setDeadZone(double share);
    double deadZone() const { return this->dead_zone; }

    // The next input goes to captured() instead of its function.
    void setCapturing(bool capturing);
    bool capturing() const { return this->is_capturing; }

    // Used last: the controller or keyboard and mouse. The hints follow.
    bool usedLast() const { return this->used_last; }

    // Names for the settings file ("LeftStickUp") and for the user ("Left stick ↑").
    static QString configName(GameControllerInput input);
    static GameControllerInput fromConfigName(const QString &name); // Count: unknown
    QString displayName(GameControllerInput input) const;

    // From the device, and from tests.
    void setConnected(bool connected, const QString &name = {}, GameControllerFamily family = GameControllerFamily::Xbox);
    void applyState(const GameControllerState &state);
    // Tests have no window in front.
    void setAlwaysActing(bool always) { this->always_acting = always; }

signals:
    void connectionChanged();
    // Each time an input goes down (a stick or trigger: past half its way).
    void pushed(GameControllerInput input);
    void captured(GameControllerInput input);
    // Something is held that was not before, or moved.
    void stirred();
    void usedLastChanged(bool controller);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    struct Device;

    bool mayAct() const;
    void poll();
    void setUsedLast(bool controller);

    std::unique_ptr<Device> device;
    QTimer *poll_timer = nullptr;
    GameControllerState state; // after the dead zone
    std::array<bool, GameControllerInputCount> down{};
    QString controller_name;
    GameControllerFamily controller_family = GameControllerFamily::Xbox;
    double dead_zone = 0.15;
    bool is_connected = false;
    bool is_capturing = false;
    bool used_last = false;
    bool always_acting = false;
};

// Created with its first use, after QApplication.
GameController &gameController();
