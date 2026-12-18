#pragma once

#include "radio_engine.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace fm {

// Text label used only by the Custom station's wheel entry (joaat("VIP_RADIO_CUSTOM")).
inline constexpr uint32_t kCustomLabel = 0xF60CF1EAu;

// Hooks the game's text dictionary lookup. template_label = a real label whose text object is
// copied as the model for Custom's (it is only read, never changed).
bool text_hook_install(LogFn log, uint32_t template_label);
bool text_hook_have_template();
// Allow the pause provider to publish only its own labels through the
// existing dictionary when the runner already supplies UI translations.
bool radio_menu_dictionary(bool enable);
// Builds Custom's text objects once a template has been seen: one name object per radio (names[i]
// is radio i's display name; its label hash comes from wheel_custom_hash(i)). Returns true when
// Custom has a name. One name = the single-Custom behaviour.
bool text_hook_build(LogFn log, const std::vector<std::string>& names);
bool text_hook_ready();
// Which radio's name object text_hook_set writes (the plugin keeps it on the radio playing now).
void text_hook_set_current(int i);
// Changes the radio i name object's text after text_hook_build succeeded (game thread). The game
// may keep showing the old text until the radio wheel is opened again.
bool text_hook_set_radio(int i, const std::string& text);
// Changes the current radio's name text (convenience; see text_hook_set_current).
bool text_hook_set(const std::string& text);
// The radio wheel's song lines for Custom: sets the text of Custom's song title / artist labels
// (game thread). An empty string means no label (the game then shows no line).
bool text_hook_set_song(const std::string& title, const std::string& artist);
// Custom's current song title (artist = false) or artist (artist = true) label, or 0 for none.
// Safe from any thread.
uint32_t text_hook_song_label(bool artist);
// GetTickCount64() of the last frame the radio wheel was on screen (0 = never).
unsigned long long text_hook_wheel_open_ms();
// The game's own text for a label (e.g. a game station's song line), "" if there is none. Needs
// text_hook_build first (it learns the game's text encoding). Game thread.
std::string text_hook_lookup(uint32_t hash);
// Stop answering Custom's label (falls back to the game's normal lookup).
void text_hook_disable();

} // namespace fm
