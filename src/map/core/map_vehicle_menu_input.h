#pragma once

namespace MapVehicleMenuInput
{
enum class Key { Tab, Escape, Enter, Other };
enum class Action { Pass, Consume, Open, Close, Spawn, StopWalking };

constexpr Action action(bool walking, bool open, bool available, Key key, bool repeat)
{
    if (!walking)
        return Action::Pass;
    if (key == Key::Tab)
        return repeat || !available ? Action::Consume : (open ? Action::Close : Action::Open);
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
    return Action::Pass;
}
}
