#pragma once

namespace MapVehicleMenuInput
{
enum class Key { Tab, Escape, Enter, Other };
enum class Action { Pass, Consume, Open, Close, Spawn, ToggleVehicle, StopWalking };

constexpr Action action(bool walking, bool open, bool available, Key key, bool repeat, bool driving = false, bool access_available = false)
{
    if (!walking)
        return Action::Pass;
    if (key == Key::Tab)
        return repeat || !available || driving ? Action::Consume : (open ? Action::Close : Action::Open);
    if (open)
    {
        if (!repeat && key == Key::Escape)
            return Action::Close;
        if (!repeat && key == Key::Enter)
            return Action::Spawn;
        return Action::Consume;
    }
    if (key == Key::Escape)
        return repeat ? Action::Consume : Action::StopWalking;
    if (key == Key::Enter && access_available)
        return repeat ? Action::Consume : Action::ToggleVehicle;
    return Action::Pass;
}
}
