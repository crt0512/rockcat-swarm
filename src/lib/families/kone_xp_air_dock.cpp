// the charging dock of the Kone XP Air. a usb device of its own that knows nothing about the mouse bruh (no built in receiver or anything), all it has to talk about is its lights.
// plain feature reports, closest thing to it is the Sense AIMO (sense.cpp). HOLTEK_x86.dll in Swarms dock module and a real one (1.09).
// docs/protocol/kone-xp-air.md

#include "../internal.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>

namespace {

constexpr uint8_t REPORT_CONTROL_DOCK = 0x01, REPORT_LIGHT = 0x02, REPORT_FRAME = 0x03;
constexpr int LEDS = 4, WRITE_GAP_MS = 150;
constexpr size_t LIGHT_SIZE = 39, FRAME_SIZE = 17;
// [02 profile], per light [effect speed fa 00 r g b brightness], five zeros
enum : size_t { L_EFFECT = 0, L_SPEED = 1, L_MARK = 2, L_RED = 4, L_BRIGHTNESS = 7 };
// what it comes with, going by the only one ever seen: AIMO, red to green
constexpr uint8_t MARK = 0xfa, FACTORY[LEDS][3] = {{0xff, 0, 0}, {0xff, 0x7d, 0}, {0xff, 0xff, 0}, {0x7d, 0xff, 0}};
constexpr size_t light_at(int led) { return 2 + 8 * static_cast<size_t>(led); }

// the byte is how long a step takes, 5 (fast) to 55. straight from the Swarm module
uint8_t speed_to_dock(int v) { return static_cast<uint8_t>((12 - v) * 5); }
int speed_from_dock(int byte) { return std::min(std::max(12 - byte / 5, 1), 11); }

// "there is a Swarm". says Swarm as soon as it starts. without it (01 00 00) the dock shows the lights it has on its own and doesnt care
// about report 02
int hello(rockcat_device *dev)
{
    const uint8_t rep[5] = {REPORT_CONTROL_DOCK, 0xff, 0, 0, 0};
    const int r = set_raw(dev, rep, sizeof rep, false);
    if (r == ROCKCAT_OK)
        dev->io->sleep_ms(WRITE_GAP_MS);
    return r;
}

// frames only show while AIMO is the stored effect, there is no switch for it. the effect that belongs there waits in the config meanwhile
constexpr const char *PARKED = "parked_effect", *KEPT = "dock_light";

int parked_effect(const uint8_t *light, uint16_t pid)
{
    const std::string v = light[light_at(0) + L_EFFECT] == ROCKCAT_EFFECT_AIMO ? config_get(pid, 0, PARKED) : "";
    return v.empty() ? -1 : std::atoi(v.c_str());
}

struct dock_profile final : rockcat_profile {
    uint8_t light[LIGHT_SIZE] = {};
    bool dirty = false;

    using rockcat_profile::rockcat_profile;

    const rockcat_caps &caps() const { return desc->caps; }
    rockcat_profile *clone() const override { return new dock_profile(*this); }

    int read(rockcat_device *dev) override
    {
        uint8_t fresh[LIGHT_SIZE] = {REPORT_LIGHT};
        const int r = get_raw(dev, fresh, sizeof fresh);
        if (r != ROCKCAT_OK)
            return r;
        std::memcpy(light, fresh, sizeof light);
        // it forgets everything without power. so what it had last is kept here too, and it gets that back when it comes up empty
        if (std::all_of(light + 1, light + sizeof light, [](uint8_t b) { return b == 0; }) && from_text(config_get(desc->pid, 0, KEPT)))
            return send(dev, false);
        dirty = fill_empty();
        if (const int own = parked_effect(light, desc->pid); own >= 0)
            put_all(L_EFFECT, static_cast<uint8_t>(own));
        no_blinking();
        return ROCKCAT_OK;
    }

    // Swarm has blinking as an effect of the dock (with 40 on top of the speed), but the real one just stands still with it. so the pc
    // does that one, and a dock that has it stored is a fully lit one
    void no_blinking()
    {
        for (int i = 0; i < LEDS; ++i) {
            uint8_t *l = light + light_at(i);
            if (l[L_EFFECT] != ROCKCAT_EFFECT_BLINKING)
                continue;
            l[L_EFFECT] = ROCKCAT_EFFECT_FULLY_LIT;
            l[L_SPEED] = speed_to_dock(speed_from_dock(l[L_SPEED] - 40));
            dirty = true;
        }
    }

