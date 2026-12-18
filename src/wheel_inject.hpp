#pragma once

#include "radio_engine.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace fm {

inline constexpr uint32_t kCustomHash = 0xF60CF1EAu;   // joaat("VIP_RADIO_CUSTOM"), same as PS5
inline constexpr int kMaxWheelRadios = 8;               // most Custom wheel entries we can inject

// CN edition (multi-radio): each radio gets its own clone on the wheel, so bilibili and gura appear
// as two stations. Register the radios BEFORE wheel_inject: radio 0 keeps kCustomHash (a saved game
// tuned to it still resolves), every later radio gets a hash derived from its name. Calling this with
// one name (or not at all) reproduces the single-Custom behaviour exactly.
void wheel_setup_radios(const std::vector<std::wstring>& names);

// How many Custom wheel entries (clones) are registered (1 unless wheel_setup_radios said more).
int wheel_custom_count();
// Station hash of clone i (radio 0 = kCustomHash).
uint32_t wheel_custom_hash(int i);
// Clone index for a station hash, or -1 if it is not one of ours.
int wheel_custom_index_from_hash(uint32_t hash);
// True if the station pointer is one of our clones.
bool wheel_is_custom_station(uintptr_t st);

// Adds the Custom station(s) to the radio wheel (no-op if they are already there). Logs every step.
bool wheel_inject(LogFn log);
bool wheel_custom_on_wheel();
// 0 = default donor logo, N = use the logo of wheel station N (1-based). Applies on next inject.
void wheel_set_icon_slot(int slot);
// Empty the clone's copied track lists so the game plays nothing on Custom (default on).
void wheel_set_silence(bool on);
// World mix: the game genre Custom carries ("hip_hop", "country", ...; "none" = no genre, so only the
// player ever tunes to it). Set before wheel_inject.
void wheel_set_world_genre(const char* name);
// Puts Custom's genre back if the game changed it (cheap; the plugin calls it every 2 seconds).
void wheel_keep_genre(LogFn log);
// Text label for Custom's name on the wheel.
void wheel_set_label(uint32_t label);
// Which clone is the game's current station (-1 = not on Custom).
int wheel_custom_current();
bool wheel_custom_is_current();
uintptr_t wheel_clone();      // the current clone, or clone 0 (world mix / fallback)
uintptr_t wheel_clone(int i);
// Custom's RadioStationSettings copy (what the game resolves the Custom hash to), or null.
void* wheel_custom_settings();
void* wheel_custom_settings(int i);

} // namespace fm
