#include "map/core/map_vehicle_menu_input.h"

using namespace MapVehicleMenuInput;

static_assert(action(false, false, true, Key::Menu, false) == Action::Pass);
static_assert(action(true, false, false, Key::Menu, false) == Action::Consume);
static_assert(action(true, false, true, Key::Menu, false) == Action::Open);
static_assert(action(true, true, true, Key::Menu, false) == Action::Close);
static_assert(action(true, false, true, Key::Menu, true) == Action::Consume);
static_assert(action(true, true, true, Key::Menu, true) == Action::Consume);
static_assert(action(true, true, true, Key::Interact, false) == Action::Consume);
static_assert(action(true, true, true, Key::Interact, true) == Action::Consume);
static_assert(action(true, false, true, Key::Interact, true) == Action::Pass);
static_assert(action(true, true, true, Key::Leave, false) == Action::Close);
static_assert(action(true, false, true, Key::Leave, false) == Action::StopWalking);
static_assert(action(true, false, true, Key::Leave, true) == Action::Consume);
static_assert(action(true, true, true, Key::Leave, true) == Action::Consume);
static_assert(action(true, true, true, Key::Other, false) == Action::Consume);
static_assert(action(true, false, true, Key::Other, false) == Action::Pass);

static_assert(action(true, false, true, Key::Interact, false, false, true) == Action::ToggleVehicle);
static_assert(action(true, false, true, Key::Interact, true, false, true) == Action::Consume);
static_assert(action(true, true, true, Key::Interact, false, false, true) == Action::Consume);
static_assert(action(true, false, true, Key::Interact, false, true, true) == Action::ToggleVehicle);
static_assert(action(true, false, true, Key::Menu, false, true, true) == Action::Consume);
static_assert(action(true, false, true, Key::Leave, false, true, true) == Action::StopWalking);
static_assert(action(true, false, true, Key::Other, false, true, true) == Action::Pass);

static_assert(action(true, true, true, Key::Entrance, false, false, true, true) == Action::PreviewEntrance);
static_assert(action(true, true, true, Key::Entrance, true, false, true, true) == Action::Consume);
static_assert(action(true, true, true, Key::Entrance, false, false, true, false) == Action::Consume);
static_assert(action(true, true, true, Key::Entrance, false, true, true, true) == Action::Consume);
static_assert(action(true, false, true, Key::Entrance, false, false, true, true) == Action::Pass);
static_assert(action(false, false, true, Key::Entrance, false, false, true, true) == Action::Pass);

static_assert(action(true,false,true,Key::Interact,false,false,true,true,true)==Action::ToggleVehicle);
static_assert(action(true,false,true,Key::Interact,true,false,true,true,true)==Action::Consume);
static_assert(action(true,false,true,Key::Leave,false,false,true,true,true)==Action::StopWalking);
static_assert(action(true,false,true,Key::Menu,false,false,true,true,true)==Action::Consume);
static_assert(action(true,false,true,Key::Other,false,false,true,true,true)==Action::Consume);
static_assert(action(false,false,true,Key::Other,false,false,true,true,true)==Action::Pass);

int main() { return 0; }