    void put_all(size_t at, uint8_t value)
    {
        for (int i = 0; i < LEDS; ++i)
            light[light_at(i) + at] = value;
    }

    std::string as_text() const
    {
        std::string s;
        char two[3];
        for (uint8_t b : light) {
            std::snprintf(two, sizeof two, "%02x", b);
            s += two;
        }
        return s;
    }

    bool from_text(const std::string &s)
    {
        uint8_t in[LIGHT_SIZE];
        if (s.size() != 2 * sizeof in || s.find_first_not_of("0123456789abcdef") != std::string::npos)
            return false;
        for (size_t i = 0; i < sizeof in; ++i)
            in[i] = static_cast<uint8_t>(std::stoi(s.substr(2 * i, 2), nullptr, 16));
        if (in[0] != REPORT_LIGHT)
            return false;
        std::memcpy(light, in, sizeof light);
        return true;
    }

    // drawing = ready for frames, whatever the effect in here is
    int send(rockcat_device *dev, bool drawing)
    {
        dock_profile out(*this);
        if (drawing)
            out.put_all(L_EFFECT, ROCKCAT_EFFECT_AIMO);
        int r = set_raw(dev, out.light, sizeof out.light, false);
        if (r != ROCKCAT_OK)
            return r;
        dev->io->sleep_ms(WRITE_GAP_MS);
        return hello(dev);
    }

    // seen after replugging it: 39 zeros. picking an effect on top of that gives a black light at brightness 0, for the effects the pc
    // draws too. so whatever has no fa in it gets the factory colours, and goes out with the next write
    bool fill_empty()
    {
        bool filled = false;
        for (int i = 0; i < LEDS; ++i) {
            uint8_t *l = light + light_at(i);
            if (l[L_MARK])
                continue;
            if (std::all_of(l, l + 8, [](uint8_t b) { return b == 0; }))
                l[L_EFFECT] = ROCKCAT_EFFECT_AIMO;
            if (!l[L_SPEED])
                l[L_SPEED] = speed_to_dock(6);
            if (!l[L_BRIGHTNESS])
                l[L_BRIGHTNESS] = 0xff;
            if (!l[L_RED] && !l[L_RED + 1] && !l[L_RED + 2])
                std::copy(FACTORY[i], FACTORY[i] + 3, l + L_RED);
            l[L_MARK] = MARK;
            filled = true;
        }
        return filled;
    }

    int write(rockcat_device *dev) override
    {
        if (!dirty)
            return ROCKCAT_OK;
        // the engine can be drawing right now, then this has to wait its turn as well
        uint8_t now[LIGHT_SIZE] = {REPORT_LIGHT};
        int r = get_raw(dev, now, sizeof now);
        if (r != ROCKCAT_OK)
            return r;
        const bool drawing = parked_effect(now, desc->pid) >= 0;
        if (drawing)
            config_set(desc->pid, 0, PARKED, std::to_string(light[light_at(0) + L_EFFECT]));
        r = send(dev, drawing);
        if (r != ROCKCAT_OK)
            return r;
        dirty = false;
        config_set(desc->pid, 0, KEPT, as_text());
        return ROCKCAT_OK;
    }

    // Swarm copies the profile number of the mouse in here. the dock only has the one set of lights anyway
    int set_index(int i) override { return i == 0 ? ROCKCAT_OK : ROCKCAT_ERR_ARGUMENT; }
    void export_payload(std::vector<uint8_t> &out) const override { out.insert(out.end(), light, light + sizeof light); }

    int import_payload(const uint8_t *buf, size_t len) override
    {
        if (len != sizeof light || buf[0] != REPORT_LIGHT)
            return ROCKCAT_ERR_ARGUMENT;
        std::memcpy(light, buf, len);
        no_blinking();
        dirty = true;
        return ROCKCAT_OK;
    }

    // every light could have its own effect, Swarm gives them all the same one. brightness it only has per light
    int get_int(rockcat_setting which, int *value) const override
    {
        if (!value)
            return ROCKCAT_ERR_ARGUMENT;
        const uint8_t *l = light + light_at(0);
        switch (which) {
        case ROCKCAT_SET_EFFECT:       *value = l[L_EFFECT]; break;
        case ROCKCAT_SET_EFFECT_SPEED: *value = speed_from_dock(l[L_SPEED]); break;
        case ROCKCAT_SET_BRIGHTNESS:   *value = l[L_BRIGHTNESS]; break;
        default:                       return ROCKCAT_ERR_UNSUPPORTED;
        }
        return ROCKCAT_OK;
    }

