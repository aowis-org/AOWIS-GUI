# Game controllers through SDL, of which only the gamepad part is built, as a
# static library: no window, sound or drawing of SDL's, and nothing to install.
# Without the sources the program is built as before, just without controllers.
# The browser build has none (SDL would bring its own main loop).
option(AOWIS_GUI_GAMEPAD "Support game controllers (external/SDL)" ON)
set(AOWIS_GUI_GAMEPAD_AVAILABLE OFF)
if(AOWIS_GUI_GAMEPAD AND NOT EMSCRIPTEN)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/external/SDL/CMakeLists.txt")
        set(AOWIS_GUI_GAMEPAD_AVAILABLE ON)
    else()
        message(WARNING "external/SDL is missing: building without game controller support. "
            "Run ./git_submodule_update.sh --sdl to add it.")
    endif()
endif()

function(aowis_add_sdl)
    set(BUILD_TESTING OFF)
    foreach(part AUDIO VIDEO RENDER GPU CAMERA SENSOR HAPTIC DIALOG POWER TRAY)
        set(SDL_${part} OFF CACHE BOOL "" FORCE)
    endforeach()
    set(SDL_SHARED OFF CACHE BOOL "" FORCE)
    set(SDL_STATIC ON CACHE BOOL "" FORCE)
    set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
    set(SDL_TESTS OFF CACHE BOOL "" FORCE)
    set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
    # Or it insists on the X11 or Wayland headers.
    set(SDL_UNIX_CONSOLE_BUILD ON CACHE BOOL "" FORCE)
    set(CMAKE_AUTOMOC OFF)
    set(CMAKE_AUTOUIC OFF)
    set(CMAKE_AUTORCC OFF)
    add_subdirectory(external/SDL EXCLUDE_FROM_ALL)
endfunction()
if(AOWIS_GUI_GAMEPAD_AVAILABLE)
    aowis_add_sdl()
endif()

# The sources that use controllers, for the program and for tests.
function(aowis_gui_use_gamepad target)
    if(AOWIS_GUI_GAMEPAD_AVAILABLE)
        target_link_libraries(${target} PRIVATE SDL3::SDL3-static)
        target_compile_definitions(${target} PRIVATE AOWIS_HAS_GAMEPAD=1)
    endif()
endfunction()
