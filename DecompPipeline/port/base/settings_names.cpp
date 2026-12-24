// The host's names for the pad's buttons and the keyboard's keys (input_bind.c, input_kbm.c: "LSUP", "KP_ENTER") as a player reads them, for
// settings shown in a game's own menu (settings_pages.cpp).
// Nearest existing: input_bind.c input_source_name, input_kbm.c input_kbm_name - the words the settings file keeps, which the menu bar shows too.
#include <cstring>
#include <string>
#include "host_internal.hpp"

namespace host {

// The host's names for buttons and keys (input_bind.c, input_kbm.c) as a player reads them
std::string button_words(const char *name)
{
    static const char *const words[][2] = {
        {"none", "None"}, {"START", "Start"}, {"BACK", "Back"}, {"GUIDE", "Guide"}, {"UP", "D-Pad Up"}, {"DOWN", "D-Pad Down"},
        {"LEFT", "D-Pad Left"}, {"RIGHT", "D-Pad Right"}, {"LT", "Left Trigger"}, {"RT", "Right Trigger"}, {"LB", "Left Bumper"},
        {"RB", "Right Bumper"}, {"L3", "Left Stick Click"}, {"R3", "Right Stick Click"}, {"LSUP", "Left Stick Up"},
        {"LSDOWN", "Left Stick Down"}, {"LSLEFT", "Left Stick Left"}, {"LSRIGHT", "Left Stick Right"}, {"RSUP", "Right Stick Up"},
        {"RSDOWN", "Right Stick Down"}, {"RSLEFT", "Right Stick Left"}, {"RSRIGHT", "Right Stick Right"}};
    for (auto &w : words)
        if (!std::strcmp(name, w[0])) return w[1];
    return name;
}
std::string key_words(const char *name)
{
    static const char *const words[][2] = {
        {"UP", "Up Arrow"}, {"DOWN", "Down Arrow"}, {"LEFT", "Left Arrow"}, {"RIGHT", "Right Arrow"}, {"RETURN", "Enter"},
        {"KP_ENTER", "Keypad Enter"}, {"SPACE", "Space"}, {"ESCAPE", "Escape"}, {"BACKSPACE", "Backspace"}, {"TAB", "Tab"},
        {"LSHIFT", "Left Shift"}, {"RSHIFT", "Right Shift"}, {"LCTRL", "Left Ctrl"}, {"RCTRL", "Right Ctrl"}, {"LALT", "Left Alt"},
        {"MOUSELEFT", "Left Mouse Button"}, {"MOUSERIGHT", "Right Mouse Button"}, {"MOUSEMIDDLE", "Middle Mouse Button"},
        {"WHEELUP", "Mouse Wheel Up"}, {"WHEELDOWN", "Mouse Wheel Down"}};
    for (auto &w : words)
        if (!std::strcmp(name, w[0])) return w[1];
    return name;
}

} // namespace host
