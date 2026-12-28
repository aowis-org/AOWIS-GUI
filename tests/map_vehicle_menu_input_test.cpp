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

static_assert(action(true, false, true, Key::Enter, false, false, true) == Action::ToggleVehicle);
static_assert(action(true, false, true, Key::Enter, true, false, true) == Action::Consume);
static_assert(action(true, true, true, Key::Enter, false, false, true) == Action::Spawn);
static_assert(action(true, false, true, Key::Enter, false, true, true) == Action::ToggleVehicle);
static_assert(action(true, false, true, Key::Tab, false, true, true) == Action::Consume);
static_assert(action(true, false, true, Key::Escape, false, true, true) == Action::StopWalking);
static_assert(action(true, false, true, Key::Other, false, true, true) == Action::Pass);

static_assert(action(true, true, true, Key::Two, false, false, true, true) == Action::PreviewEntrance);
static_assert(action(true, true, true, Key::Two, true, false, true, true) == Action::Consume);
static_assert(action(true, true, true, Key::Two, false, false, true, false) == Action::Consume);
static_assert(action(true, true, true, Key::Two, false, true, true, true) == Action::Consume);
static_assert(action(true, false, true, Key::Two, false, false, true, true) == Action::Pass);
static_assert(action(false, false, true, Key::Two, false, false, true, true) == Action::Pass);

static_assert(action(true,false,true,Key::Enter,false,false,true,true,true)==Action::ToggleVehicle);
static_assert(action(true,false,true,Key::Enter,true,false,true,true,true)==Action::Consume);
static_assert(action(true,false,true,Key::Escape,false,false,true,true,true)==Action::StopWalking);
static_assert(action(true,false,true,Key::Tab,false,false,true,true,true)==Action::Consume);
static_assert(action(true,false,true,Key::Other,false,false,true,true,true)==Action::Consume);
static_assert(action(false,false,true,Key::Other,false,false,true,true,true)==Action::Pass);

int main() { return 0; }
