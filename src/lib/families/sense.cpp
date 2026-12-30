// Sense AIMO, the mousepad with a light left and right (343a, the wide one is 343b). not the usual conversation at all: no select, no status,
// no checksum, just reports that say what they mean. started out as the RoccatSenseAimo controller of OpenRGB, the five profiles are from the
// Swarm monitor and a real 343a (firmware 1.16). nobody here has the wide one, Swarm uses the same code for both though. docs/protocol/sense.md

#include "../internal.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <mutex>

namespace {

constexpr uint8_t REPORT_VERSION = 0x01, REPORT_MODE = 0x02, REPORT_FRAME = 0x03, REPORT_ALL = 0x06;
constexpr int LEDS = 2, PROFILES = 5, WRITE_GAP_MS = 15;
constexpr size_t MODE_SIZE = 19, ALL_SIZE = 96;
// [02 profile], per light [mode speed brightness 00 r g b ff], then the colour theme of Swarm (kept)
enum : size_t { L_MODE = 0, L_SPEED = 1, L_BRIGHTNESS = 2, L_RED = 4, L_ALPHA = 7 };
constexpr size_t light_at(int led) { return 2 + 8 * static_cast<size_t>(led); }
// 06 has all five in a row, each one is a 02 without its id and a 00 behind it
constexpr size_t RECORD_SIZE = MODE_SIZE - 1;
constexpr size_t record_at(int profile) { return 1 + (RECORD_SIZE + 1) * static_cast<size_t>(profile); }

// 02 answers with the active profile, number included
int active_profile(rockcat_device *dev, uint8_t *profile)
{
    uint8_t now[MODE_SIZE] = {REPORT_MODE};
    const int r = get_raw(dev, now, sizeof now);
    if (r != ROCKCAT_OK)
        return r;
    if (now[1] >= PROFILES)
        return ROCKCAT_ERR_PROTOCOL;
    *profile = now[1];
    return ROCKCAT_OK;
}

int send(rockcat_device *dev, const uint8_t *rep, size_t len)
{
    const int r = set_raw(dev, rep, len, false);
    if (r == ROCKCAT_OK)
        dev->io->sleep_ms(WRITE_GAP_MS);
    return r;
}

// the pad counts from 0 (fast) to 255 (slow), here its 1 to 11 with 11 fast. 7 is what OpenRGB starts with, thats an 11
int speed_from_pad(uint8_t v) { return 11 - (v * 10 + 127) / 255; }
uint8_t speed_to_pad(int v) { return static_cast<uint8_t>((11 - v) * 255 / 10); }

struct sense_profile final : rockcat_profile {
    uint8_t mode[MODE_SIZE] = {};
    bool dirty = false;

    using rockcat_profile::rockcat_profile;

    const rockcat_caps &caps() const { return desc->caps; }
    rockcat_profile *clone() const override { return new sense_profile(*this); }

    int read(rockcat_device *dev) override
    {
        uint8_t all[ALL_SIZE] = {REPORT_ALL};
        const int r = get_raw(dev, all, sizeof all);
        if (r != ROCKCAT_OK)
            return r;
        mode[0] = REPORT_MODE;
        std::memcpy(mode + 1, all + record_at(index), RECORD_SIZE);
        mode[1] = static_cast<uint8_t>(index);
        dirty = false;
        return ROCKCAT_OK;
    }

    // 02 stores a profile but also switches to it, so one that isnt active has to go in through 06
    int write(rockcat_device *dev) override
    {
        if (!dirty)
            return ROCKCAT_OK;
        uint8_t active = 0;
        int r = active_profile(dev, &active);
        if (r != ROCKCAT_OK)
            return r;
        mode[1] = static_cast<uint8_t>(index);
        if (index == active) {
            r = send(dev, mode, sizeof mode);
        } else {
            uint8_t all[ALL_SIZE] = {REPORT_ALL};
            r = get_raw(dev, all, sizeof all);
            if (r != ROCKCAT_OK)
                return r;
            std::memcpy(all + record_at(index), mode + 1, RECORD_SIZE);
            r = send(dev, all, sizeof all);
        }
        if (r == ROCKCAT_OK)
            dirty = false;
        return r;
    }

