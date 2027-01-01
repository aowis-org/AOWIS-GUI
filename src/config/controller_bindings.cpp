#include "config/controller_bindings.h"

#include "config/gui_preferences.h"

#include <QAbstractButton>
#include <QApplication>
#include <QJsonObject>
#include <QPointer>
#include <QShortcut>
#include <QStringList>
#include <QWidget>

#include <algorithm>
#include <cmath>

namespace
{
using Input = GameControllerInput;
using Camera = GuiCameraControlId;

constexpr const char *PreferenceGroup = "controller_shortcuts";
constexpr const char *LookSpeedKey = "look_speed";
constexpr const char *DeadZoneKey = "dead_zone";

QVector<Input> defaultInputs(GuiShortcutId id)
{
    switch (id)
    {
        case GuiShortcutId::MapZoomIn: return {Input::RightTrigger};
        case GuiShortcutId::MapZoomOut: return {Input::LeftTrigger};
        case GuiShortcutId::MapPanUp: return {Input::LeftStickUp};
        case GuiShortcutId::MapPanDown: return {Input::LeftStickDown};
        case GuiShortcutId::MapPanLeft: return {Input::LeftStickLeft};
        case GuiShortcutId::MapPanRight: return {Input::LeftStickRight};
        // The stick walks, the triggers are throttle and brake.
        case GuiShortcutId::WalkForward: return {Input::LeftStickUp, Input::RightTrigger};
        case GuiShortcutId::WalkBackward: return {Input::LeftStickDown, Input::LeftTrigger};
        case GuiShortcutId::WalkLeft: return {Input::LeftStickLeft};
        case GuiShortcutId::WalkRight: return {Input::LeftStickRight};
        case GuiShortcutId::WalkJump: return {Input::South};
        case GuiShortcutId::WalkAllFours: return {Input::DpadDown};
        case GuiShortcutId::WalkProne: return {Input::DpadLeft};
        case GuiShortcutId::WalkCamera: return {Input::North};
        case GuiShortcutId::WalkSmallMap: return {Input::Back};
        case GuiShortcutId::WalkMenu: return {Input::DpadUp};
        case GuiShortcutId::WalkInteract: return {Input::West};
        case GuiShortcutId::WalkLeave: return {Input::Start};
        default: return {};
    }
}

QVector<Input> defaultInputs(GuiHoldModifierId id)
{
    switch (id)
    {
        case GuiHoldModifierId::GlobeLook: return {Input::LeftShoulder};
        case GuiHoldModifierId::WalkRun: return {Input::RightShoulder};
        case GuiHoldModifierId::WalkCrouch: return {Input::East};
        default: return {};
    }
}

QVector<GuiControllerDefinition> createDefinitions()
{
    QVector<GuiControllerDefinition> result;
    for (const GuiShortcutDefinition &shortcut : guiShortcutRegistry().definitions())
        result.append({shortcut.id, shortcut.config_key, shortcut.display_name, guiShortcutIsWalking(shortcut.id),
                       defaultInputs(shortcut.id), {}, {}, {}});
    for (const GuiHoldModifierDefinition &hold : guiShortcutRegistry().holdModifierDefinitions())
    {
        // The stick that turns the map orbits by itself.
        if (hold.id == GuiHoldModifierId::GlobeOrbit)
            continue;
        result.append({hold.id, hold.config_key, hold.display_name,
                       hold.id == GuiHoldModifierId::WalkRun || hold.id == GuiHoldModifierId::WalkCrouch,
                       defaultInputs(hold.id), {}, {}, {}});
    }
    struct Row
    {
        Camera id;
        const char *key;
        const char *name;
        bool walking;
        Input input;
        const char *scope;
        const char *other_input;
    };
    const Row rows[] = {
        {Camera::MapTurnLeft, "map_turn_left", QT_TRANSLATE_NOOP("GuiShortcuts", "Turn the view left"), false, Input::RightStickLeft, "3D Map", QT_TRANSLATE_NOOP("GuiShortcuts", "Mouse")},
        {Camera::MapTurnRight, "map_turn_right", QT_TRANSLATE_NOOP("GuiShortcuts", "Turn the view right"), false, Input::RightStickRight, "3D Map", "Mouse"},
        {Camera::MapTiltUp, "map_tilt_up", QT_TRANSLATE_NOOP("GuiShortcuts", "Tilt the view up to the horizon"), false, Input::RightStickUp, "3D Map", "Mouse"},
        {Camera::MapTiltDown, "map_tilt_down", QT_TRANSLATE_NOOP("GuiShortcuts", "Tilt the view down to the ground"), false, Input::RightStickDown, "3D Map", "Mouse"},
        {Camera::MapFaster, "map_faster", QT_TRANSLATE_NOOP("GuiShortcuts", "Move and zoom faster (hold)"), false, Input::RightShoulder, "Map", "Shift"},
        {Camera::MapStartWalking, "map_start_walking", QT_TRANSLATE_NOOP("GuiShortcuts", "Start walking at the crosshair"), false, Input::Start, "3D Map", "—"},
        {Camera::WalkLookUp, "walk_look_up", QT_TRANSLATE_NOOP("GuiShortcuts", "Look up"), true, Input::RightStickUp, "3D Map", "Mouse"},
        {Camera::WalkLookDown, "walk_look_down", QT_TRANSLATE_NOOP("GuiShortcuts", "Look down"), true, Input::RightStickDown, "3D Map", "Mouse"},
        {Camera::WalkLookLeft, "walk_look_left", QT_TRANSLATE_NOOP("GuiShortcuts", "Look left"), true, Input::RightStickLeft, "3D Map", "Mouse"},
        {Camera::WalkLookRight, "walk_look_right", QT_TRANSLATE_NOOP("GuiShortcuts", "Look right"), true, Input::RightStickRight, "3D Map", "Mouse"},
        {Camera::WalkZoom, "walk_zoom", QT_TRANSLATE_NOOP("GuiShortcuts", "Zoom in (hold, wheel: how much)"), true, Input::LeftShoulder, "3D Map", "Right mouse button"},
    };
    for (const Row &row : rows)
        result.append({row.id, QString::fromLatin1(row.key), QString::fromLatin1(row.name), row.walking, {row.input},
                       row.walking ? QStringLiteral("First-Person View") : QStringLiteral("Map Navigation"),
                       QString::fromLatin1(row.scope), QString::fromUtf8(row.other_input)});
    return result;
}

QVector<Input> inputsFromText(const QString &text)
{
    QVector<Input> result;
    for (const QString &name : text.split(QLatin1Char(','), Qt::SkipEmptyParts))
    {
        const Input input = GameController::fromConfigName(name.trimmed());
        if (input != Input::Count && !result.contains(input) && result.size() < GuiControllerBindings::MaximumInputs)
            result.append(input);
    }
    return result;
}

QString textFromInputs(const QVector<Input> &inputs)
{
    QStringList names;
    for (const Input input : inputs)
        names.append(GameController::configName(input));
    return names.join(QLatin1Char(','));
}
}

