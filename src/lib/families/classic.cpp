// the mice that talk like the Kova 2016 but have their own report sizes: Nyth, Tyon, Kiro, Savu. a settings report on 06
// and a button report on 07, each read after a select on 04, macros on 08, firmware on 09. what differs is where things sit,
// so this is one profile class and a table per mouse (LAYOUTS). the Kova 2016 itself stays in kova.cpp, its code is the one
// that was checked on a real mouse and it doesnt get touched for this. everything here is roccat-tools, the Nyth (black,
// firmware 1.38), the Tyon (black, firmware 1.33), the Kova AIMO and the Kone EMP were on real hardware so far.
// docs/protocol/classic.md

#include "../internal.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

#include "classic_tables.inc"

constexpr uint8_t REPORT_PROFILE = 0x05, REPORT_SETTINGS = 0x06, REPORT_BUTTONS = 0x07, REPORT_MACRO = 0x08, REPORT_INFO = 0x09;

// MACRO_TYON: halves with the short names, pauses behind each half and no macros on the first two buttons
enum macro_kind : uint8_t { MACRO_NONE, MACRO_HALVES, MACRO_SINGLE, MACRO_TYON };
// firmware 1.33 (TyonMouse_Ver133.bin, the set report handler at 358a and the flash jobs at 8db2): a macro lives in
// external flash at a000 + (profile * 30 + button - 2) * 800, button being its number in the button report (0 to 31).
// two of them share a 4 KiB sector, so writing one reads its neighbour into ram, erases, writes and puts the neighbour
// back. the status report says ready about 60 ms after a half while all that still runs for a few 100 ms more, and the
// next report then lands in the buffer the mouse is flashing from: zeros or the wrong macro in the slot. on a real one
// 300 ms after the first half and 2 s after the second always worked and no pause never did, 500 and 1000 it is
constexpr macro_form TYON_MACRO = {true, 500, 1000};
constexpr int TYON_FIRST_MACRO_BUTTON = 2;
// how the active profile report looks: [05 03 index], [05 04 index count], or there is only the one profile
enum profile_kind : uint8_t { PROFILE_3, PROFILE_4, PROFILE_ONE };
// how the light gets told what it shows. EFFECT_BYTE: a byte with our own effect numbers (0 off, 1 fully lit, 2 blinking,
// 3 breathing, 4 heartbeat). SAVU_MASK: bit 1 of the lights byte is breathing, there is nothing else
enum effect_kind : uint8_t { EFFECT_BYTE, SAVU_MASK };

struct extra_part {
    uint8_t id, request;
    uint16_t size;
};

struct layout {
    uint16_t pid;
    const char *family;
    uint8_t sel_settings, sel_buttons; // 0 = no select, the report is just read
    uint16_t settings_size;
    int settings_sum_at; // where the 16 bit checksum of the settings report sits, -1 = none
    int profile_at;      // the profile byte in settings and buttons, -1 = none
    uint16_t buttons_size; // 0 = the buttons live in the settings report
    int buttons_sum_at;
    int buttons_at;      // first button, 3 bytes each, normal layer then Easy-Shift
    int inputs, layers;
    extra_part extra;    // a report that only gets carried along (size 0 = none)
    macro_kind macros;
    profile_kind profiles;
    uint8_t info_size;
    // dpi: levels at dpi_at, dpi_bytes wide, times dpi_unit. fixed = the mouse only has these values and picks one by index
    int dpi_levels, dpi_at, dpi_bytes, dpi_unit, dpi_min, dpi_max, dpi_step, dpi_enabled_at, dpi_active_at;
    const int *fixed;
    int polling_at, polling_mask;
    int handed_at, handed_bit; // -1 = no such thing
    // lights: index r g b (and maybe a spare byte) each, enabled bits at lights_on_at (bit = led), custom colour bit per
    // led from custom_bit on, or custom_bit_all for all of them at once, or index 0x10 = custom (Savu)
    int leds, light_at, light_stride, lights_on_at, custom_bit, custom_bit_all;
    bool custom_index;
    effect_kind effects;
    int effect_at, speed_at, flow_at, flow_bit; // flow_bit >= 0: its a bit in the byte at flow_at and not a byte of its own
    const uint8_t *factory_settings, *factory_buttons;
    const uint8_t *factory_types; // type byte per input when there is no whole factory button report
    const char *const *input_names;
    const char *const *led_names;
    // a separate y per level at dpi_y_at (-1 = x is all there is), the bytes count from dpi_offset (Kone EMP: 3 = 400 dpi),
    // and the light index that means "take the rgb" (custom_index)
    int dpi_y_at = -1, dpi_offset = 0;
    uint8_t custom_value = 0x10;
    // sensitivity: a switch "x and y differ" at sens_at, then x and y, 1 to 11 with 6 in the middle. -1 = nobody checked
    int sens_at = -1;
    // what the light index means as long as the custom bit isnt set, then the rgb behind it is just leftovers (Kone EMP).
    // a mouse with this also only has one switch for all lights (any bit at lights_on_at = all on), see set_led
    const uint8_t (*palette)[3] = nullptr;
};

constexpr int SAVU_DPI[4] = {400, 800, 1600, 4000};

const char *const NYTH_INPUTS[20] = {"Left button", "Right button", "Middle button", "Wheel up", "Wheel down", "Top button",
                                     "Fin left",    "Fin right",    "Side 1",        "Side 2",   "Side 3",     "Side 4",
                                     "Side 5",      "Side 6",       "Side 7",        "Side 8",   "Side 9",     "Side 10",
                                     "Side 11",     "Side 12"};
const char *const TYON_INPUTS[16] = {"Left button",   "Right button",  "Middle button", "Thumb back",     "Thumb forward",
                                     "Thumb pedal",   "Paddle up",     "Paddle down",   "Left back",      "Left forward",
                                     "Right back",    "Right forward", "Fin right",     "Fin left",       "Wheel up",
                                     "Wheel down"};
const char *const KIRO_INPUTS[10] = {"Left button",    "Right button", "Middle button", "Left forward", "Left backward",
                                     "Right forward",  "Right backward", "Top button",  "Wheel up",     "Wheel down"};
const char *const SAVU_INPUTS[7] = {"Left button", "Right button", "Middle button", "Forward", "Backward", "Wheel up", "Wheel down"};
const char *const TWO_LIGHTS[2] = {"Logo", "Bottom"};
const char *const TYON_LIGHTS[2] = {"Wheel", "Bottom"};
const char *const ONE_LIGHT[1] = {"Logo"};

// the factory buttons as type bytes. Tyon: read off a real one (black, firmware 1.33), profiles 2 and 3 were the same and
// untouched. the roccat-tools rmp had the fin the other way around (fin right tilting left, which the real one doesnt do)
// and another Easy-Shift layer. Savu: out of its rmp
constexpr uint8_t TYON_TYPES[32] = {0x01, 0x02, 0x03, 0x08, 0x07, 0x41, 0x82, 0x83, 0x16, 0x15, 0x8a, 0x8b, 0x0a, 0x09, 0x0d, 0x0e,
                                    0x08, 0x07, 0x25, 0x00, 0x00, 0x00, 0x80, 0x81, 0x12, 0x11, 0x88, 0x89, 0x86, 0x87, 0x26, 0x27};
constexpr uint8_t SAVU_TYPES[14] = {0x01, 0x02, 0x03, 0x07, 0x41, 0x0d, 0x0e, 0x08, 0x07, 0x25, 0x00, 0x06, 0x26, 0x27};

// Tyon and Savu have no default report in roccat-tools either, made from their default rmp values: dpi 800 1600 3200
// 6400 8200 (Tyon, its rmp counts in 200s, the report in 50s) / all four (Savu), 1000 Hz, lights on in roccat blue, breathing, colour flow
constexpr uint8_t TYON_SETTINGS[30] = {0x06, 0x1e, 0x00, 0x00, 0x06, 0x06, 0x1f, 0x10, 0x20, 0x40, 0x80, 0xa4, 0x02, 0x03, 0x13,
                                       0x01, 0x03, 0x02, 0x01, 0x00, 0x64, 0xfa, 0x00, 0x01, 0x00, 0x64, 0xfa, 0x00, 0x00, 0x00};
constexpr uint8_t SAVU_GENERAL[16] = {0x06, 0x10, 0x00, 0x00, 0x06, 0x06, 0x0f, 0x01, 0x03, 0x05, 0x10, 0x00, 0x71, 0xfd, 0x00, 0x00};

//                                pid    family     sel   sel   size sum  prof  bsize bsum bat  in  lay  extra                 macros        profiles     info
const layout NYTH = {0x2e7c, "nyth", 0x80, 0x90, 33, 31, 2, 123, -1, 3, 20, 2, {0x0a, 0xa0, 30}, MACRO_HALVES, PROFILE_4, 6,
                     // dpi levels, at, bytes, unit, min, max, step, enabled, active, fixed
                     5, 7, 2, 1, 200, 12000, 10, 6, 17, nullptr,
                     // polling, handed
                     18, 0xff, -1, -1,
                     // leds, at, stride, on, custom bit, all, index, effects, effect, speed, flow, flow bit
                     2, 23, 4, 19, 4, -1, false, EFFECT_BYTE, 21, 22, 20, -1, FACTORY_NYTH_SETTINGS, FACTORY_NYTH_BUTTONS, nullptr,
                     NYTH_INPUTS, TWO_LIGHTS};
// macros: report 08 in two halves of 1026 like the Kova, the names shorter (roccat-tools tyon_macro.h), see TYON_MACRO
const layout TYON = {0x2e4a, "tyon", 0x80, 0x90, 30, 28, 2, 99, -1, 3, 16, 2, {0, 0, 0}, MACRO_TYON, PROFILE_3, 8,
                     5, 7, 1, 50, 200, 8200, 200, 6, 12, nullptr,
                     13, 0x0f, -1, -1,
                     2, 18, 5, 14, -1, 4, false, EFFECT_BYTE, 16, 17, 15, -1, TYON_SETTINGS, nullptr, TYON_TYPES,
                     TYON_INPUTS, TYON_LIGHTS, -1, 0, 0x10, 3};
// one report for everything, no select, no profile byte, the checksum after the buttons and 13 bytes of nothing after that
const layout KIRO = {0x2c38, "kiro", 0, 0, 65, 50, -1, 0, -1, 20, 10, 1, {0, 0, 0}, MACRO_NONE, PROFILE_ONE, 7,
                     5, 4, 1, 50, 250, 4000, 50, 3, 9, nullptr,
                     10, 0x0f, 10, 6,
                     1, 15, 4, 11, 2, -1, false, EFFECT_BYTE, 13, 14, 12, -1, FACTORY_KIRO_PROFILE, nullptr, nullptr,
                     KIRO_INPUTS, ONE_LIGHT};
