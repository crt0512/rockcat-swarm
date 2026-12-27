// the way every Swarm era ROCCAT device wants to be talked to, mice and keyboards alike:
// feature reports, a "select" on report 04 before reading per profile data, and polling 04 after a write until it stops saying busy
#pragma once

#include "rockcat/rockcat.h"

#include <cstddef>
#include <cstdint>

constexpr uint8_t REPORT_CONTROL = 0x04;

// buf[0] is the report id. complains with ROCKCAT_ERR_PROTOCOL when something else comes back
int get_raw(rockcat_device *dev, uint8_t *buf, size_t len);
// wait = ask the device afterwards whether it took it (1 ready, 2 didnt like the data, 3 busy)
int set_raw(rockcat_device *dev, const uint8_t *buf, size_t len, bool wait);
int wait_ready(rockcat_device *dev);
int wait_ready_after(rockcat_device *dev, int first_delay_ms);
// [04 a b] + status wait. what a and b mean is up to the family, usually profile and "which report next"
int select_data(rockcat_device *dev, uint8_t a, uint8_t b);
// for a board that only takes frames from the pc while the right effect is stored (the Vulcan TKL drops them with fully lit or
// colour wave in it): host = true stores the carrier in the active profile and remembers on the pc what was there, false puts that
// back. writes nothing when the carrier or AIMO sits there already, which is what it has whenever the engine is on
// (aimo_too = false: only the carrier will do, for a device nobody has seen taking frames with AIMO stored)
int park_effect(rockcat_device *dev, bool host, bool aimo_too = true);
// firmware version out of an info report [id size version ...], 131 = 1.31. bcdDevice when the device doesnt answer it
int info_firmware(rockcat_device *dev, uint8_t report, uint8_t size, char *buf, size_t len);
// last two bytes = sum of everything before them, little endian
void put_checksum(uint8_t *buf, size_t len);
bool checksum_ok(const uint8_t *buf, size_t len);
uint16_t get16(const uint8_t *p);
void put16(uint8_t *p, uint16_t v);

// a macro the way the Kova 2016 and the Ryos MK FX keep it: too big for one report, so it travels as two halves of 1024 bytes
// in the same report id. reading wants [04 profile|10 slot] and [04 profile|20 slot] in front, writing just sends [id 01 ...] and [id 02 ...]
// a slot nobody ever wrote to comes back as an empty macro and not as an error
// form = a mouse that does it a bit differently (the Tyon), nullptr = the Kova way
struct macro_form {
    // the names are 24 unused bytes, 24 of set name and 24 of macro name instead of 40 and 32. the rest sits where it always does
    bool short_names;
    // the device says "ready" long before it is done flashing a half, so thats how long to leave it alone after the first
    // and after the second one. 0 = believe the status report
    int half_delay_ms, done_delay_ms;
};
int macro_halves_read(rockcat_device *dev, uint8_t report, int profile, int slot, rockcat_macro *m, const macro_form *form = nullptr);
int macro_halves_write(rockcat_device *dev, uint8_t report, const rockcat_macro &m, const macro_form *form = nullptr);

// the same macro as one report (Sova and friends): [id size16 macro... sum sum], 2002 bytes. reading wants [04 profile slot] in front
constexpr size_t MACRO_SINGLE_SIZE = 3 + 77 + 4 * ROCKCAT_MACRO_KEYSTROKES + 2;
int macro_single_read(rockcat_device *dev, uint8_t report, int profile, int slot, rockcat_macro *m);
int macro_single_write(rockcat_device *dev, uint8_t report, const rockcat_macro &m);