    int set_int(rockcat_setting which, int value) override
    {
        const rockcat_caps &c = caps();
        size_t at = 0;
        int now = 0;
        switch (which) {
        case ROCKCAT_SET_EFFECT:
            if (value < 0 || value >= ROCKCAT_EFFECT_COUNT || !(c.effects & (1ull << value)))
                return ROCKCAT_ERR_ARGUMENT;
            if (c.software_effects & (1ull << value))
                return ROCKCAT_ERR_UNSUPPORTED;
            at = L_EFFECT;
            break;
        case ROCKCAT_SET_EFFECT_SPEED:
            if (value < c.effect_speed_min || value > c.effect_speed_max)
                return ROCKCAT_ERR_ARGUMENT;
            if (get_int(which, &now) == ROCKCAT_OK && now == value)
                return ROCKCAT_OK;
            value = speed_to_dock(value);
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
        put_all(at, static_cast<uint8_t>(value));
        dirty = true;
        return ROCKCAT_OK;
    }

    int get_led(int led, rockcat_color *c, int *enabled) const override
    {
        if (led < 0 || led >= LEDS)
            return ROCKCAT_ERR_ARGUMENT;
        const uint8_t *l = light + light_at(led);
        if (c)
            *c = rockcat_color{255, l[L_RED], l[L_RED + 1], l[L_RED + 2]};
        if (enabled)
            *enabled = 1;
        return ROCKCAT_OK;
    }

    // the one brightness is for all of them, so a dimmer light is a darker colour and an off one is black
    int set_led(int led, rockcat_color c, int enabled) override
    {
        if (led < 0 || led >= LEDS)
            return ROCKCAT_ERR_ARGUMENT;
        uint8_t *l = light + light_at(led);
        const int a = enabled ? c.a : 0;
        l[L_RED] = static_cast<uint8_t>((c.r * a + 127) / 255);
        l[L_RED + 1] = static_cast<uint8_t>((c.g * a + 127) / 255);
        l[L_RED + 2] = static_cast<uint8_t>((c.b * a + 127) / 255);
        dirty = true;
        return ROCKCAT_OK;
    }
};

rockcat_profile *new_profile(const device_desc *desc, int index) { return new dock_profile(desc, index); }

// 01 09 = 1.09
int firmware(rockcat_device *dev, char *buf, size_t len)
{
    uint8_t in[5] = {REPORT_CONTROL_DOCK};
    const int r = get_raw(dev, in, sizeof in);
    if (r == ROCKCAT_OK)
        std::snprintf(buf, len, "%x.%02x", in[1], in[2]);
    return r;
}

int get_active(rockcat_device *, uint8_t *profile, uint8_t *count)
{
    if (profile)
        *profile = 0;
    if (count)
        *count = 1;
    return ROCKCAT_OK;
}
int set_active(rockcat_device *, uint8_t profile) { return profile == 0 ? ROCKCAT_OK : ROCKCAT_ERR_ARGUMENT; }

int direct_switch(rockcat_device *dev, bool on)
{
    uint8_t now[LIGHT_SIZE] = {REPORT_LIGHT};
    int r = get_raw(dev, now, sizeof now);
    if (r != ROCKCAT_OK)
        return r;
    const bool drawing = parked_effect(now, dev->desc->pid) >= 0;
    dock_profile p(dev->desc, 0);
    if (drawing != on && (r = p.read(dev)) != ROCKCAT_OK)
        return r;
    if (on) {
        // (AIMO stored for real: thats the engines anyway)
        if (drawing || (p.light[light_at(0) + L_EFFECT] == ROCKCAT_EFFECT_AIMO && !p.dirty))
            return hello(dev);
        config_set(dev->desc->pid, 0, PARKED, std::to_string(p.light[light_at(0) + L_EFFECT]));
        return p.send(dev, true);
    }
    config_set(dev->desc->pid, 0, PARKED, "");
    return drawing ? p.send(dev, false) : hello(dev);
}
int direct_begin(rockcat_device *dev) { return direct_switch(dev, true); }
int direct_end(rockcat_device *dev) { return direct_switch(dev, false); }
int direct_active(rockcat_device *) { return 1; }

int direct_frame(rockcat_device *dev, const rockcat_color *colors, int count)
{
    if (!colors || count != LEDS)
        return ROCKCAT_ERR_ARGUMENT;
    uint8_t rep[FRAME_SIZE] = {REPORT_FRAME};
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
const char *led_label(int led)
{
    static const char *names[LEDS] = {"Left back", "Left front", "Right front", "Right back"};
    return led >= 0 && led < LEDS ? names[led] : "?";
}

// seen from the top with the front towards you, once around it. depth 1 is the edge close to you, like on a mouse
constexpr led_geo PLACES[LEDS] = {{-1, 0, 0, 0}, {-1, 1, 1, 1}, {1, 1, 2, 2}, {1, 0, 0, 3}};

// next to a real one the preview was about twice as fast, with all of them
double tempo(int) { return 0.5; }

const family_ops DOCK_FAMILY = [] {
    family_ops f{firmware,      get_active,    set_active,   new_profile, direct_begin, direct_frame, direct_end,
                 direct_switch, direct_active, decode_event, no_label,    led_label,    no_label};
    f.tempo = tempo;
    f.one_beat = true;
    return f;
}();

constexpr uint64_t bit(int n) { return 1ull << n; }
constexpr uint64_t DRAWN = bit(ROCKCAT_EFFECT_AIMO) | bit(ROCKCAT_EFFECT_COLOR_FLOW) | bit(ROCKCAT_EFFECT_BLINKING) | MOUSE_MORE_EFFECTS;
constexpr uint64_t OWN = bit(ROCKCAT_EFFECT_OFF) | bit(ROCKCAT_EFFECT_FULLY_LIT) | bit(ROCKCAT_EFFECT_BREATHING) | bit(ROCKCAT_EFFECT_HEARTBEAT) |
                         bit(ROCKCAT_EFFECT_COLORWAVE);

const device_desc DEVICES[] = {
    {0x2cb8, "ROCCAT Kone XP Air dock", &DOCK_FAMILY, PLACES, REPORT_LIGHT,
     {ROCKCAT_KIND_PAD, "kone-xp-air-dock", ROCKCAT_TESTED_HARDWARE, "1.09", ROCKCAT_HAS_RGB | ROCKCAT_HAS_DIRECT_LIGHT, 1, 0, 0, LEDS, 0, 0, 0, 0,
      {0}, OWN | DRAWN, DRAWN, 1, 11, ROCKCAT_EFFECT_FULLY_LIT},
     nullptr, 150, 0},
};
const device_registration reg(DEVICES, sizeof DEVICES / sizeof DEVICES[0]);

// a pretend one with what the real one had in it
struct dock_sim final : transport {
    struct state {
        uint8_t light[LIGHT_SIZE] = {REPORT_LIGHT, 0, 9, 0x12, 0xfa, 0, 0xff, 0x00, 0x00, 0xff, 9, 0x12, 0xfa, 0, 0xff, 0x7d, 0x00, 0xff,
                                     9, 0x12, 0xfa, 0, 0xff, 0xff, 0x00, 0xff, 9, 0x12, 0xfa, 0, 0x7d, 0xff, 0x00, 0xff};
        std::mutex lock;
    };
    static state &shared()
    {
        static state s;
        return s;
    }
    int get_feature(uint8_t *buf, size_t len) override
    {
        const uint8_t version[5] = {REPORT_CONTROL_DOCK, 0x01, 0x09, 0x01, 0};
        std::lock_guard<std::mutex> g(shared().lock);
        const bool v = buf[0] == REPORT_CONTROL_DOCK;
        if (!v && buf[0] != REPORT_LIGHT)
            return ROCKCAT_ERR_IO;
        const size_t n = std::min(len, v ? sizeof version : LIGHT_SIZE);
        std::memcpy(buf, v ? version : shared().light, n);
        return static_cast<int>(n);
    }
    int set_feature(const uint8_t *buf, size_t len) override
    {
        std::lock_guard<std::mutex> g(shared().lock);
        if (buf[0] == REPORT_LIGHT && len == LIGHT_SIZE) {
            std::memcpy(shared().light, buf, len);
            return ROCKCAT_OK;
        }
        return (buf[0] == REPORT_FRAME && len == FRAME_SIZE) || (buf[0] == REPORT_CONTROL_DOCK && len == 5) ? ROCKCAT_OK : ROCKCAT_ERR_IO;
    }
    int read(uint8_t *, size_t, int timeout_ms) override
    {
        transport::sleep_ms(timeout_ms);
        return 0;
    }
    void sleep_ms(int) override {}
};
const sim_registration sim({"kone-xp-air-dock", 0x2cb8, "ROCCAT Kone XP Air dock", 0, [] { return std::unique_ptr<transport>(new dock_sim); }});

} // namespace