// four fixed dpi values, the active one is an index, the light byte is on / breathing / colour flow in one
const layout SAVU = {0x2d5a, "savu", 0x80, 0x90, 16, 14, 2, 47, 45, 3, 7, 2, {0, 0, 0}, MACRO_NONE, PROFILE_3, 8,
                     4, -1, 1, 1, 400, 4000, 0, 6, 7, SAVU_DPI,
                     8, 0xff, -1, -1,
                     1, 10, 4, 9, -1, -1, true, SAVU_MASK, -1, -1, 9, 2, SAVU_GENERAL, nullptr, SAVU_TYPES,
                     SAVU_INPUTS, ONE_LIGHT};

// Kone EMP: not in roccat-tools, everything below is from its firmware (1.17), Swarms module and a real one
const char *const EMP_INPUTS[11] = {"Left button", "Right button", "Middle button", "Side front", "Side back", "Tilt left",
                                    "Tilt right",  "Wheel up",     "Wheel down",    "Top front",  "Top back"};
const char *const EMP_LIGHTS[4] = {"Left top", "Left bottom", "Right top", "Right bottom"};
// Swarms colours (kone_emp.dll FUN_6c1309f0). the firmware has its own version of each at 962c (EMP_FW_PALETTE)
constexpr uint8_t EMP_PALETTE[30][3] = {
    {0xb3, 0x00, 0x00}, {0xff, 0x00, 0x00}, {0xff, 0x47, 0x00}, {0xff, 0x6a, 0x00}, {0xff, 0x9d, 0x47}, {0xf8, 0xe8, 0x00},
    {0xf6, 0xff, 0x4e}, {0xc9, 0xff, 0x4e}, {0xa5, 0xff, 0x4e}, {0x84, 0xff, 0x4e}, {0x00, 0xff, 0x00}, {0x00, 0xcf, 0x37},
    {0x00, 0xa6, 0x2c}, {0x00, 0xcf, 0x7c}, {0x00, 0xcf, 0x9e}, {0x00, 0xcb, 0xcf}, {0x29, 0xc5, 0xff}, {0x25, 0xa2, 0xe9},
    {0x63, 0x9e, 0xef}, {0x25, 0x84, 0xe9}, {0x00, 0x48, 0xff}, {0x0f, 0x0f, 0xff}, {0x0f, 0x0f, 0xbc}, {0x59, 0x07, 0xff},
    {0x79, 0x0c, 0xff}, {0xa1, 0x0c, 0xff}, {0xaa, 0x6c, 0xe8}, {0xb5, 0x0a, 0xd8}, {0xcd, 0x0a, 0xd9}, {0xd9, 0x0a, 0x7d}};
// firmware 95f2 and 95de, profile 1: dpi 400 800 1200 1600 3200, 1000 Hz, colour flow, breathing, speed 2, palette 14
constexpr uint8_t EMP_SETTINGS[41] = {0x06, 0x29, 0x00, 0x00, 0x06, 0x06, 0x1f, 0x03, 0x07, 0x0b, 0x0f, 0x1f, 0x03, 0x07,
                                      0x0b, 0x0f, 0x1f, 0x01, 0x03, 0x0f, 0x01, 0x03, 0x02, 0x14, 0x00, 0x48, 0xff, 0x14,
                                      0x00, 0x48, 0xff, 0x14, 0x00, 0x48, 0xff, 0x14, 0x00, 0x48, 0xff, 0x00, 0x00};
// firmware 9616 and Swarms FUN_6c114ea0 say the same: nothing on Easy-Shift, dpi up and down behind the wheel
constexpr uint8_t EMP_TYPES[22] = {0x01, 0x02, 0x03, 0x07, 0x08, 0x09, 0x0a, 0x0d, 0x0e, 0x15, 0x16};
const layout EMP = {0x2e24, "kone-emp", 0x80, 0x90, 41, 39, 2, 71, 69, 3, 11, 2, {0, 0, 0}, MACRO_HALVES, PROFILE_4, 8,
                    // dpi levels, at, bytes, unit, min, max, step, enabled, active, fixed
                    5, 7, 1, 100, 100, 12000, 100, 6, 17, nullptr,
                    // (bit 4 of the polling byte is a talk fx switch)
                    18, 0x0f, -1, -1,
                    4, 23, 4, 19, 4, -1, true, EFFECT_BYTE, 21, 22, 20, -1, EMP_SETTINGS, nullptr, EMP_TYPES, EMP_INPUTS, EMP_LIGHTS,
                    12, 1, 0x1e, 3, EMP_PALETTE};
// what the firmware really sends to the leds for each palette entry (962c)
constexpr uint8_t EMP_FW_PALETTE[30][3] = {
    {0x50, 0x00, 0x00}, {0xff, 0x00, 0x00}, {0xc8, 0x1e, 0x00}, {0xc8, 0x46, 0x00}, {0xc8, 0x50, 0x14}, {0xff, 0xc8, 0x00},
    {0xff, 0xc8, 0x28}, {0xe6, 0xff, 0x1e}, {0xb4, 0xff, 0x14}, {0x96, 0xff, 0x14}, {0x00, 0xff, 0x00}, {0x50, 0xff, 0x32},
    {0x32, 0xb4, 0x1e}, {0x0a, 0xdc, 0x50}, {0x19, 0xe6, 0x64}, {0x64, 0xf0, 0xb4}, {0x32, 0xff, 0xc8}, {0x32, 0x82, 0xc8},
    {0x37, 0x64, 0xc8}, {0x0a, 0x50, 0xc8}, {0x0a, 0x28, 0xff}, {0x02, 0x14, 0xff}, {0x00, 0x00, 0x64}, {0x32, 0x02, 0xc8},
    {0x64, 0x00, 0xff}, {0x96, 0x14, 0xff}, {0xf0, 0x78, 0xff}, {0xc8, 0x00, 0x82}, {0xfa, 0x0a, 0xb4}, {0xff, 0x02, 0x32}};

// the leds of the Kone EMP, matched by eye on a real one (2026-12-23): the pwm is linear (0 to 255, firmware 351a), but one
// step of green is about 36 times as bright as one of blue, and one of red about 14 times. green 1 next to full blue
// already looks light blue, green 16 mint, and the firmwares own blue 0a28ff mint as well. white came out as 1207ff, cyan
// as 0007ff, magenta as 1200ff. so a colour from the screen (srgb) goes linear, gets divided by that, and is scaled
// back so its brightest channel keeps its value: pure colours and the brightness stay what they were
constexpr double EMP_GAIN[3] = {14.0, 36.0, 1.0};
constexpr double EMP_GAMMA = 2.2;

rockcat_color emp_to_leds(rockcat_color c)
{
    const uint8_t in[3] = {c.r, c.g, c.b};
    const int top = std::max({c.r, c.g, c.b});
    if (!top)
        return c;
    double lin[3], most = 0;
    for (int k = 0; k < 3; ++k) {
        lin[k] = std::pow(in[k] / 255.0, EMP_GAMMA) / EMP_GAIN[k];
        most = std::max(most, lin[k]);
    }
    auto out = [&](int k) { return static_cast<uint8_t>(std::lround(top * lin[k] / most)); };
    return rockcat_color{c.a, out(0), out(1), out(2)};
}

// the other way: what a colour on the leds looks like on the screen
rockcat_color emp_from_leds(rockcat_color c)
{
    const uint8_t in[3] = {c.r, c.g, c.b};
    const int top = std::max({c.r, c.g, c.b});
    if (!top)
        return c;
    double lin[3], most = 0;
    for (int k = 0; k < 3; ++k) {
        lin[k] = in[k] * EMP_GAIN[k];
        most = std::max(most, lin[k]);
    }
    auto out = [&](int k) { return static_cast<uint8_t>(std::lround(top * std::pow(lin[k] / most, 1.0 / EMP_GAMMA))); };
    return rockcat_color{c.a, out(0), out(1), out(2)};
}

// Kone Pure Owl-Eye: the EMP layout with one light and the Kone Pure buttons. Swarm monitor class kone_pure_owl_eye_device_c
// (settings 0x23, buttons 0x3b, halves macros) and module kone_pure_owl-eye.dll (reset FUN_6b798ef0 / FUN_6b7a30c0, colour
// setter FUN_6b7ad610: rgb at 0x1a and bit 4 of byte 0x15 for "own colour")
const char *const OWL_INPUTS[9] = {"Left button", "Right button", "Middle button", "Side front", "Side back",
                                   "Wheel up",    "Wheel down",   "Top front",     "Top back"};
