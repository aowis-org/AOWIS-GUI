#pragma once

#include "config/shortcut_registry.h"
#include "input/game_controller.h"

#include <QObject>
#include <QString>
#include <QVector>

#include <functional>

class QAbstractButton;
class QShortcut;

// What only the mouse or a fixed key does besides, so it has no keyboard
// shortcut of its own.
enum class GuiCameraControlId
{
    // The map. Turning and tilting only in 3D.
    MapTurnLeft,
    MapTurnRight,
    MapTiltUp,
    MapTiltDown,
    MapFaster,
    MapStartWalking,
    // On foot and in vehicles.
    WalkLookUp,
    WalkLookDown,
    WalkLookLeft,
    WalkLookRight,
    WalkZoom
};

// One row of the settings page that a controller can be used for: a keyboard
// shortcut, a key to hold, or one of the above.
struct GuiControllerAction
{
    enum class Kind
    {
        Shortcut,
        HoldModifier,
        Camera
    };
    Kind kind = Kind::Shortcut;
    int id = 0;

    GuiControllerAction() = default;
    GuiControllerAction(GuiShortcutId id) : kind(Kind::Shortcut), id(int(id)) {}
    GuiControllerAction(GuiHoldModifierId id) : kind(Kind::HoldModifier), id(int(id)) {}
    GuiControllerAction(GuiCameraControlId id) : kind(Kind::Camera), id(int(id)) {}
    bool operator==(const GuiControllerAction &) const = default;
};

struct GuiControllerDefinition
{
    GuiControllerAction action;
    QString config_key;
    QString display_name; // context GuiShortcuts
    // Of the first-person view; the same button may do something else on the map.
    bool walking = false;
    QVector<GameControllerInput> defaults;
    // Only Kind::Camera: where it is listed, and what does it without controller.
    QString category;
    QString scope;
    QString other_input;
};

// Which inputs of a game controller do what, in the preferences group
// "controller_shortcuts". Several inputs may do the same, for example a stick
// for walking and a trigger for the throttle, and every action may have none.
class GuiControllerBindings : public QObject
{
    Q_OBJECT

public:
    static constexpr int MaximumInputs = 2;
    static constexpr double SlowestLook = 0.25, FastestLook = 3.0;

    explicit GuiControllerBindings(GameController *controller, QObject *parent = nullptr);

    const QVector<GuiControllerDefinition> &definitions() const { return this->all; }
    const GuiControllerDefinition *definition(const GuiControllerAction &action) const;
    QVector<GameControllerInput> inputs(const GuiControllerAction &action) const;
    // "Left stick ↑ / RT"; empty without any.
    QString displayText(const GuiControllerAction &action) const;
    QString displayText(const QVector<GameControllerInput> &inputs) const;
    // The action that has this input already, where both can be meant.
    QString conflictDisplayName(const GuiControllerAction &action, GameControllerInput input) const;

    bool setInputs(const GuiControllerAction &action, const QVector<GameControllerInput> &inputs, QString *error_message = nullptr);
    bool reset(const GuiControllerAction &action, QString *error_message = nullptr);
    void resetAll();

    double lookSpeed() const { return this->look_speed; }
    bool setLookSpeed(double factor);
    double deadZone() const { return this->controller->deadZone(); }
    bool setDeadZone(double share);

    // How far its inputs are pushed, 0 .. 1, and whether that counts as held.
    double value(const GuiControllerAction &action) const;
    bool held(const GuiControllerAction &action) const;
    // Held by this kind of input only, e.g. a stick.
    double valueOf(const GuiControllerAction &action, const std::function<bool(GameControllerInput)> &which) const;

    // While the first-person view is on, its actions have the controller.
    void setWalking(const QObject *view, bool walking);
    bool walking() const { return this->walking_view != nullptr; }

signals:
    void bindingsChanged();
    // An input of this action went down.
    void triggered(const GuiControllerAction &action);

private:
    int indexOf(const GuiControllerAction &action) const;
    void dispatch(GameControllerInput input);

    GameController *controller = nullptr;
    QVector<GuiControllerDefinition> all;
    QVector<QVector<GameControllerInput>> chosen;
    const QObject *walking_view = nullptr;
    double look_speed = 1.0;
};

GuiControllerBindings &guiControllerBindings();

// The same as the keyboard shortcut, when it is enabled and its widget is shown.
void guiControllerActivates(QShortcut *shortcut, GuiShortcutId id);
void guiControllerClicks(QAbstractButton *button, GuiShortcutId id);
