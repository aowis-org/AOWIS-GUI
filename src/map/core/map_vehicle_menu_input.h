#pragma once

namespace MapVehicleMenuInput
{
enum class Key { Tab, Escape, Enter, Two, Other };
enum class Action { Pass, Consume, Open, Close, Spawn, PreviewEntrance, ToggleVehicle, StopWalking };

constexpr Action action(bool walking, bool open, bool available, Key key, bool repeat, bool driving = false, bool access_available = false, bool entrance_available = false, bool boarding = false)
{
    if (!walking)
        return Action::Pass;
    if (boarding)
    {
        if (!repeat && key == Key::Escape) return Action::StopWalking;
        if (!repeat && key == Key::Enter && access_available) return Action::ToggleVehicle;
        return Action::Consume;
    }
    if (key == Key::Tab)
        return repeat || !available || driving ? Action::Consume : (open ? Action::Close : Action::Open);
    if (open)
    {
        if (!repeat && key == Key::Escape)
            return Action::Close;
        if (!repeat && key == Key::Enter)
            return Action::Spawn;
        if (!repeat && !driving && entrance_available && key == Key::Two)
            return Action::PreviewEntrance;
        return Action::Consume;
    }
    if (key == Key::Escape)
        return repeat ? Action::Consume : Action::StopWalking;
    if (key == Key::Enter && access_available)
        return repeat ? Action::Consume : Action::ToggleVehicle;
    return Action::Pass;
}
}