    int set_index(int i) override
    {
        if (i < 0 || i >= PROFILES)
            return ROCKCAT_ERR_ARGUMENT;
        if (i != index)
            dirty = true;
        index = i;
        return ROCKCAT_OK;
    }

    void export_payload(std::vector<uint8_t> &out) const override { out.insert(out.end(), mode, mode + sizeof mode); }

    int import_payload(const uint8_t *buf, size_t len) override
    {
        if (len != sizeof mode || buf[0] != REPORT_MODE)
            return ROCKCAT_ERR_ARGUMENT;
        std::memcpy(mode, buf, len);
        dirty = true;
        return ROCKCAT_OK;
    }

    int get_int(rockcat_setting which, int *value) const override
    {
        if (!value)
            return ROCKCAT_ERR_ARGUMENT;
        // every light has these for itself, nothing here sets them apart
        const uint8_t *l = mode + light_at(0);
        switch (which) {
        case ROCKCAT_SET_EFFECT:       *value = l[L_MODE]; break;
        case ROCKCAT_SET_EFFECT_SPEED: *value = speed_from_pad(l[L_SPEED]); break;
        case ROCKCAT_SET_BRIGHTNESS:   *value = l[L_BRIGHTNESS]; break;
        default:                       return ROCKCAT_ERR_UNSUPPORTED;
        }
        return ROCKCAT_OK;
    }

    int set_int(rockcat_setting which, int value) override
    {
        const rockcat_caps &c = caps();
        size_t at = 0;
        switch (which) {
        case ROCKCAT_SET_EFFECT:
            if (value < 0 || value >= ROCKCAT_EFFECT_COUNT)
                return ROCKCAT_ERR_ARGUMENT;
            // 9 is what a new pad has, so it has to be able to go back in after the pc drew. what it shows then nobody here knows
            if (value != ROCKCAT_EFFECT_AIMO && (c.software_effects & (1ull << value)))
                return ROCKCAT_ERR_UNSUPPORTED;
            if (!(c.effects & (1ull << value)) && value != c.carrier_effect)
                return ROCKCAT_ERR_ARGUMENT;
            at = L_MODE;
            break;
        case ROCKCAT_SET_EFFECT_SPEED:
            if (value < c.effect_speed_min || value > c.effect_speed_max)
                return ROCKCAT_ERR_ARGUMENT;
            // an odd value that already means this speed stays as it is
            value = speed_from_pad(mode[light_at(0) + L_SPEED]) == value ? mode[light_at(0) + L_SPEED] : speed_to_pad(value);
            at = L_SPEED;
            break;
        case ROCKCAT_SET_BRIGHTNESS:
            if (value < 0 || value > 255)
                return ROCKCAT_ERR_ARGUMENT;
            at = L_BRIGHTNESS;
            break;
        default:
            return ROCKCAT_ERR_UNSUPPORTED;
        }
        for (int i = 0; i < LEDS; ++i)
            mode[light_at(i) + at] = static_cast<uint8_t>(value);
        dirty = true;
        return ROCKCAT_OK;
    }

    int get_led(int led, rockcat_color *c, int *enabled) const override
    {
        if (led < 0 || led >= LEDS)
            return ROCKCAT_ERR_ARGUMENT;
        const uint8_t *l = mode + light_at(led);
        if (c)
            *c = rockcat_color{l[L_ALPHA], l[L_RED], l[L_RED + 1], l[L_RED + 2]};
        if (enabled)
            *enabled = l[L_ALPHA] != 0;
        return ROCKCAT_OK;
    }