GuiControllerBindings::GuiControllerBindings(GameController *controller, QObject *parent)
    : QObject(parent), controller(controller), all(createDefinitions())
{
    const QJsonObject stored = GuiPreferences::group(QString::fromLatin1(PreferenceGroup));
    for (const GuiControllerDefinition &definition : this->all)
    {
        const QJsonValue value = stored.value(definition.config_key);
        this->chosen.append(value.isString() ? inputsFromText(value.toString()) : definition.defaults);
    }
    // Something chosen by the user wins over a default added later.
    for (int index = 0; index < this->all.size(); ++index)
        if (!stored.contains(this->all.at(index).config_key))
            this->chosen[index].removeIf([this, index](Input input)
            {
                return !conflictDisplayName(this->all.at(index).action, input).isEmpty();
            });
    this->look_speed = std::clamp(stored.value(QString::fromLatin1(LookSpeedKey)).toDouble(1.0), SlowestLook, FastestLook);
    controller->setDeadZone(stored.value(QString::fromLatin1(DeadZoneKey)).toDouble(controller->deadZone()));
    connect(controller, &GameController::pushed, this, &GuiControllerBindings::dispatch);
}

int GuiControllerBindings::indexOf(const GuiControllerAction &action) const
{
    for (int index = 0; index < this->all.size(); ++index)
        if (this->all.at(index).action == action)
            return index;
    return -1;
}

const GuiControllerDefinition *GuiControllerBindings::definition(const GuiControllerAction &action) const
{
    const int index = indexOf(action);
    return index < 0 ? nullptr : &this->all.at(index);
}

QVector<GameControllerInput> GuiControllerBindings::inputs(const GuiControllerAction &action) const
{
    const int index = indexOf(action);
    return index < 0 ? QVector<Input>() : this->chosen.at(index);
}

QString GuiControllerBindings::displayText(const QVector<GameControllerInput> &inputs) const
{
    QStringList names;
    for (const Input input : inputs)
        names.append(this->controller->displayName(input));
    return names.join(QStringLiteral(" / "));
}

QString GuiControllerBindings::displayText(const GuiControllerAction &action) const
{
    return displayText(inputs(action));
}

QString GuiControllerBindings::conflictDisplayName(const GuiControllerAction &action, GameControllerInput input) const
{
    const int own = indexOf(action);
    for (int index = 0; own >= 0 && index < this->all.size(); ++index)
        if (index != own && index < this->chosen.size() && this->all.at(index).walking == this->all.at(own).walking
            && this->chosen.at(index).contains(input))
            return this->all.at(index).display_name;
    return QString();
}

