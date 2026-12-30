// how a button is written down on the Kain and everything ROCCAT built after it (the Kone XP Air has the same four bytes): [b0 b1 code group].
// docs/protocol/kain.md has the whole table
#pragma once

#include "rockcat/rockcat.h"

#include <cstdint>
#include <cstring>

namespace kain_slots {

// types of our own for what the shared table has no number for. the numbers are the ones the Swarm monitor gives them
constexpr uint8_t T_FAVORITES = 0x7f, T_SEARCH = 0x80, T_HOME_PAGE = 0x81, T_STOP_LOADING = 0x82, T_REFRESH = 0x83, T_NEW_TAB = 0x84,
                  T_NEW_WINDOW = 0x85, T_COMPUTER = 0x86, T_AERO_FLIP = 0x47, T_CAPS_LOCK = 0x6f;
// a slot this file doesnt know: it stays on the mouse the way it is, nobody can pick it
constexpr uint8_t T_OTHER = 0xff;

struct slot_map {
    uint8_t group, code, type;
};
// all of these were pressed on a real 120 and did what the type says. media 02 03 04 only tell the pc ([03 00 f0 code 06
// down]) and Swarm pressed the key, nobody here does that, so they show but cant be picked
constexpr slot_map MAP[] = {
    {0x01, 0x01, ROCKCAT_BT_CLICK},           {0x01, 0x02, ROCKCAT_BT_MENU},           {0x01, 0x03, ROCKCAT_BT_UNIVERSAL_SCROLL},
    {0x01, 0x04, ROCKCAT_BT_DOUBLE_CLICK},    {0x01, 0x05, ROCKCAT_BT_BROWSER_FORWARD}, {0x01, 0x06, ROCKCAT_BT_BROWSER_BACKWARD},
    {0x01, 0x07, ROCKCAT_BT_TILT_LEFT},       {0x01, 0x08, ROCKCAT_BT_TILT_RIGHT},     {0x01, 0x09, ROCKCAT_BT_SCROLL_UP},
    {0x01, 0x0a, ROCKCAT_BT_SCROLL_DOWN},     {0x02, 0x01, ROCKCAT_BT_DPI_CYCLE},      {0x02, 0x02, ROCKCAT_BT_DPI_UP},
    {0x02, 0x03, ROCKCAT_BT_DPI_DOWN},        {0x03, 0x02, ROCKCAT_BT_PREV_TRACK},     {0x03, 0x03, ROCKCAT_BT_NEXT_TRACK},
    {0x03, 0x04, ROCKCAT_BT_PLAY_PAUSE},      {0x03, 0x07, ROCKCAT_BT_VOLUME_UP},      {0x03, 0x08, ROCKCAT_BT_VOLUME_DOWN},
    {0x03, 0x09, T_HOME_PAGE},                {0x03, 0x0a, T_FAVORITES},               {0x03, 0x0b, T_SEARCH},
    {0x03, 0x0c, T_STOP_LOADING},             {0x03, 0x0d, T_REFRESH},                 {0x03, 0x0e, T_NEW_TAB},
    {0x03, 0x0f, T_NEW_WINDOW},               {0x03, 0x10, T_COMPUTER},                {0x04, 0x03, ROCKCAT_BT_HOME},
    {0x04, 0x04, ROCKCAT_BT_END},             {0x04, 0x05, ROCKCAT_BT_PAGE_UP},        {0x04, 0x06, ROCKCAT_BT_PAGE_DOWN},
    {0x04, 0x07, ROCKCAT_BT_LEFT_CTRL},       {0x04, 0x08, ROCKCAT_BT_LEFT_SHIFT},     {0x04, 0x09, ROCKCAT_BT_LEFT_ALT},
    {0x04, 0x0a, ROCKCAT_BT_WINDOWS_KEY},     {0x04, 0x0b, T_CAPS_LOCK},               {0x08, 0x01, ROCKCAT_BT_PROFILE_CYCLE},
    {0x08, 0x02, ROCKCAT_BT_PROFILE_UP},      {0x08, 0x03, ROCKCAT_BT_PROFILE_DOWN},   {0x08, 0x04, ROCKCAT_BT_PROFILE_1},
    {0x08, 0x05, ROCKCAT_BT_PROFILE_2},       {0x08, 0x06, ROCKCAT_BT_PROFILE_3},      {0x08, 0x07, ROCKCAT_BT_PROFILE_4},
    {0x08, 0x08, ROCKCAT_BT_PROFILE_5},       {0x09, 0x03, ROCKCAT_BT_EASYWHEEL_DPI},  {0x09, 0x05, ROCKCAT_BT_EASYWHEEL_ALT_TAB},
    {0x09, 0x06, T_AERO_FLIP},                {0x0a, 0x01, ROCKCAT_BT_EASYSHIFT},
};
constexpr uint8_t G_KEY = 0x06, G_KEYS = 0x04; // [00 key modifiers 06], and the fixed keys group (insert, delete come as a shortcut)
constexpr uint8_t KEY_INSERT = 0x49, KEY_DELETE = 0x4c;

// the modifiers of group 06 are the hid ones (01 ctrl 02 shift 04 alt 08 win), ours are ROCKCAT_MOD_*
inline uint8_t mods_from_hid(uint8_t m)
{
    return static_cast<uint8_t>(((m & 0x01) ? ROCKCAT_MOD_CTRL : 0) | ((m & 0x02) ? ROCKCAT_MOD_SHIFT : 0) |
                                ((m & 0x04) ? ROCKCAT_MOD_ALT : 0) | ((m & 0x08) ? ROCKCAT_MOD_WIN : 0));
}
inline uint8_t mods_to_hid(uint8_t m)
{
    return static_cast<uint8_t>(((m & ROCKCAT_MOD_CTRL) ? 0x01 : 0) | ((m & ROCKCAT_MOD_SHIFT) ? 0x02 : 0) |
                                ((m & ROCKCAT_MOD_ALT) ? 0x04 : 0) | ((m & ROCKCAT_MOD_WIN) ? 0x08 : 0));
}

inline rockcat_assignment slot_decode(const uint8_t *s, int layer)
{
    const uint8_t group = s[3], code = s[2];
    if (group == 0 || (group == 0x01 && code == 0))
        return rockcat_assignment{static_cast<uint8_t>(layer ? ROCKCAT_BT_UNUSED : ROCKCAT_BT_DISABLED), 0, 0};
    if (group == G_KEY)
        return rockcat_assignment{ROCKCAT_BT_SHORTCUT, mods_from_hid(code), s[1]};
    if (group == G_KEYS && (code == 1 || code == 2))
        return rockcat_assignment{ROCKCAT_BT_SHORTCUT, 0, code == 1 ? KEY_INSERT : KEY_DELETE};
    for (const slot_map &m : MAP)
        if (m.group == group && m.code == code)
            return rockcat_assignment{m.type, 0, 0};
    return rockcat_assignment{T_OTHER, 0, 0};
}

// false for what cant go into a slot (a type nobody knows here, or one the mouse only tells the pc about)
inline bool slot_encode(const rockcat_assignment &a, uint8_t *s)
{
    std::memset(s, 0, 4);
    switch (a.type) {
    case ROCKCAT_BT_UNUSED:
    case ROCKCAT_BT_DISABLED:
        return true;
    case ROCKCAT_BT_SHORTCUT:
        if (a.param2 == 0)
            return false;
        s[1] = a.param2;
        s[2] = mods_to_hid(a.param1);
        s[3] = G_KEY;
        return true;
    case ROCKCAT_BT_PREV_TRACK:
    case ROCKCAT_BT_NEXT_TRACK:
    case ROCKCAT_BT_PLAY_PAUSE:
    case T_OTHER:
        return false;
    default:
        for (const slot_map &m : MAP)
            if (m.type == a.type) {
                s[2] = m.code;
                s[3] = m.group;
                return true;
            }
        return false;
    }
}

inline const char *type_label(uint8_t type)
{
    switch (type) {
    case T_FAVORITES:    return "Browser favorites";
    case T_SEARCH:       return "Browser search";
    case T_HOME_PAGE:    return "Browser home";
    case T_STOP_LOADING: return "Browser stop";
    case T_REFRESH:      return "Browser refresh";
    case T_NEW_TAB:      return "New tab (Ctrl+T)";
    case T_NEW_WINDOW:   return "New window (Ctrl+N)";
    case T_COMPUTER:     return "My computer";
    case T_AERO_FLIP:    return "EasyWheel: win+tab";
    case T_CAPS_LOCK:    return "Caps Lock";
    case T_OTHER:        return "Something else (left as it is)";
    case ROCKCAT_BT_UNUSED:
    case ROCKCAT_BT_DISABLED:
    case ROCKCAT_BT_SHORTCUT:
        return rockcat_button_type_name(type);
    default:
        for (const slot_map &m : MAP)
            if (m.type == type)
                return rockcat_button_type_name(type);
        return "?";
    }
}

// the media keys that only tell the pc, and the slots nobody here knows, show up but cant be picked
inline bool type_settable(uint8_t type)
{
    uint8_t s[4];
    return slot_encode(rockcat_assignment{type, 0, 0x04}, s);
}

} // namespace kain_slots