    int set_led(int led, rockcat_color c, int enabled) override
    {
        if (led < 0 || led >= LEDS)
            return ROCKCAT_ERR_ARGUMENT;
        uint8_t *l = mode + light_at(led);
        l[L_RED] = c.r;
        l[L_RED + 1] = c.g;
        l[L_RED + 2] = c.b;
        l[L_ALPHA] = enabled ? c.a : 0;
        dirty = true;
        return ROCKCAT_OK;
    }
};

rockcat_profile *new_profile(const device_desc *desc, int index) { return new sense_profile(desc, index); }

// two bytes that read as they are, 01 16 = 1.16
int firmware(rockcat_device *dev, char *buf, size_t len)
{
    uint8_t info[5] = {REPORT_VERSION};
    const int r = get_raw(dev, info, sizeof info);
    if (r == ROCKCAT_OK)
        std::snprintf(buf, len, "%x.%02x", info[1], info[2]);
    return r;
}

int get_active(rockcat_device *dev, uint8_t *profile, uint8_t *count)
{
    uint8_t now = 0;
    const int r = active_profile(dev, &now);
    if (r != ROCKCAT_OK)
        return r;
    if (profile)
        *profile = now;
    if (count)
        *count = PROFILES;
    return ROCKCAT_OK;
}

// Swarm sends a 04 with the number afterwards, but that one does nothing on its own. the 02 is what switches
int set_active(rockcat_device *dev, uint8_t profile)
{
    if (profile >= PROFILES)
        return ROCKCAT_ERR_ARGUMENT;
    uint8_t now = 0;
    const int r = active_profile(dev, &now);
    if (r != ROCKCAT_OK || now == profile)
        return r;
    sense_profile p(dev->desc, profile);
    const int read = p.read(dev);
    return read == ROCKCAT_OK ? send(dev, p.mode, sizeof p.mode) : read;
}

// it takes frames while 11 is stored as the mode, thats what OpenRGB does before it draws. the one it had comes back afterwards
int direct_begin(rockcat_device *dev) { return park_effect(dev, true, false); }
int direct_end(rockcat_device *dev) { return park_effect(dev, false, false); }
int direct_switch(rockcat_device *dev, bool on) { return park_effect(dev, on, false); }
int direct_active(rockcat_device *) { return 1; }

int direct_frame(rockcat_device *dev, const rockcat_color *colors, int count)
{
    if (!colors || count != LEDS)
        return ROCKCAT_ERR_ARGUMENT;
    uint8_t rep[9] = {REPORT_FRAME};
    for (int i = 0; i < LEDS; ++i) {
        const rockcat_color &c = colors[i];
        rep[1 + 4 * i] = static_cast<uint8_t>((c.r * c.a + 127) / 255);
        rep[2 + 4 * i] = static_cast<uint8_t>((c.g * c.a + 127) / 255);
        rep[3 + 4 * i] = static_cast<uint8_t>((c.b * c.a + 127) / 255);
        rep[4 + 4 * i] = 0xff;
    }
    return set_raw(dev, rep, sizeof rep, false);
}

bool decode_event(const uint8_t *, int, rockcat_event *) { return false; }
const char *no_label(int) { return "?"; }
const char *led_label(int led) { return led == 0 ? "Left" : led == 1 ? "Right" : "?"; }

const family_ops SENSE_FAMILY = {firmware,   get_active,    set_active,    new_profile,  direct_begin, direct_frame, direct_end,
                                 direct_switch, direct_active, decode_event, no_label,     led_label,    no_label};

constexpr uint64_t bit(int n) { return 1ull << n; }
constexpr uint64_t DRAWN = bit(ROCKCAT_EFFECT_AIMO) | bit(ROCKCAT_EFFECT_COLOR_FLOW) | MOUSE_MORE_EFFECTS;
#define SENSE_CAPS(tested, firmware)                                                                                                                  \
    {ROCKCAT_KIND_PAD, "sense", tested, firmware, ROCKCAT_HAS_RGB | ROCKCAT_HAS_LED_BRIGHTNESS | ROCKCAT_HAS_DIRECT_LIGHT, PROFILES, 0, 0, \
     LEDS, 0, 0, 0, 0, {0},                                                                                                         \
     bit(ROCKCAT_EFFECT_FULLY_LIT) | bit(ROCKCAT_EFFECT_BREATHING) | bit(ROCKCAT_EFFECT_HEARTBEAT) | bit(ROCKCAT_EFFECT_COLORWAVE) | DRAWN, \
     DRAWN, 1, 11, ROCKCAT_EFFECT_FADE}

const device_desc DEVICES[] = {
    {0x343a, "ROCCAT Sense AIMO", &SENSE_FAMILY, nullptr, REPORT_MODE, SENSE_CAPS(ROCKCAT_TESTED_HARDWARE, "1.16"), nullptr, 150, 0},
    {0x343b, "ROCCAT Sense AIMO XXL", &SENSE_FAMILY, nullptr, REPORT_MODE, SENSE_CAPS(ROCKCAT_TESTED_NO, ""), nullptr, 150, 0},
};
const device_registration reg(DEVICES, sizeof DEVICES / sizeof DEVICES[0]);

// a pretend one that does what the real one did, factory light included
struct sense_sim final : transport {
    struct state {
        uint8_t all[ALL_SIZE] = {REPORT_ALL};
        uint8_t active = 0;
        std::mutex lock;
        state()
        {
            const uint8_t factory[RECORD_SIZE] = {0, 9, 7, 255, 0, 0xff, 0, 0, 0xff, 9, 7, 255, 0, 0xff, 0, 0, 0xff, 0x80};
            for (int p = 0; p < PROFILES; ++p)
                store(p, factory);
        }
        void store(int profile, const uint8_t *record)
        {
            std::memcpy(all + record_at(profile), record, RECORD_SIZE);
            all[record_at(profile)] = static_cast<uint8_t>(profile);
        }
    };
    static state &shared()
    {
        static state s;
        return s;
    }
    int get_feature(uint8_t *buf, size_t len) override
    {
        std::lock_guard<std::mutex> g(shared().lock);
        const uint8_t version[5] = {REPORT_VERSION, 0x01, 0x16, 0x01, 0};
        uint8_t mode[MODE_SIZE] = {REPORT_MODE};
        std::memcpy(mode + 1, shared().all + record_at(shared().active), RECORD_SIZE);
        const uint8_t *from = nullptr;
        size_t n = 0;
        switch (buf[0]) {
        case REPORT_VERSION: from = version; n = sizeof version; break;
        case REPORT_MODE:    from = mode; n = sizeof mode; break;
        case REPORT_ALL:     from = shared().all; n = ALL_SIZE; break;
        default:             return ROCKCAT_ERR_IO;
        }
        n = std::min(len, n);
        std::memcpy(buf, from, n);
        return static_cast<int>(n);
    }
    int set_feature(const uint8_t *buf, size_t len) override
    {
        std::lock_guard<std::mutex> g(shared().lock);
        if (buf[0] == REPORT_MODE && len == MODE_SIZE && buf[1] < PROFILES) {
            shared().active = buf[1];
            shared().store(buf[1], buf + 1);
            return ROCKCAT_OK;
        }
        if (buf[0] == REPORT_ALL && len == ALL_SIZE) {
            for (int p = 0; p < PROFILES; ++p)
                shared().store(p, buf + record_at(p));
            return ROCKCAT_OK;
        }
        return buf[0] == REPORT_FRAME && len == 9 ? ROCKCAT_OK : ROCKCAT_ERR_IO;
    }
    int read(uint8_t *, size_t, int timeout_ms) override
    {
        transport::sleep_ms(timeout_ms);
        return 0;
    }
    void sleep_ms(int) override {}
};
const sim_registration sim({"sense-aimo", 0x343a, "ROCCAT Sense AIMO", 0, [] { return std::unique_ptr<transport>(new sense_sim); }});

} // namespace
