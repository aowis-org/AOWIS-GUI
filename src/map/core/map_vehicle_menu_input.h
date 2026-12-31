#pragma once

namespace MapVehicleMenuInput
{
// What a key is configured for; vehicles are only placed by a click on them.
enum class Key { Menu, Leave, Interact, Entrance, Other };
enum class Action { Pass, Consume, Open, Close, PreviewEntrance, ToggleVehicle, StopWalking };

constexpr Action action(bool walking, bool open, bool available, Key key, bool repeat, bool driving = false, bool access_available = false, bool entrance_available = false, bool boarding = false)
{
    if (!walking)
        return Action::Pass;
    if (boarding)
    {
        if (!repeat && key == Key::Leave) return Action::StopWalking;
        if (!repeat && key == Key::Interact && access_available) return Action::ToggleVehicle;
        return Action::Consume;
    }
    if (key == Key::Menu)
        return repeat || !available || driving ? Action::Consume : (open ? Action::Close : Action::Open);
    if (open)
    {
        if (!repeat && key == Key::Leave)
            return Action::Close;
        if (!repeat && !driving && entrance_available && key == Key::Entrance)
            return Action::PreviewEntrance;
        return Action::Consume;
    }
    if (key == Key::Leave)
        return repeat ? Action::Consume : Action::StopWalking;
    if (key == Key::Interact && access_available)
        return repeat ? Action::Consume : Action::ToggleVehicle;
    return Action::Pass;
}
}
