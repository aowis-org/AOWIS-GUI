#include "map/core/map_vehicle_menu_input.h"

using namespace MapVehicleMenuInput;

static_assert(action(false, false, true, Key::Tab, false) == Action::Pass);
static_assert(action(true, false, false, Key::Tab, false) == Action::Consume);
static_assert(action(true, false, true, Key::Tab, false) == Action::Open);
static_assert(action(true, true, true, Key::Tab, false) == Action::Close);
static_assert(action(true, false, true, Key::Tab, true) == Action::Consume);
static_assert(action(true, true, true, Key::Tab, true) == Action::Consume);
static_assert(action(true, true, true, Key::Enter, false) == Action::Spawn);
static_assert(action(true, true, true, Key::Enter, true) == Action::Consume);
static_assert(action(true, false, true, Key::Enter, true) == Action::Pass);
static_assert(action(true, true, true, Key::Escape, false) == Action::Close);
static_assert(action(true, false, true, Key::Escape, false) == Action::StopWalking);
static_assert(action(true, false, true, Key::Escape, true) == Action::Consume);
static_assert(action(true, true, true, Key::Escape, true) == Action::Consume);
static_assert(action(true, true, true, Key::Other, false) == Action::Consume);
static_assert(action(true, false, true, Key::Other, false) == Action::Pass);

int main() { return 0; }
