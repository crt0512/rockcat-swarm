// used by the gui (a key press in the window) and the library (typing macros)
#pragma once

#include <cstdint>

// HID usage of a key -> linux input code (what the kernel makes of it, hid-input.c). the other way round is what a
// key press in the window tells us: GDK gives the linux code plus 8
inline constexpr uint8_t HID_TO_EVDEV[0x74] = {
    0,   0,   0,   0,   30,  48,  46,  32,  18,  33,  34,  35,  23,  36,  37,  38,  // 0x00
    50,  49,  24,  25,  16,  19,  31,  20,  22,  47,  17,  45,  21,  44,  2,   3,   // 0x10
    4,   5,   6,   7,   8,   9,   10,  11,  28,  1,   14,  15,  57,  12,  13,  26,  // 0x20
    27,  43,  43,  39,  40,  41,  51,  52,  53,  58,  59,  60,  61,  62,  63,  64,  // 0x30
    65,  66,  67,  68,  87,  88,  99,  70,  119, 110, 102, 104, 111, 107, 109, 106, // 0x40
    105, 108, 103, 69,  98,  55,  74,  78,  96,  79,  80,  81,  75,  76,  77,  71,  // 0x50
    72,  73,  82,  83,  86,  127, 116, 117, 183, 184, 185, 186, 187, 188, 189, 190, // 0x60
    191, 192, 193, 194,                                                             // 0x70
};
struct hid_evdev { uint8_t usage, evdev; };
inline constexpr hid_evdev MORE_KEYS[] = {
    {0x87, 89}, {0x88, 93}, {0x89, 124}, {0x8a, 92}, {0x8b, 94},
    {0xe0, 29}, {0xe1, 42}, {0xe2, 56}, {0xe3, 125}, {0xe4, 97}, {0xe5, 54}, {0xe6, 100}, {0xe7, 126},
};