bool GuiControllerBindings::setInputs(const GuiControllerAction &action, const QVector<GameControllerInput> &inputs, QString *error_message)
{
    const int index = indexOf(action);
    if (index < 0 || inputs.size() > MaximumInputs)
        return false;
    for (const Input input : inputs)
    {
        const QString conflict = conflictDisplayName(action, input);
        if (conflict.isEmpty())
            continue;
        if (error_message != nullptr)
            *error_message = tr("%1 is already used for \"%2\".")
                .arg(this->controller->displayName(input), QCoreApplication::translate("GuiShortcuts", conflict.toUtf8().constData()));
        return false;
    }
    if (!GuiPreferences::update(QString::fromLatin1(PreferenceGroup), QJsonObject{{this->all.at(index).config_key, textFromInputs(inputs)}}))
    {
        if (error_message != nullptr)
            *error_message = tr("Failed to save the controller configuration.");
        return false;
    }
    if (this->chosen.at(index) != inputs)
    {
        this->chosen[index] = inputs;
        emit bindingsChanged();
    }
    return true;
}

bool GuiControllerBindings::reset(const GuiControllerAction &action, QString *error_message)
{
    const GuiControllerDefinition *const found = definition(action);
    return found != nullptr && setInputs(action, found->defaults, error_message);
}

void GuiControllerBindings::resetAll()
{
    QJsonObject values;
    for (int index = 0; index < this->all.size(); ++index)
    {
        this->chosen[index] = this->all.at(index).defaults;
        values.insert(this->all.at(index).config_key, textFromInputs(this->chosen.at(index)));
    }
    GuiPreferences::update(QString::fromLatin1(PreferenceGroup), values);
    emit bindingsChanged();
}

bool GuiControllerBindings::setLookSpeed(double factor)
{
    if (!std::isfinite(factor))
        return false;
    this->look_speed = std::clamp(factor, SlowestLook, FastestLook);
    return GuiPreferences::update(QString::fromLatin1(PreferenceGroup), QJsonObject{{QString::fromLatin1(LookSpeedKey), this->look_speed}});
}

bool GuiControllerBindings::setDeadZone(double share)
{
    this->controller->setDeadZone(share);
    return GuiPreferences::update(QString::fromLatin1(PreferenceGroup), QJsonObject{{QString::fromLatin1(DeadZoneKey), this->controller->deadZone()}});
}

double GuiControllerBindings::valueOf(const GuiControllerAction &action, const std::function<bool(GameControllerInput)> &which) const
{
    double result = 0.0;
    const int index = indexOf(action);
    if (index >= 0 && this->all.at(index).walking == walking())
        for (const Input input : this->chosen.at(index))
            if (!which || which(input))
                result = std::max(result, this->controller->value(input));
    return result;
}

double GuiControllerBindings::value(const GuiControllerAction &action) const
{
    return valueOf(action, {});
}

bool GuiControllerBindings::held(const GuiControllerAction &action) const
{
    const int index = indexOf(action);
    if (index < 0 || this->all.at(index).walking != walking())
        return false;
    const QVector<Input> &own = this->chosen.at(index);
    return std::any_of(own.begin(), own.end(), [this](Input input) { return this->controller->pressed(input); });
}

void GuiControllerBindings::setWalking(const QObject *view, bool walking)
{
    // Two map views: only the one that is being walked in switches it off.
    if (walking)
        this->walking_view = view;
    else if (this->walking_view == view)
        this->walking_view = nullptr;
}

void GuiControllerBindings::dispatch(GameControllerInput input)
{
    const bool walking_now = walking();
    for (int index = 0; index < this->all.size(); ++index)
        if (this->all.at(index).walking == walking_now && this->chosen.at(index).contains(input))
        {
            emit triggered(this->all.at(index).action);
            return;
        }
}

GuiControllerBindings &guiControllerBindings()
{
    static QPointer<GuiControllerBindings> bindings;
    if (!bindings)
    {
        GameController &controller = gameController();
        bindings = new GuiControllerBindings(&controller, &controller);
    }
    return *bindings;
}

void guiControllerActivates(QShortcut *shortcut, GuiShortcutId id)
{
    QObject::connect(&guiControllerBindings(), &GuiControllerBindings::triggered, shortcut, [shortcut, id](const GuiControllerAction &action)
    {
        const QWidget *const widget = qobject_cast<const QWidget *>(shortcut->parent());
        if (action == GuiControllerAction(id) && shortcut->isEnabled() && (widget == nullptr || widget->isVisible()))
            emit shortcut->activated();
    });
}

void guiControllerClicks(QAbstractButton *button, GuiShortcutId id)
{
    QObject::connect(&guiControllerBindings(), &GuiControllerBindings::triggered, button, [button, id](const GuiControllerAction &action)
    {
        if (action == GuiControllerAction(id) && button->isEnabled() && button->isVisible())
            button->click();
    });
}
