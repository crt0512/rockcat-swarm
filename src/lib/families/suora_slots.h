// what the key slots of the Suora and the Suora FX have in common: media keys, system keys, modifiers
#pragma once

#include "../devices.h"
#include "../keyboards.h"

#include <cstdint>

namespace suora {

// consumer usages <-> Ryos function codes (the names rockcat uses for keyboards)
constexpr uint16_t CONSUMER[][2] = {{0x18a, 0xc0}, {0x192, 0xc1}, {0x194, 0xc2}, {0x221, 0xc4}, {0x223, 0xc5}, {0x224, 0xc6},
                                    {0x225, 0xc7}, {0x226, 0xc8}, {0x227, 0xc9}, {0x22a, 0xca}, {0x183, 0xcb}, {0x0cd, 0xcc}, {0x0b5, 0xcd},
                                    {0x0b6, 0xce}, {0x0b7, 0xcf}, {0x0e9, 0xd0}, {0x0ea, 0xd1}, {0x0e2, 0xd2}};
// shutdown, sleep, wake
constexpr uint8_t SYSTEM[][2] = {{1, 0x81}, {2, 0x82}, {4, 0x83}};
// modifiers as HID usages in the slot <-> Ryos shortcut mask (bit 0 ctrl, 1 shift, 2 alt, 3 win)
constexpr uint8_t MODIFIER[][2] = {{0xe0, 0x01}, {0xe1, 0x02}, {0xe2, 0x04}, {0xe3, 0x08}};
constexpr uint8_t KEPT = 0xfe; // anything else: [KEPT, type, key], stays as it is

inline uint8_t mask_of(uint8_t usage)
{
    for (const auto &m : MODIFIER)
        if (m[0] == usage)
            return m[1];
    return 0;
}

// the function code of a consumer usage, 0 = no name for it
inline uint8_t function_of(uint16_t usage)
{
    for (const auto &c : CONSUMER)
        if (c[0] == usage)
            return static_cast<uint8_t>(c[1]);
    return 0;
}

// and back, 0 = not a media key
inline uint16_t consumer_of(uint8_t function)
{
    for (const auto &c : CONSUMER)
        if (c[1] == function)
            return c[0];
    return 0;
}

// the slots that are a key in some layout of the picture, the rest are empty places in the keyboard matrix
inline bool on_board(const keyboard_layout &board, int slot)
{
    for (int r = 0; r < board.region_count; ++r)
        for (int i = 0; i < board.regions[r].count; ++i)
            if (board.regions[r].keys[i].led == slot)
                return true;
    return false;
}

// a shortcut mask into the two modifier places of a slot. false = more than two
inline bool two_modifiers(uint8_t mask, uint8_t *first, uint8_t *second)
{
    uint8_t mods[2] = {0, 0};
    int n = 0;
    for (const auto &m : MODIFIER)
        if (mask & m[1]) {
            if (n == 2)
                return false;
            mods[n++] = m[0];
        }
    *first = mods[0];
    *second = mods[1];
    return true;
}

inline bool is_function(uint8_t t) { return RYOS_FAMILY.type_is_function(t); }
inline const char *type_label(uint8_t t) { return t == KEPT ? "kept" : RYOS_FAMILY.type_label(t); }
inline bool type_is_function(uint8_t t) { return t == KEPT || is_function(t); }

} // namespace suora