constexpr uint8_t OWL_SETTINGS[35] = {0x06, 0x23, 0x00, 0x00, 0x06, 0x06, 0x1f, 0x03, 0x07, 0x0b, 0x0f, 0x1f,
                                      0x03, 0x07, 0x0b, 0x0f, 0x1f, 0x01, 0x03, 0x00, 0x00, 0x01, 0x01, 0x03,
                                      0x02, 0x01, 0x00, 0x64, 0xfa, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
const layout OWL = {0x2dcd, "kone-pure-owl-eye", 0x80, 0x90, 35, 33, 2, 59, 57, 3, 9, 2, {0, 0, 0}, MACRO_HALVES, PROFILE_4, 8,
                    5, 7, 1, 100, 100, 12000, 100, 6, 17, nullptr,
                    18, 0xff, -1, -1,
                    1, 25, 4, 21, 4, -1, false, EFFECT_BYTE, 23, 24, 22, -1, OWL_SETTINGS, nullptr, nullptr, OWL_INPUTS, ONE_LIGHT,
                    12, 1, 0x10};

// Leadr: a Tyon without the cable (same buttons, 16 on two layers, 99 bytes) with the Owl-Eye settings and two lights.
// monitor leadr_device_c (settings 0x23 with checksum at 0x21 in FUN_004f6610, buttons 99 x 5 and 32 macro slots in
// FUN_004f61d0), module leadr.dll (reset FUN_6b319160 / FUN_6b323510, colour setter FUN_6b32de60)
constexpr uint8_t LEADR_SETTINGS[35] = {0x06, 0x23, 0x00, 0x01, 0x06, 0x06, 0x1f, 0x03, 0x07, 0x0b, 0x0f, 0x1f,
                                        0x03, 0x07, 0x0b, 0x0f, 0x1f, 0x01, 0x03, 0x00, 0x00, 0x03, 0x01, 0x03,
                                        0x02, 0x01, 0x00, 0x64, 0xfa, 0x01, 0x00, 0x64, 0xfa, 0x00, 0x00};
const layout LEADR = {0x2e4c, "leadr", 0x80, 0x90, 35, 33, 2, 99, -1, 3, 16, 2, {0, 0, 0}, MACRO_HALVES, PROFILE_4, 8,
                      5, 7, 1, 100, 100, 12000, 100, 6, 17, nullptr,
                      18, 0xff, -1, -1,
                      2, 25, 4, 21, 4, -1, false, EFFECT_BYTE, 23, 24, 22, -1, LEADR_SETTINGS, nullptr, nullptr, TYON_INPUTS,
                      TYON_LIGHTS, 12, 1, 0x10};

// Kova AIMO: the Kova 2016 settings report grown to 37 bytes, its lights [brightness r g b] instead of [index r g b].
// monitor kova_aimo_device_c (settings 0x25, buttons 0x4b like the Kova 2016, halves macros), module KOVA_AIMO (reset
// FUN_65f12c70 dpi, FUN_65f4a440 lights, FUN_65f4eed0 / FUN_65f4edd0 effect and speed)
const char *const KOVA_INPUTS[12] = {"Left button",   "Right button",  "Middle button",    "Left Smart Cast", "Left forward",
                                     "Left backward", "Right Smart Cast", "Right forward", "Right backward",  "Top button",
                                     "Wheel up",      "Wheel down"};
const char *const KOVA_LIGHTS[2] = {"Light pipe", "Wheel"};
// the Kova 2016 factory buttons (same shell, GUESS that the firmware agrees)
constexpr uint8_t KOVA_TYPES[24] = {0x01, 0x02, 0x03, 0x64, 0xd0, 0x41, 0x65, 0x67, 0x66, 0x14, 0x0d, 0x0e,
                                    0x08, 0x07, 0x25, 0x21, 0x23, 0x00, 0x22, 0x62, 0x63, 0x10, 0x26, 0x27};
constexpr uint8_t KOVA_AIMO_SETTINGS[37] = {0x06, 0x25, 0x00, 0x00, 0x06, 0x06, 0x1f, 0x08, 0x10, 0x20, 0x46, 0x8c, 0x01,
                                            0x03, 0x33, 0x00, 0x09, 0x02, 0xff, 0x00, 0x64, 0xfa, 0xff, 0x00, 0x64, 0xfa,
                                            0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
const layout KOVA_AIMO = {0x2cf1, "kova-aimo", 0x80, 0x90, 37, 35, 2, 75, -1, 3, 12, 2, {0, 0, 0}, MACRO_HALVES, PROFILE_4, 8,
                          5, 7, 1, 50, 100, 7000, 50, 6, 12, nullptr,
                          13, 0xff, -1, -1,
                          2, 18, 4, 14, 4, -1, false, EFFECT_BYTE, 16, 17, 15, -1, KOVA_AIMO_SETTINGS, nullptr, KOVA_TYPES,
                          KOVA_INPUTS, KOVA_LIGHTS};

const layout &layout_of(uint16_t pid)
{
    switch (pid) {
    case 0x2e4a:
    case 0x2e4b: return TYON;
    case 0x2c38: return KIRO;
    case 0x2d5a: return SAVU;
    case 0x2e24: return EMP;
    case 0x2dcd: return OWL;
    case 0x2cf1:
    case 0x2cf2:
    case 0x2cf3: return KOVA_AIMO;
    case 0x2e4c:
    case 0x2e4e: return LEADR;
    default:     return NYTH;
    }
}

uint16_t sum16(const uint8_t *b, int n)
{
    uint16_t s = 0;
    for (int i = 0; i < n; ++i)
        s = static_cast<uint16_t>(s + b[i]);
    return s;
}

struct classic_profile final : rockcat_profile {
    const layout &L;
    std::vector<uint8_t> settings, buttons, extra;
    bool settings_dirty = false, buttons_dirty = false, extra_dirty = false;
    std::vector<rockcat_macro> macros;

    classic_profile(const device_desc *d, int i)
        : rockcat_profile(d, i), L(layout_of(d->pid)), settings(L.settings_size), buttons(L.buttons_size), extra(L.extra.size)
    {
    }

    rockcat_profile *clone() const override { return new classic_profile(*this); }

    // the buttons are in their own report or in the settings one (Kiro)
    uint8_t *btn() { return L.buttons_size ? buttons.data() : settings.data(); }
    const uint8_t *btn() const { return L.buttons_size ? buttons.data() : settings.data(); }

    static bool sum_ok(const std::vector<uint8_t> &b, int at)
    {
        return at < 0 || get16(b.data() + at) == sum16(b.data(), at);
    }
    static void seal(std::vector<uint8_t> &b, int at)
    {
        if (at >= 0)
            put16(b.data() + at, sum16(b.data(), at));
    }

    int fetch(rockcat_device *dev, std::vector<uint8_t> &b, uint8_t id, uint8_t request)
    {
        if (request) {
            int r = select_data(dev, static_cast<uint8_t>(index), request);
            if (r != ROCKCAT_OK)
                return r;
        }
        std::fill(b.begin(), b.end(), 0);
        b[0] = id;
        return get_raw(dev, b.data(), b.size());
    }

    int read(rockcat_device *dev) override
    {
        settings_dirty = buttons_dirty = extra_dirty = false;
        macros.clear();
        int r = fetch(dev, settings, REPORT_SETTINGS, L.sel_settings);
        if (r != ROCKCAT_OK)
            return r;
        if ((L.profile_at >= 0 && settings[L.profile_at] != index))
            return ROCKCAT_ERR_PROTOCOL;
        if (!sum_ok(settings, L.settings_sum_at))
            return ROCKCAT_ERR_CHECKSUM;
        if (L.buttons_size) {
            r = fetch(dev, buttons, REPORT_BUTTONS, L.sel_buttons);
            if (r != ROCKCAT_OK)
                return r;
            if (buttons[1] != (L.buttons_size & 0xff) || (L.profile_at >= 0 && buttons[L.profile_at] != index))
                return ROCKCAT_ERR_PROTOCOL;
            if (!sum_ok(buttons, L.buttons_sum_at))
                return ROCKCAT_ERR_CHECKSUM;
        }
        if (L.extra.size) {
            r = fetch(dev, extra, L.extra.id, L.extra.request);
            if (r != ROCKCAT_OK)
                return r;
        }
        return ROCKCAT_OK;
    }

    int write(rockcat_device *dev) override
    {
        if (settings_dirty) {
            seal(settings, L.settings_sum_at);
            int r = set_raw(dev, settings.data(), settings.size(), true);
            if (r != ROCKCAT_OK)
                return r;
            settings_dirty = false;
        }
        while (!macros.empty()) {
            int r = L.macros == MACRO_TYON     ? macro_halves_write(dev, REPORT_MACRO, macros.front(), &TYON_MACRO)
                    : L.macros == MACRO_HALVES ? macro_halves_write(dev, REPORT_MACRO, macros.front())
                                               : macro_single_write(dev, REPORT_MACRO, macros.front());
            if (r != ROCKCAT_OK)
                return r;
            macros.erase(macros.begin());
        }
        if (buttons_dirty && L.buttons_size) {
            seal(buttons, L.buttons_sum_at);
            int r = set_raw(dev, buttons.data(), buttons.size(), true);
            if (r != ROCKCAT_OK)
                return r;
        }
        buttons_dirty = false;
        if (extra_dirty && L.extra.size) {
            int r = set_raw(dev, extra.data(), extra.size(), true);
            if (r != ROCKCAT_OK)
                return r;
        }
        extra_dirty = false;
        return ROCKCAT_OK;
    }

    int set_index(int i) override
    {
        if (i < 0 || i >= desc->caps.profile_count)
            return ROCKCAT_ERR_ARGUMENT;
        index = i;
        if (L.profile_at >= 0) {
            settings[L.profile_at] = static_cast<uint8_t>(i);
            if (L.buttons_size)
                buttons[L.profile_at] = static_cast<uint8_t>(i);
            if (L.extra.size)
                extra[2] = static_cast<uint8_t>(i);
        }
        for (rockcat_macro &m : macros)
            m.profile = static_cast<uint8_t>(i);
        settings_dirty = buttons_dirty = extra_dirty = true;
        return ROCKCAT_OK;
    }

    void export_payload(std::vector<uint8_t> &out) const override
    {
        classic_profile copy(*this);
        seal(copy.settings, L.settings_sum_at);
        seal(copy.buttons, L.buttons_sum_at);
        out.insert(out.end(), copy.settings.begin(), copy.settings.end());
        out.insert(out.end(), copy.buttons.begin(), copy.buttons.end());
        out.insert(out.end(), copy.extra.begin(), copy.extra.end());
    }

    int import_payload(const uint8_t *buf, size_t len) override
    {
        if (len != settings.size() + buttons.size() + extra.size() || buf[0] != REPORT_SETTINGS ||
            (L.buttons_size && buf[settings.size()] != REPORT_BUTTONS))
            return ROCKCAT_ERR_ARGUMENT;
        std::copy(buf, buf + settings.size(), settings.begin());
        std::copy(buf + settings.size(), buf + settings.size() + buttons.size(), buttons.begin());
        std::copy(buf + settings.size() + buttons.size(), buf + len, extra.begin());
        // the extra report goes along with the profile, it gets written too
        return set_index(index);
    }

    int dpi_value(int level) const
    {
        if (L.fixed)
            return L.fixed[level];
        const uint8_t *p = settings.data() + L.dpi_at + L.dpi_bytes * level;
        return ((L.dpi_bytes == 2 ? get16(p) : p[0]) + L.dpi_offset) * L.dpi_unit;
    }

    int get_dpi(int level, int *x, int *y, int *enabled) const override
    {
        if (level < 0 || level >= L.dpi_levels)
            return ROCKCAT_ERR_ARGUMENT;
        if (x)
            *x = dpi_value(level);
        if (y)
            *y = dpi_value(level);
        if (enabled)
            *enabled = (settings[L.dpi_enabled_at] >> level) & 1;
        return ROCKCAT_OK;
    }

    int set_dpi(int level, int x, int y, int enabled) override
    {
        if (level < 0 || level >= L.dpi_levels || x != y)
            return ROCKCAT_ERR_ARGUMENT;
        if (L.fixed) {
            if (x != L.fixed[level])
                return ROCKCAT_ERR_ARGUMENT;
        } else {
            if (x < L.dpi_min || x > L.dpi_max || (L.dpi_step && x % L.dpi_step))
                return ROCKCAT_ERR_ARGUMENT;
            uint8_t *p = settings.data() + L.dpi_at + L.dpi_bytes * level;
            const int raw = x / L.dpi_unit - L.dpi_offset;
            if (L.dpi_bytes == 2)
                put16(p, static_cast<uint16_t>(raw));
            else
                p[0] = static_cast<uint8_t>(raw);
            // one sensor setting for both, like the vendor tools write it
            if (L.dpi_y_at >= 0)
                settings[static_cast<size_t>(L.dpi_y_at + level)] = static_cast<uint8_t>(raw);
        }
        uint8_t &mask = settings[L.dpi_enabled_at];
        mask = static_cast<uint8_t>(enabled ? mask | (1 << level) : mask & ~(1 << level));
        settings_dirty = true;
        return ROCKCAT_OK;
    }

    int get_effect() const
    {
        if (L.effects == SAVU_MASK) {
            const uint8_t m = settings[L.lights_on_at];
            return !(m & 1) ? ROCKCAT_EFFECT_OFF : (m & 2) ? ROCKCAT_EFFECT_BREATHING : ROCKCAT_EFFECT_FULLY_LIT;
        }
        // anything the device lists goes through as it is (the Kova AIMO has AIMO, 9), the rest shows as fully lit
        const uint8_t e = settings[L.effect_at];
        return e <= 4 || (e < 32 && ((desc->caps.effects >> e) & 1)) ? static_cast<int>(e) : static_cast<int>(ROCKCAT_EFFECT_FULLY_LIT);
    }

    int get_int(rockcat_setting which, int *value) const override
    {
        if (!value)
            return ROCKCAT_ERR_ARGUMENT;
        switch (which) {
        case ROCKCAT_SET_DPI_ACTIVE: *value = settings[L.dpi_active_at]; break;
        case ROCKCAT_SET_POLLING_HZ: *value = rockcat_polling_rate_hz(static_cast<uint8_t>(settings[L.polling_at] & L.polling_mask)); break;
        case ROCKCAT_SET_EFFECT:     *value = get_effect(); break;
        case ROCKCAT_SET_EFFECT_SPEED:
            if (L.speed_at < 0)
                return ROCKCAT_ERR_UNSUPPORTED;
            *value = settings[L.speed_at];
            break;
        case ROCKCAT_SET_COLOR_FLOW:
            *value = L.flow_bit >= 0 ? (settings[L.flow_at] >> L.flow_bit) & 1 : settings[L.flow_at] != 0;
            break;
        case ROCKCAT_SET_LEFT_HANDED:
            if (L.handed_at < 0)
                return ROCKCAT_ERR_UNSUPPORTED;
            *value = (settings[L.handed_at] >> L.handed_bit) & 1;
            break;
        case ROCKCAT_SET_SENSITIVITY_X:
        case ROCKCAT_SET_SENSITIVITY_Y:
            if (L.sens_at < 0)
                return ROCKCAT_ERR_UNSUPPORTED;
            // with the switch off the mouse goes by x for both
            *value = std::clamp<int>(settings[L.sens_at + (which == ROCKCAT_SET_SENSITIVITY_Y && settings[L.sens_at] ? 2 : 1)], 1, 11) - 6;
            break;
        default:
            return ROCKCAT_ERR_UNSUPPORTED;
        }
        return ROCKCAT_OK;
    }

    void set_bit(int at, int bit, bool on)
    {
        settings[at] = static_cast<uint8_t>(on ? settings[at] | (1 << bit) : settings[at] & ~(1 << bit));
    }

    int set_int(rockcat_setting which, int value) override
    {
        switch (which) {
        case ROCKCAT_SET_DPI_ACTIVE:
            if (value < 0 || value >= L.dpi_levels)
                return ROCKCAT_ERR_ARGUMENT;
            settings[L.dpi_active_at] = static_cast<uint8_t>(value);
            break;
        case ROCKCAT_SET_POLLING_HZ: {
            int rate = -1;
            for (int i = 0; i < 4; ++i)
                if (rockcat_polling_rate_hz(static_cast<uint8_t>(i)) == value)
                    rate = i;
            if (rate < 0)
                return ROCKCAT_ERR_ARGUMENT;
            // whatever else lives in that byte (the talk fx switch on the Tyon) stays
            settings[L.polling_at] = static_cast<uint8_t>((settings[L.polling_at] & ~L.polling_mask) | rate);
            break;
        }
        case ROCKCAT_SET_EFFECT:
            if (value < 0 || value > 31 || !(desc->caps.effects & (1u << value)))
                return ROCKCAT_ERR_ARGUMENT;
            // one the pc draws: no number for it in the mouse, whoever asked stores the carrier instead (profile.cpp)
            if (desc->caps.software_effects & (1u << value))
                return ROCKCAT_ERR_UNSUPPORTED;
            if (L.effects == SAVU_MASK) {
                set_bit(L.lights_on_at, 0, value != ROCKCAT_EFFECT_OFF);
                set_bit(L.lights_on_at, 1, value == ROCKCAT_EFFECT_BREATHING);
            } else {
                settings[L.effect_at] = static_cast<uint8_t>(value);
            }
            break;
        case ROCKCAT_SET_EFFECT_SPEED:
            if (L.speed_at < 0)
                return ROCKCAT_ERR_UNSUPPORTED;
            if (value < desc->caps.effect_speed_min || value > desc->caps.effect_speed_max)
                return ROCKCAT_ERR_ARGUMENT;
            settings[L.speed_at] = static_cast<uint8_t>(value);
            break;
        case ROCKCAT_SET_COLOR_FLOW:
            if (L.flow_bit >= 0)
                set_bit(L.flow_at, L.flow_bit, value != 0);
            else
                settings[L.flow_at] = value ? 1 : 0;
            break;
        case ROCKCAT_SET_LEFT_HANDED:
            if (L.handed_at < 0)
                return ROCKCAT_ERR_UNSUPPORTED;
            set_bit(L.handed_at, L.handed_bit, value != 0);
            break;
        case ROCKCAT_SET_SENSITIVITY_X:
        case ROCKCAT_SET_SENSITIVITY_Y: {
            if (L.sens_at < 0)
                return ROCKCAT_ERR_UNSUPPORTED;
            if (value < -5 || value > 5)
                return ROCKCAT_ERR_ARGUMENT;
            // the mouse had one value in both while the switch was off, so the other axis keeps what it showed
            uint8_t *sens = settings.data() + L.sens_at;
            if (!sens[0])
                sens[2] = sens[1];
            sens[which == ROCKCAT_SET_SENSITIVITY_X ? 1 : 2] = static_cast<uint8_t>(value + 6);
            sens[0] = sens[1] != sens[2];
            break;
        }
        default:
            return ROCKCAT_ERR_UNSUPPORTED;
        }
        settings_dirty = true;
        return ROCKCAT_OK;
    }

    int get_led(int led, rockcat_color *c, int *enabled) const override
    {
        if (led < 0 || led >= L.leds)
            return ROCKCAT_ERR_ARGUMENT;
        const uint8_t *l = settings.data() + L.light_at + L.light_stride * led;
        const bool on = (settings[L.lights_on_at] >> led) & 1;
        if (c) {
            *c = rockcat_color{255, l[1], l[2], l[3]};
            // Kone EMP: what the leds really show, see emp_to_leds. a light thats off is black with its colour remembered
            // in the index (see set_led), a palette colour is the firmwares version of it
            if (L.palette) {
                const bool own = (settings[L.lights_on_at] >> (L.custom_bit + led)) & 1;
                if (l[0] < 30 && !on && !(l[1] | l[2] | l[3]))
                    *c = rockcat_color{255, L.palette[l[0]][0], L.palette[l[0]][1], L.palette[l[0]][2]};
                else if (l[0] < 30 && !own)
                    *c = emp_from_leds(rockcat_color{255, EMP_FW_PALETTE[l[0]][0], EMP_FW_PALETTE[l[0]][1], EMP_FW_PALETTE[l[0]][2]});
                else
                    *c = emp_from_leds(*c);
            }
        }
        if (enabled)
            *enabled = L.effects == SAVU_MASK ? settings[L.lights_on_at] & 1 : on;
        return ROCKCAT_OK;
    }

    static uint8_t closest(const uint8_t (*palette)[3], const uint8_t *rgb)
    {
        int best = 0, off = 1 << 30;
        for (int i = 0; i < 30; ++i) {
            int d = 0;
            for (int k = 0; k < 3; ++k)
                d += (palette[i][k] - rgb[k]) * (palette[i][k] - rgb[k]);
            if (d < off) {
                off = d;
                best = i;
            }
        }
        return static_cast<uint8_t>(best);
    }

    int set_led(int led, rockcat_color c, int enabled) override
    {
        if (led < 0 || led >= L.leds)
            return ROCKCAT_ERR_ARGUMENT;
        uint8_t *l = settings.data() + L.light_at + L.light_stride * led;
        // no brightness per light on any of these, alpha goes into the colour
        l[1] = static_cast<uint8_t>((c.r * c.a + 127) / 255);
        l[2] = static_cast<uint8_t>((c.g * c.a + 127) / 255);
        l[3] = static_cast<uint8_t>((c.b * c.a + 127) / 255);
        // tell the mouse to take our rgb and not the palette entry in front of it
        if (L.custom_index)
            l[0] = L.custom_value;
        // one switch for all lights in the mouse, so a single one only goes off by being black. the index doesnt matter
        // with the custom bit set, the closest palette colour waits there for when its turned on again
        if (L.palette && !enabled && (l[1] | l[2] | l[3])) {
            l[0] = closest(L.palette, l + 1);
            l[1] = l[2] = l[3] = 0;
        }
        // Kone EMP: always as a colour of its own, matched to its leds. the palette colours of the firmware are no good on
        // them (its blue comes out mint), so a palette index only remembers the colour of a light thats off
        if (L.palette && enabled) {
            const rockcat_color t = emp_to_leds(rockcat_color{255, l[1], l[2], l[3]});
            l[1] = t.r;
            l[2] = t.g;
            l[3] = t.b;
        }
        if (L.custom_bit >= 0)
            set_bit(L.lights_on_at, L.custom_bit + led, true);
        if (L.custom_bit_all >= 0)
            set_bit(L.lights_on_at, L.custom_bit_all, true);
        set_bit(L.lights_on_at, L.effects == SAVU_MASK ? 0 : led, enabled != 0);
        settings_dirty = true;
        return ROCKCAT_OK;
    }

    int slot(int layer, int input) const
    {
        return layer < 0 || layer >= L.layers || input < 0 || input >= L.inputs ? -1 : layer * L.inputs + input;
    }

    int get_input(int layer, int input, rockcat_assignment *a) const override
    {
        int i = slot(layer, input);
        if (i < 0 || !a)
            return ROCKCAT_ERR_ARGUMENT;
        const uint8_t *p = btn() + L.buttons_at + 3 * i;
        *a = rockcat_assignment{p[0], p[1], p[2]};
        return ROCKCAT_OK;
    }

    int set_input(int layer, int input, const rockcat_assignment *a) override
    {
        int i = slot(layer, input);
        if (i < 0 || !a)
            return ROCKCAT_ERR_ARGUMENT;
        uint8_t *p = btn() + L.buttons_at + 3 * i;
        p[0] = a->type;
        p[1] = a->param1;
        p[2] = a->param2;
        if (L.buttons_size)
            buttons_dirty = true;
        else
            settings_dirty = true;
        return ROCKCAT_OK;
    }

    rockcat_assignment factory(int i) const
    {
        if (L.factory_types)
            return rockcat_assignment{L.factory_types[i], 0, 0};
        const uint8_t *src = L.factory_buttons ? L.factory_buttons : L.factory_settings;
        const uint8_t *p = src + L.buttons_at + 3 * i;
        return rockcat_assignment{p[0], p[1], p[2]};
    }

    int reset_inputs() override
    {
        // nobody knows the factory buttons of this one
        if (!L.factory_types && !L.factory_buttons && L.buttons_size)
            return ROCKCAT_ERR_UNSUPPORTED;
        for (int i = 0; i < L.inputs * L.layers; ++i) {
            rockcat_assignment a = factory(i);
            uint8_t *p = btn() + L.buttons_at + 3 * i;
            p[0] = a.type;
            p[1] = a.param1;
            p[2] = a.param2;
        }
        if (L.buttons_size)
            buttons_dirty = true;
        else
            settings_dirty = true;
        return ROCKCAT_OK;
    }

    int factory_input(int layer, int input, rockcat_assignment *a) const override
    {
        int i = slot(layer, input);
        if (i < 0 || !a)
            return ROCKCAT_ERR_ARGUMENT;
        if (!L.factory_types && !L.factory_buttons && L.buttons_size)
            return ROCKCAT_ERR_UNSUPPORTED;
        *a = factory(i);
        return ROCKCAT_OK;
    }

    int get_macro(rockcat_device *dev, int layer, int input, rockcat_macro *m) const override
    {
        int i = slot(layer, input);
        if (i < 0 || !m)
            return ROCKCAT_ERR_ARGUMENT;
        if (L.macros == MACRO_NONE)
            return ROCKCAT_ERR_UNSUPPORTED;
        if (L.macros == MACRO_TYON) {
            // the firmware has no slot for the first two buttons and takes no select for them
            if (i < TYON_FIRST_MACRO_BUTTON)
                return ROCKCAT_ERR_UNSUPPORTED;
            return macro_halves_read(dev, REPORT_MACRO, index, i, m, &TYON_MACRO);
        }
        return L.macros == MACRO_HALVES ? macro_halves_read(dev, REPORT_MACRO, index, i, m) : macro_single_read(dev, REPORT_MACRO, index, i, m);
    }

    int set_macro(int layer, int input, const rockcat_macro *m) override
    {
        int i = slot(layer, input);
        if (i < 0 || !m || m->count > ROCKCAT_MACRO_KEYSTROKES)
            return ROCKCAT_ERR_ARGUMENT;
        if (L.macros == MACRO_NONE || (L.macros == MACRO_TYON && i < TYON_FIRST_MACRO_BUTTON))
            return ROCKCAT_ERR_UNSUPPORTED;
        rockcat_macro copy = *m;
        copy.profile = static_cast<uint8_t>(index);
        copy.button = static_cast<uint8_t>(i);
        for (rockcat_macro &old : macros)
            if (old.button == copy.button) {
                old = copy;
                return ROCKCAT_OK;
            }
        macros.push_back(copy);
        return ROCKCAT_OK;
    }
};

rockcat_profile *new_profile(const device_desc *desc, int index)
{
    return new classic_profile(desc, index);
}

const layout &of(rockcat_device *dev)
{
    return layout_of(dev->desc ? dev->desc->pid : 0);
}

int firmware(rockcat_device *dev, char *buf, size_t len)
{
    uint8_t info[8] = {REPORT_INFO};
    int r = get_raw(dev, info, of(dev).info_size);
    if (r != ROCKCAT_OK)
        return r;
    std::snprintf(buf, len, "%d.%02d", info[2] / 100, info[2] % 100);
    return ROCKCAT_OK;
}

int get_active(rockcat_device *dev, uint8_t *profile, uint8_t *count)
{
    const layout &L = of(dev);
    if (L.profiles == PROFILE_ONE) {
        if (profile)
            *profile = 0;
        if (count)
            *count = 1;
        return ROCKCAT_OK;
    }
    uint8_t rep[4] = {REPORT_PROFILE};
    int r = get_raw(dev, rep, L.profiles == PROFILE_4 ? 4 : 3);
    if (r != ROCKCAT_OK)
        return r;
    if (profile)
        *profile = rep[2];
    if (count)
        *count = 5;
    return ROCKCAT_OK;
}

int set_active(rockcat_device *dev, uint8_t profile)
{
    const layout &L = of(dev);
    if (L.profiles == PROFILE_ONE)
        return profile == 0 ? ROCKCAT_OK : ROCKCAT_ERR_ARGUMENT;
    if (profile >= 5)
        return ROCKCAT_ERR_ARGUMENT;
    if (L.profiles == PROFILE_3) {
        const uint8_t rep[3] = {REPORT_PROFILE, 0x03, profile};
        return set_raw(dev, rep, sizeof rep, true);
    }
    // the count goes back the way it came
    uint8_t rep[4] = {REPORT_PROFILE};
    int r = get_raw(dev, rep, sizeof rep);
    if (r != ROCKCAT_OK)
        return r;
    rep[1] = 0x04;
    rep[2] = profile;
    return set_raw(dev, rep, sizeof rep, true);
}

int no_direct(rockcat_device *)
{
    return ROCKCAT_ERR_UNSUPPORTED;
}
int no_frame(rockcat_device *, const rockcat_color *, int)
{
    return ROCKCAT_ERR_UNSUPPORTED;
}
int no_switch(rockcat_device *, bool)
{
    return ROCKCAT_ERR_UNSUPPORTED;
}
int direct_active(rockcat_device *)
{
    return 0;
}

// only the plain mouse report, like on the Kova
bool decode_event(const uint8_t *in, int n, rockcat_event *ev)
{
    if (in[0] != 0x01 || n < 2)
        return false;
    *ev = rockcat_event{ROCKCAT_EVENT_ACTIVITY, in[1], 0};
    return true;
}

// the labels only get the input number, not the device. the gui and the cli ask through rockcat_input_label with the caps,
// and profile.cpp hands it to us. so each mouse gets its own little set of functions
template <const layout &L> const char *input_label(int input)
{
    return input >= 0 && input < L.inputs ? L.input_names[input] : "?";
}
template <const layout &L> const char *led_label(int led)
{
    return led >= 0 && led < L.leds ? L.led_names[led] : "?";
}
const char *layer_label(int layer)
{
    return layer == 0 ? "Normal" : layer == 1 ? "Easy-Shift[+]" : "?";
}

// the Tyon counts its button functions its own way from 60 on (roccat-tools tyon_profile_buttons.h): gamepad buttons and
// axes for the paddle, then home / end / page up / page down / ctrl / alt at 86 to 8b, where the Kova has them at 62 to 68.
// below 60 its the shared list plus the sensitivity ones. a real one (black, firmware 1.33) has 82 83 on the paddle,
// 8a 8b right of the right button and 80 81 86 87 88 89 on the Easy-Shift layer from the factory
const char *tyon_type_label(uint8_t t)
{
    static const char *const HIGH[0x8c - 0x60] = {
        "XInput button 1", "XInput button 2", "XInput button 3", "XInput button 4",  "XInput button 5",  "XInput button 6",
        "XInput button 7", "XInput button 8", "XInput button 9", "XInput button 10", "XInput Rx up",     "XInput Rx down",
        "XInput Ry up",    "XInput Ry down",  "XInput X up",     "XInput X down",    "XInput Y up",      "XInput Y down",
        "XInput Z up",     "XInput Z down",   "DInput button 1", "DInput button 2",  "DInput button 3",  "DInput button 4",
        "DInput button 5", "DInput button 6", "DInput button 7", "DInput button 8",  "DInput button 9",  "DInput button 10",
        "DInput button 11", "DInput button 12", "DInput X up",   "DInput X down",    "DInput Y up",      "DInput Y down",
        "DInput Z up",     "DInput Z down",   "Home",            "End",              "Page up",          "Page down",
        "Left Ctrl",       "Left Alt"};
    if (t >= 0x60)
        return t < 0x8c ? HIGH[t - 0x60] : "?";
    switch (t) {
    case 0x17: return "Sensitivity cycle";
    case 0x18: return "Sensitivity up";
    case 0x19: return "Sensitivity down";
    case 0x42: return "EasyWheel: sensitivity";
    case 0x47: return "EasyWheel: Aero Flip 3D";
    case ROCKCAT_BT_EASYSHIFT_LOCK_ALL: return "?";
    default: break;
    }
    const char *name = rockcat_button_type_name(t);
    return name ? name : "?";
}

// lights from the pc are the talk fx report: [10 10 ff ff ff on zone 00 effect speed r g b r g b]. the three ff leave
// Easy-Shift and Easy-Aim alone. zone 3 shows the second colour and zone 4 the first, on both lights at once, so both get
// the same here. effect 1 is fully lit. on = 0 gives the lights back to the profile. roccat-tools has it for the Tyon and
// the Nyth (nyth_talk.h, same 16 bytes), the Kova AIMO took it the same way on a real one
constexpr uint8_t REPORT_TALK = 0x10;

int talk_lights(rockcat_device *dev, bool on, rockcat_color c)
{
    const uint8_t rep[16] = {REPORT_TALK, 0x10, 0xff, 0xff, 0xff, static_cast<uint8_t>(on ? 1 : 0), static_cast<uint8_t>(on ? 3 : 0),
                             0,           static_cast<uint8_t>(on ? 1 : 0), static_cast<uint8_t>(on ? 1 : 0),
                             c.r,         c.g,  c.b,  c.r,  c.g,  c.b};
    int r = set_raw(dev, rep, sizeof rep, false);
    return r == ROCKCAT_OK ? wait_ready_after(dev, 0) : r;
}

int talk_begin(rockcat_device *)
{
    return ROCKCAT_OK;
}

// one colour for both lights is all this report can do, the first speaks for both. no brightness either, alpha goes in
template <const layout &L> int talk_frame(rockcat_device *dev, const rockcat_color *colors, int count)
{
    if (!colors || count != L.leds)
        return ROCKCAT_ERR_ARGUMENT;
    const rockcat_color &c = colors[0];
    return talk_lights(dev, true, rockcat_color{255, static_cast<uint8_t>((c.r * c.a + 127) / 255), static_cast<uint8_t>((c.g * c.a + 127) / 255),
                                                static_cast<uint8_t>((c.b * c.a + 127) / 255)});
}

int talk_end(rockcat_device *dev)
{
    return talk_lights(dev, false, rockcat_color{0, 0, 0, 0});
}

int talk_switch(rockcat_device *dev, bool host)
{
    return host ? ROCKCAT_OK : talk_end(dev);
}

int talk_active(rockcat_device *)
{
    return 1;
}

template <const layout &L>
constexpr family_ops ops = {firmware,  get_active,    set_active,   new_profile,     no_direct,      no_frame,  no_direct,
                            no_switch, direct_active, decode_event, input_label<L>, led_label<L>, layer_label};
// the same with lights from the pc through the talk report
template <const layout &L>
constexpr family_ops talk_ops = {firmware,    get_active,  set_active,   new_profile,    talk_begin,     talk_frame<L>, talk_end,
                                 talk_switch, talk_active, decode_event, input_label<L>, led_label<L>, layer_label};

// the Kone EMP takes the talk report too, but also two simpler ones (firmware 1.17, set report handler 3896): [11 03 on]
// hands the lights to the pc, [12 08 r g b r g b] is the left and the right side, so top and bottom only
// differ in what the mouse has stored. Swarm doesnt use them. off = the effect in the mouse carries on. holding Easy-Shift still shows blue on all four
constexpr uint8_t REPORT_PC_LIGHTS = 0x11, REPORT_PC_COLORS = 0x12;

int emp_lights(rockcat_device *dev, bool pc)
{
    const uint8_t rep[3] = {REPORT_PC_LIGHTS, 3, static_cast<uint8_t>(pc)};
    int r = set_raw(dev, rep, sizeof rep, false);
    return r == ROCKCAT_OK ? wait_ready_after(dev, 0) : r;
}

int emp_begin(rockcat_device *dev)
{
    return emp_lights(dev, true);
}

int emp_frame(rockcat_device *dev, const rockcat_color *colors, int count)
{
    if (!colors || count != EMP.leds)
        return ROCKCAT_ERR_ARGUMENT;
    uint8_t rep[8] = {REPORT_PC_COLORS, 8};
    for (int side = 0; side < 2; ++side) {
        // (two different ones on a side: the average, thats what ROCKCAT_DIRECT_PAIRS promises)
        const rockcat_color &a = colors[side * 2], &b = colors[side * 2 + 1];
        auto mix = [&a, &b](uint8_t x, uint8_t y) { return static_cast<uint8_t>((x * a.a + y * b.a + 255) / 510); };
        const rockcat_color c = emp_to_leds(rockcat_color{255, mix(a.r, b.r), mix(a.g, b.g), mix(a.b, b.b)});
        rep[2 + 3 * side] = c.r;
        rep[3 + 3 * side] = c.g;
        rep[4 + 3 * side] = c.b;
    }
    int r = set_raw(dev, rep, sizeof rep, false);
    return r == ROCKCAT_OK ? wait_ready_after(dev, 0) : r;
}

int emp_end(rockcat_device *dev)
{
    return emp_lights(dev, false);
}

int emp_switch(rockcat_device *dev, bool host)
{
    return emp_lights(dev, host);
}

constexpr family_ops emp_ops = {firmware,   get_active,  set_active,   new_profile,      emp_begin,      emp_frame, emp_end,
                                emp_switch, talk_active, decode_event, input_label<EMP>, led_label<EMP>, layer_label};

// the Nyth sensor: tracking control unit (TCU, calibrated to the surface or not) and distance control unit (DCU, the
// lift-off distance) in one report, out of roccat-tools nyth_control_unit.c and nyth_tcu_calibration_assistant.c:
// [0f 06 dcu tcu 00 action]. ff in dcu or tcu = leave that one alone. a calibration is tcu 1 action 1 (start), the
// mouse says its done with the input report [03 xx 30 ..] (roccat-tools waits up to 15 s), then action 3 keeps it and
// action 4 throws it away. tcu 0 action 0 = back to how it came from the factory
constexpr uint8_t REPORT_CONTROL_UNIT = 0x0f, CU_START = 1, CU_ACCEPT = 3, CU_CANCEL = 4;
constexpr uint8_t SPECIAL_REPORT = 0x03, SPECIAL_TCU = 0x30;

int nyth_cu_write(rockcat_device *dev, uint8_t dcu, uint8_t tcu, uint8_t action)
{
    const uint8_t buf[6] = {REPORT_CONTROL_UNIT, 6, dcu, tcu, 0, action};
    return set_raw(dev, buf, sizeof buf, true);
}

int nyth_cu_read(rockcat_device *dev, uint8_t out[6])
{
    std::memset(out, 0, 6);
    out[0] = REPORT_CONTROL_UNIT;
    int r = get_raw(dev, out, 6);
    return r != ROCKCAT_OK ? r : out[0] == REPORT_CONTROL_UNIT ? ROCKCAT_OK : ROCKCAT_ERR_PROTOCOL;
}

// mode 2 = calibrated like on the Kone AIMO, 0 = factory. the Nyth has no number for its calibration, value stays 0
int nyth_tdcu_read(rockcat_device *dev, rockcat_tdcu *out)
{
    uint8_t cu[6];
    int r = nyth_cu_read(dev, cu);
    if (r != ROCKCAT_OK)
        return r;
    *out = rockcat_tdcu{static_cast<uint8_t>(cu[3] == 1 ? 2 : 0), 0, 0};
    return ROCKCAT_OK;
}

int nyth_tdcu_start(rockcat_device *dev)
{
    // whatever input reports are still waiting are from before, the one that counts comes after the start
    uint8_t junk[16];
    for (int i = 0; i < 256 && dev->io->read(junk, sizeof junk, 0) > 0; ++i) {
    }
    return nyth_cu_write(dev, 0xff, 1, CU_START);
}

int nyth_tdcu_poll(rockcat_device *dev, int *finished)
{
    *finished = 0;
    uint8_t in[16];
    for (int i = 0; i < 256; ++i) {
        int n = dev->io->read(in, sizeof in, 0);
        if (n < 0)
            return n;
        if (n == 0)
            break;
        if (n >= 3 && in[0] == SPECIAL_REPORT && in[2] == SPECIAL_TCU)
            *finished = 1;
    }
    return ROCKCAT_OK;
}

int nyth_tdcu_finish(rockcat_device *dev, int save)
{
    return nyth_cu_write(dev, 0xff, 1, save ? CU_ACCEPT : CU_CANCEL);
}

int nyth_tdcu_off(rockcat_device *dev)
{
    return nyth_cu_write(dev, 0xff, 0, 0);
}

int nyth_get_lift_off(rockcat_device *dev, int *level)
{
    uint8_t cu[6];
    int r = nyth_cu_read(dev, cu);
    if (r == ROCKCAT_OK)
        *level = cu[2];
    return r;
}

int nyth_set_lift_off(rockcat_device *dev, int level)
{
    return nyth_cu_write(dev, static_cast<uint8_t>(level), 0xff, 0);
}

constexpr calibration_ops NYTH_CALIBRATION = {nyth_tdcu_read, nyth_tdcu_start, nyth_tdcu_poll, nyth_tdcu_finish,
                                              nyth_tdcu_off,  nyth_get_lift_off, nyth_set_lift_off};
// ---- the Tyon: sensor, paddle and lights from the pc. out of roccat-tools (tyon_control_unit.c, tyon_sensor.c,
// tyon_xcelerator.c, tyon_talk.c and the two assistants) and the firmware 1.33 (set report handler 358a, sensor state
// machine 7e3c, control unit 7922, talk 9cd6), see docs/protocol/classic.md

// the special report 03 of a Tyon comes out of interface 3, another hidraw node than the one that takes the feature
// reports. a pretend one (no /dev path) has one door for everything
constexpr int TYON_EVENT_INTERFACE = 3;
transport *tyon_events(rockcat_device *dev)
{
    if (std::strncmp(dev->info.path, "/dev/", 5) != 0)
        return dev->io.get();
    if (!dev->side) {
        const std::string path = hid_sibling(dev->info.path, TYON_EVENT_INTERFACE);
        if (!path.empty())
            dev->side = transport_open_hid(path);
    }
    return dev->side.get();
}

// what is waiting there is from before
void tyon_drain(transport *ev)
{
    uint8_t junk[16];
    for (int i = 0; ev && i < 512 && ev->read(junk, sizeof junk, 0) > 0; ++i) {
    }
}

// the control unit: [0f 06 dcu tcu median action]. tcu 1 with a median (the average brightness of what the sensor
// sees, 30 x 30 pixels) and action 0 tries it out, the mouse answers [03 xx 30 01] (fine) or [03 xx 30 ff] (no good).
// action 1 keeps it. tcu 0 action 2 is back to the factory tracking. dcu and ff ff 01 sets the lift-off distance
constexpr uint8_t TYON_CU_TEST = 0, TYON_CU_ACCEPT = 1, TYON_CU_OFF = 2;
constexpr uint8_t REPORT_SENSOR = 0x0c, SENSOR_CAPTURE = 3;
constexpr size_t SENSOR_IMAGE_REPORT = 1029, SENSOR_IMAGE_AT = 3, SENSOR_PIXELS = 30 * 30;
constexpr int TYON_CAPTURES = 5, TYON_CAPTURE_TRIES = 15, TYON_VERDICT_POLLS = 30;
// dev->cal while the sensor is calibrated: how many pictures are in, the last average, pictures that came back black,
// polls since the try-out went to the mouse, and what the mouse had before (for "discard")
enum { TC_STEP, TC_VALUE, TC_TRIES, TC_WAITED, TC_DCU, TC_WAS_ON, TC_WAS_VALUE };

int tyon_cu_read(rockcat_device *dev, uint8_t out[6])
{
    std::memset(out, 0, 6);
    out[0] = REPORT_CONTROL_UNIT;
    return get_raw(dev, out, 6);
}

int tyon_cu_write(rockcat_device *dev, int dcu, int tcu, int median, int action)
{
    const uint8_t cu[6] = {REPORT_CONTROL_UNIT, 6, static_cast<uint8_t>(dcu), static_cast<uint8_t>(tcu), static_cast<uint8_t>(median),
                           static_cast<uint8_t>(action)};
    return set_raw(dev, cu, sizeof cu, true);
}

int tyon_tdcu_read(rockcat_device *dev, rockcat_tdcu *out)
{
    uint8_t cu[6];
    int r = tyon_cu_read(dev, cu);
    if (r != ROCKCAT_OK)
        return r;
    *out = rockcat_tdcu{static_cast<uint8_t>(cu[3] == 1 ? 2 : 0), 0, cu[4]};
    return ROCKCAT_OK;
}

int tyon_tdcu_start(rockcat_device *dev)
{
    uint8_t cu[6];
    int r = tyon_cu_read(dev, cu);
    if (r != ROCKCAT_OK)
        return r;
    std::memset(dev->cal, 0, sizeof dev->cal);
    dev->cal[TC_DCU] = cu[2];
    dev->cal[TC_WAS_ON] = cu[3] == 1;
    dev->cal[TC_WAS_VALUE] = cu[4];
    return ROCKCAT_OK;
}

// (firmware 1.33 hands out no real pixels: 7d0e overwrites every one with a nibble of the sensor blob at a828, the average
// is about 7 on any surface. the mouse judges the surface itself when the try-out goes in. the steps stay as roccat-tools
// has them, an older firmware may well send the real thing)
// one picture per call, the mouse has to lie still for them. the last of five counts (roccat-tools does it that way),
// one that comes back all black was read too early and is taken again
int tyon_tdcu_poll(rockcat_device *dev, int *finished)
{
    *finished = 0;
    int *c = dev->cal;
    if (c[TC_STEP] < TYON_CAPTURES) {
        const uint8_t capture[4] = {REPORT_SENSOR, SENSOR_CAPTURE, 1, 0};
        int r = set_raw(dev, capture, sizeof capture, true);
        if (r != ROCKCAT_OK)
            return r;
        dev->io->sleep_ms(200);
        std::vector<uint8_t> image(SENSOR_IMAGE_REPORT, 0);
        image[0] = REPORT_SENSOR;
        r = get_raw(dev, image.data(), image.size());
        if (r != ROCKCAT_OK)
            return r;
        unsigned sum = 0;
        for (size_t i = 0; i < SENSOR_PIXELS; ++i)
            sum += image[SENSOR_IMAGE_AT + i];
        if (sum == 0)
            return ++c[TC_TRIES] > TYON_CAPTURE_TRIES ? ROCKCAT_ERR_REJECTED : ROCKCAT_OK;
        c[TC_VALUE] = static_cast<int>(sum / SENSOR_PIXELS);
        if (++c[TC_STEP] < TYON_CAPTURES)
            return ROCKCAT_OK;
        tyon_drain(tyon_events(dev));
        return tyon_cu_write(dev, c[TC_DCU], 1, c[TC_VALUE], TYON_CU_TEST);
    }
    // the mouse says what it thinks of the surface. no word from it after a while is taken as a yes, roccat-tools
    // never waits for it at all
    uint8_t in[16];
    transport *ev = tyon_events(dev);
    for (int i = 0; ev && i < 256; ++i) {
        int n = ev->read(in, sizeof in, 0);
        if (n <= 0)
            break;
        if (n >= 4 && in[0] == SPECIAL_REPORT && in[2] == SPECIAL_TCU) {
            if (in[3] == 0xff)
                return ROCKCAT_ERR_REJECTED;
            *finished = 1;
        }
    }
    if (++c[TC_WAITED] > TYON_VERDICT_POLLS)
        *finished = 1;
    return ROCKCAT_OK;
}

// discard: what it had before goes back in. it was only being tried out, so thats the old median as a try-out again
// (the stored one is still in the flash), or the factory tracking
int tyon_tdcu_finish(rockcat_device *dev, int save)
{
    const int *c = dev->cal;
    if (save)
        return c[TC_STEP] < TYON_CAPTURES ? ROCKCAT_ERR_ARGUMENT : tyon_cu_write(dev, c[TC_DCU], 1, c[TC_VALUE], TYON_CU_ACCEPT);
    if (c[TC_STEP] < TYON_CAPTURES)
        return ROCKCAT_OK; // nothing went to the sensor yet
    return c[TC_WAS_ON] ? tyon_cu_write(dev, c[TC_DCU], 1, c[TC_WAS_VALUE], TYON_CU_TEST) : tyon_cu_write(dev, c[TC_DCU], 0, 0, TYON_CU_OFF);
}

int tyon_tdcu_off(rockcat_device *dev)
{
    uint8_t cu[6];
    int r = tyon_cu_read(dev, cu);
    return r != ROCKCAT_OK ? r : tyon_cu_write(dev, cu[2], 0, 0, TYON_CU_OFF);
}

int tyon_get_lift_off(rockcat_device *dev, int *level)
{
    uint8_t cu[6];
    int r = tyon_cu_read(dev, cu);
    if (r == ROCKCAT_OK)
        *level = cu[2];
    return r;
}

int tyon_set_lift_off(rockcat_device *dev, int level)
{
    return tyon_cu_write(dev, level, 0xff, 0xff, TYON_CU_ACCEPT);
}

// the paddle (X-Celerator): [09 08 08 ..] puts the mouse into calibration, it then sends where the paddle is about 90
// times a second as [03 00 e0 06 position] on the event interface (123 at rest on the one here). [09 08 0b min mid max]
// stores three positions, [09 08 0a ..] ends it. function 01 of that report is "reset everything", never sent from here.
// the steps are the ones of the roccat-tools assistant: 128 positions that agree within 10 are averaged for the rest
// position, then the paddle has to move 20 away upwards (smaller numbers), a second to settle, 128 for that end, and
// the same downwards. what roccat-tools calls max is the upper end, min the lower one
constexpr uint8_t INFO_PADDLE_START = 0x08, INFO_PADDLE_END = 0x0a, INFO_PADDLE_DATA = 0x0b, SPECIAL_PADDLE = 0xe0;
constexpr int PADDLE_SAMPLES = 128, PADDLE_STEADY = 10, PADDLE_MOVED = 20, PADDLE_SETTLE = 90;
enum { PC_STEP, PC_COUNT, PC_SUM, PC_LAST, PC_REST, PC_UP, PC_DOWN, PC_POSITION };
enum { PS_REST, PS_LEAVE_UP, PS_SETTLE_UP, PS_UP, PS_LEAVE_DOWN, PS_SETTLE_DOWN, PS_DOWN, PS_DONE };

int tyon_info_write(rockcat_device *dev, uint8_t function, int a, int b, int c)
{
    const uint8_t info[8] = {REPORT_INFO, 8, function, static_cast<uint8_t>(a), static_cast<uint8_t>(b), static_cast<uint8_t>(c), 0, 0};
    return set_raw(dev, info, sizeof info, true);
}

int tyon_paddle_start(rockcat_device *dev)
{
    std::memset(dev->cal, 0, sizeof dev->cal);
    dev->cal[PC_POSITION] = dev->cal[PC_LAST] = -1;
    tyon_drain(tyon_events(dev));
    return tyon_info_write(dev, INFO_PADDLE_START, 0, 0, 0);
}

void tyon_paddle_feed(int *c, int value)
{
    c[PC_POSITION] = value;
    auto collect = [&](int into) {
        if (c[PC_LAST] >= 0 && std::abs(value - c[PC_LAST]) <= PADDLE_STEADY) {
            c[PC_SUM] += value;
            if (++c[PC_COUNT] == PADDLE_SAMPLES) {
                c[into] = c[PC_SUM] / PADDLE_SAMPLES;
                c[PC_SUM] = c[PC_COUNT] = 0;
                ++c[PC_STEP];
            }
        } else {
            c[PC_SUM] = c[PC_COUNT] = 0;
        }
    };
    auto next_when = [&](bool there) {
        if (there) {
            c[PC_COUNT] = 0;
            ++c[PC_STEP];
        }
    };
    switch (c[PC_STEP]) {
    case PS_REST:        collect(PC_REST); break;
    case PS_LEAVE_UP:    next_when(value + PADDLE_MOVED < c[PC_REST]); break;
    case PS_SETTLE_UP:
    case PS_SETTLE_DOWN: next_when(++c[PC_COUNT] >= PADDLE_SETTLE); break;
    case PS_UP:          collect(PC_UP); break;
    case PS_LEAVE_DOWN:  next_when(value > c[PC_REST] + PADDLE_MOVED); break;
    case PS_DOWN:        collect(PC_DOWN); break;
    default: break;
    }
    c[PC_LAST] = value;
}

int tyon_paddle_poll(rockcat_device *dev, rockcat_paddle *out)
{
    int *c = dev->cal;
    uint8_t in[16];
    transport *ev = tyon_events(dev);
    if (!ev)
        return ROCKCAT_ERR_IO;
    for (int i = 0; i < 512; ++i) {
        int n = ev->read(in, sizeof in, 0);
        if (n < 0)
            return n;
        if (n == 0)
            break;
        if (n >= 5 && in[0] == SPECIAL_REPORT && in[2] == SPECIAL_PADDLE)
            tyon_paddle_feed(c, in[4]);
    }
    const int step = c[PC_STEP];
    out->phase = step == PS_REST ? ROCKCAT_PADDLE_REST : step <= PS_UP ? ROCKCAT_PADDLE_UP : step <= PS_DOWN ? ROCKCAT_PADDLE_DOWN : ROCKCAT_PADDLE_DONE;
    out->position = c[PC_POSITION];
    const bool collecting = step == PS_REST || step == PS_UP || step == PS_DOWN;
    out->progress = step == PS_DONE ? 100 : collecting ? c[PC_COUNT] * 100 / PADDLE_SAMPLES : 0;
    out->rest = c[PC_REST];
    out->up = c[PC_UP];
    out->down = c[PC_DOWN];
    return ROCKCAT_OK;
}

int tyon_paddle_finish(rockcat_device *dev, int save)
{
    const int *c = dev->cal;
    int r = ROCKCAT_OK;
    if (save) {
        if (c[PC_STEP] != PS_DONE)
            r = ROCKCAT_ERR_ARGUMENT;
        else
            r = tyon_info_write(dev, INFO_PADDLE_DATA, c[PC_DOWN], c[PC_REST], c[PC_UP]);
    }
    // out of calibration whatever happened, the paddle is dead until then
    int end = tyon_info_write(dev, INFO_PADDLE_END, 0, 0, 0);
    return r != ROCKCAT_OK ? r : end;
}

constexpr calibration_ops TYON_CALIBRATION = {tyon_tdcu_read,  tyon_tdcu_start,   tyon_tdcu_poll,    tyon_tdcu_finish,
                                              tyon_tdcu_off,   tyon_get_lift_off, tyon_set_lift_off, tyon_paddle_start,
                                              tyon_paddle_poll, tyon_paddle_finish};
constexpr family_ops tyon_ops = {firmware,   get_active,  set_active,   new_profile,       talk_begin,       talk_frame<TYON>,
                                 talk_end,   talk_switch, talk_active,  decode_event,      input_label<TYON>, led_label<TYON>,
                                 layer_label, tyon_type_label, nullptr, &TYON_CALIBRATION};
constexpr family_ops nyth_ops = {firmware,   get_active,  set_active,   new_profile,       talk_begin,       talk_frame<NYTH>,
                                 talk_end,   talk_switch, talk_active,  decode_event,      input_label<NYTH>, led_label<NYTH>,
                                 layer_label, nullptr,    nullptr,      &NYTH_CALIBRATION};

constexpr uint32_t bit(int n)
{
    return 1u << n;
}
constexpr uint32_t FIVE = bit(ROCKCAT_EFFECT_OFF) | bit(ROCKCAT_EFFECT_FULLY_LIT) | bit(ROCKCAT_EFFECT_BLINKING) |
                          bit(ROCKCAT_EFFECT_BREATHING) | bit(ROCKCAT_EFFECT_HEARTBEAT);
// the Kova AIMO: the five plus AIMO, which it draws itself
constexpr uint32_t KOVA_AIMO_FX = FIVE | bit(ROCKCAT_EFFECT_AIMO);
constexpr uint32_t THREE = bit(ROCKCAT_EFFECT_FULLY_LIT) | bit(ROCKCAT_EFFECT_BLINKING) | bit(ROCKCAT_EFFECT_BREATHING);
constexpr uint32_t SAVU_FX = bit(ROCKCAT_EFFECT_OFF) | bit(ROCKCAT_EFFECT_FULLY_LIT) | bit(ROCKCAT_EFFECT_BREATHING);

#define CLASSIC_CAPS_TESTED(L, tested, firmware, features, profiles, effects, speed_max)                                          \
    {ROCKCAT_KIND_MOUSE, L.family, tested, firmware, features, profiles, L.inputs, L.layers, L.leds, L.dpi_levels, L.dpi_min,       \
     L.dpi_max, L.dpi_step ? L.dpi_step : 1, {125, 250, 500, 1000, 0}, effects, 0, speed_max ? 1 : 0, speed_max, -1}
#define CLASSIC_CAPS(L, features, profiles, effects, speed_max) CLASSIC_CAPS_TESTED(L, ROCKCAT_TESTED_NO, "", features, profiles, effects, speed_max)
// a mouse whose lights the pc can set through the talk report (Nyth, Kova AIMO): what the engine draws on top of its own
// effects, the smooth colour flow among them like on the Kova. the mouse has "fully lit" stored while the engine draws
constexpr uint32_t TALK_FX = bit(ROCKCAT_EFFECT_COLOR_FLOW) | MOUSE_MORE_EFFECTS;
#define TALK_CAPS(L, tested, firmware, features, profiles, effects, speed_max)                                                    \
    {ROCKCAT_KIND_MOUSE, L.family, tested, firmware, (features) | ROCKCAT_HAS_DIRECT_LIGHT, profiles, L.inputs, L.layers, L.leds,  \
     L.dpi_levels, L.dpi_min, L.dpi_max, L.dpi_step ? L.dpi_step : 1, {125, 250, 500, 1000, 0}, (effects) | TALK_FX, TALK_FX, 1,  \
     speed_max, ROCKCAT_EFFECT_FULLY_LIT}

constexpr uint32_t MOUSE = ROCKCAT_HAS_DPI | ROCKCAT_HAS_RGB;
constexpr uint32_t NYTH_SENSOR = ROCKCAT_HAS_CALIBRATION | ROCKCAT_HAS_CALIBRATION_OFF | ROCKCAT_HAS_LIFT_OFF;
// the Tyon: everything the Nyth sensor has, sensitivity, the paddle, and the pc can set its lights. the smooth colour flow
// is drawn by the engine like on the Kova, the mouse has "fully lit" stored meanwhile
constexpr uint32_t TYON_FEATURES = MOUSE | ROCKCAT_HAS_MACROS | ROCKCAT_HAS_EASYSHIFT | NYTH_SENSOR | ROCKCAT_HAS_SENSITIVITY |
                                   ROCKCAT_HAS_PADDLE | ROCKCAT_HAS_DIRECT_LIGHT;
#define TYON_CAPS(tested, firmware)                                                                                               \
    {ROCKCAT_KIND_MOUSE, TYON.family, tested, firmware, TYON_FEATURES, 5, TYON.inputs, TYON.layers, TYON.leds, TYON.dpi_levels,     \
     TYON.dpi_min, TYON.dpi_max, TYON.dpi_step, {125, 250, 500, 1000, 0},                                                \
     FIVE | bit(ROCKCAT_EFFECT_COLOR_FLOW) | MOUSE_MORE_EFFECTS, bit(ROCKCAT_EFFECT_COLOR_FLOW) | MOUSE_MORE_EFFECTS, 1, 3,         \
     ROCKCAT_EFFECT_FULLY_LIT}

const device_desc DEVICES[] = {
    // the black one is on the desk here and does what it should. the white one is the same mouse in another shell
    {0x2e7c, "ROCCAT Nyth Black", &nyth_ops, nullptr, 0x06,
     TALK_CAPS(NYTH, ROCKCAT_TESTED_HARDWARE, "1.38", MOUSE | ROCKCAT_HAS_MACROS | ROCKCAT_HAS_EASYSHIFT | NYTH_SENSOR, 5, FIVE, 3)},
    {0x2e7d, "ROCCAT Nyth White", &nyth_ops, nullptr, 0x06, TALK_CAPS(NYTH, ROCKCAT_TESTED_NO, "", MOUSE | ROCKCAT_HAS_MACROS | ROCKCAT_HAS_EASYSHIFT | NYTH_SENSOR, 5, FIVE, 3)},
    // a black one (firmware 1.33) was here: settings, both button layers, lights and profiles read back and seen on the mouse,
    // every button pressed. the white one is the same mouse in another shell
    {0x2e4a, "ROCCAT Tyon Black", &tyon_ops, nullptr, 0x06,
     TYON_CAPS(ROCKCAT_TESTED_HARDWARE, "1.33")},
    {0x2e4b, "ROCCAT Tyon White", &tyon_ops, nullptr, 0x06, TYON_CAPS(ROCKCAT_TESTED_NO, "")},
    {0x2c38, "ROCCAT Kiro", &ops<KIRO>, nullptr, 0x06, CLASSIC_CAPS(KIRO, MOUSE, 1, THREE, 3)},
    // firmware 1.17 was here: everything written and read back
    {0x2e24, "ROCCAT Kone EMP", &emp_ops, nullptr, 0x06,
     TALK_CAPS(EMP, ROCKCAT_TESTED_HARDWARE, "1.17", MOUSE | ROCKCAT_HAS_MACROS | ROCKCAT_HAS_EASYSHIFT | ROCKCAT_HAS_SENSITIVITY | ROCKCAT_DIRECT_PAIRS, 5, FIVE, 3)},
    {0x2dcd, "ROCCAT Kone Pure Owl-Eye", &ops<OWL>, nullptr, 0x06, CLASSIC_CAPS(OWL, MOUSE | ROCKCAT_HAS_MACROS | ROCKCAT_HAS_EASYSHIFT, 5, FIVE, 3)},
    // two ids in Swarms list, which one is the dongle and which the cable nobody here knows
    {0x2e4c, "ROCCAT Leadr", &ops<LEADR>, nullptr, 0x06, CLASSIC_CAPS(LEADR, MOUSE | ROCKCAT_HAS_MACROS | ROCKCAT_HAS_EASYSHIFT, 5, FIVE, 3)},
    {0x2e4e, "ROCCAT Leadr", &ops<LEADR>, nullptr, 0x06, CLASSIC_CAPS(LEADR, MOUSE | ROCKCAT_HAS_MACROS | ROCKCAT_HAS_EASYSHIFT, 5, FIVE, 3)},
    // three colours in Swarms list (its module comes as KOVA_AIMO_BLACK and _WHITE, the monitor has a gray class too). the black
    // one (2cf1) was read here, firmware 1.03: AIMO (9) runs in the mouse itself, all five profiles had speed 6. speed 1 to 10 is
    // the slider Swarm shows for mice (utility.dll, the effect panel of CMouse_Effect_Setting, FUN_65e5dd20(.., 10, 1))
    {0x2cf1, "ROCCAT Kova AIMO", &talk_ops<KOVA_AIMO>, nullptr, 0x06,
     TALK_CAPS(KOVA_AIMO, ROCKCAT_TESTED_HARDWARE, "1.03", MOUSE | ROCKCAT_HAS_MACROS | ROCKCAT_HAS_EASYSHIFT, 5, KOVA_AIMO_FX, 10)},
    {0x2cf2, "ROCCAT Kova AIMO", &talk_ops<KOVA_AIMO>, nullptr, 0x06, TALK_CAPS(KOVA_AIMO, ROCKCAT_TESTED_NO, "", MOUSE | ROCKCAT_HAS_MACROS | ROCKCAT_HAS_EASYSHIFT, 5, KOVA_AIMO_FX, 10)},
    {0x2cf3, "ROCCAT Kova AIMO", &talk_ops<KOVA_AIMO>, nullptr, 0x06, TALK_CAPS(KOVA_AIMO, ROCKCAT_TESTED_NO, "", MOUSE | ROCKCAT_HAS_MACROS | ROCKCAT_HAS_EASYSHIFT, 5, KOVA_AIMO_FX, 10)},
    {0x2d5a, "ROCCAT Savu", &ops<SAVU>, nullptr, 0x06, CLASSIC_CAPS(SAVU, MOUSE | ROCKCAT_HAS_EASYSHIFT, 5, SAVU_FX, 0)},
};
const device_registration reg(DEVICES, static_cast<int>(sizeof DEVICES / sizeof DEVICES[0]));

#include "classic_sim.inc"

} // namespace
