// Sova, the couch keyboard with the lapboard. membrane 2f76 and mechanical (MK) 2f94, same reports for both says roccat-tools.
// it talks like a Ryos (select on 04, wait for 04, the same event report) but every report has its own size, macros come in
// one report and not in halves, and the light is one backlight for the whole board on the membrane. docs/protocol/sova.md

#include "../internal.h"
#include "../keyboards.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

#include "sova_tables.inc"
#include "../keyboards/sova_membrane.inc"
#include "../keyboards/sova_mk.inc"

const keyboard_layout SOVA_KEYBOARD = {SOVA_MEMBRANE_REGIONS, static_cast<int>(sizeof SOVA_MEMBRANE_REGIONS / sizeof SOVA_MEMBRANE_REGIONS[0]), 705, 415};
const keyboard_layout SOVA_MK_KEYBOARD = {SOVA_MK_REGIONS, static_cast<int>(sizeof SOVA_MK_REGIONS / sizeof SOVA_MK_REGIONS[0]), 705, 415};

constexpr uint8_t REPORT_PROFILE = 0x05, REPORT_MACRO = 0x0e, REPORT_INFO = 0x0f;
// inputs are Swarms numbers, which are the slots of the primary report for 0 to 143 (checked on a real one: every slot
// holds the usage of the key Swarm puts there). Caps Lock and Fn sit outside of it, Swarm gives them 225 and 241
constexpr int INPUTS = 242, PROFILES = 5, SLOTS = 144;

struct part {
    uint8_t id, request;
    uint16_t size;
    uint8_t profile_at;
};
enum { P_PRIMARY, P_FUNCTION, P_EXTRA, P_EASYZONE, P_KEYMASK, P_LIGHT, PARTS };
constexpr part PART[PARTS] = {
    {0x06, 0xa0, 149, 2}, // a byte per slot
    {0x07, 0xa1, 95, 2},  // F1 to F12, Print, Insert, Del: 3 bytes each, first plain, then with Fn held
    {0x0a, 0xa4, 13, 2},  // Caps Lock, the rest nobody knows
    {0x0b, 0xa5, 294, 3}, // 40 keys with Easy-Shift held, 3 bytes each, then 168 bytes of leftovers. two byte size
    {0x0c, 0xb0, 6, 2},   // which keys the game mode switches off, passed through
    {0x0d, 0xb1, 160, 2}, // light
};
static_assert(sizeof FACTORY_PRIMARY == 149 && sizeof FACTORY_FUNCTION == 95 && sizeof FACTORY_EXTRA == 13 && sizeof FACTORY_EASYZONE == 294 &&
                  sizeof FACTORY_KEYMASK == 6 && sizeof FACTORY_LIGHT == 160,
              "the factory reports are whole reports");
const uint8_t *const FACTORY[PARTS] = {FACTORY_PRIMARY, FACTORY_FUNCTION, FACTORY_EXTRA, FACTORY_EASYZONE, FACTORY_KEYMASK, FACTORY_LIGHT};

constexpr size_t offset_of(int p)
{
    size_t at = 0;
    for (int i = 0; i < p; ++i)
        at += PART[i].size;
    return at;
}
constexpr size_t TOTAL = offset_of(PARTS);

// light report
enum : size_t {
    L_EFFECT = 4,     // see EFFECTS
    L_SPEED = 5,      // 0 to 2
    L_START = 6,      // what it does when switched on, passed through
    L_SLEEP = 7,      // going to sleep, passed through
    L_WAKE = 8,       // waking up, passed through
    L_SWITCH = 9,     // profile switched, passed through
    L_BRIGHTNESS = 11, // 0 to 5
    L_SLEEP_AFTER = 13, // minutes
};
constexpr int EFFECTS[][2] = {
    {ROCKCAT_EFFECT_OFF, 0},       {ROCKCAT_EFFECT_FULLY_LIT, 1}, {ROCKCAT_EFFECT_BLINKING, 2}, {ROCKCAT_EFFECT_BREATHING, 3},
    {ROCKCAT_EFFECT_HEARTBEAT, 4}, {ROCKCAT_EFFECT_IMPULSE, 5},   {ROCKCAT_EFFECT_HEATMAP, 6},
};

// where each key lives besides the primary report. the reports list the keys in the same order on both boards, only the slot of
// each key differs: the membrane mixes them up, the MK goes column by column like the Ryos. the order is roccat-tools
// (sova_key_relations.c), the membrane numbers are matched to Swarm by that order (roccat-tools has Z, U and Y in the wrong
// slots, the real keyboard agrees with Swarm). the MK numbers come from the usages its slots held on a real one
constexpr int FUNCTION_KEYS = 15, ZONE_KEYS = 40;
// Caps Lock and Fn are outside the slots on the membrane (Swarm gives them 225 and 241). on the MK they have a slot (holding
// 39 and e7), Caps Lock still lives in the extra report like on the Ryos
constexpr int CAPS_INPUT = 225, FN_INPUT = 241;

struct sova_model {
    uint16_t pid;
    const keyboard_layout *keyboard;
    const uint8_t *factory_primary;
    uint8_t function[FUNCTION_KEYS]; // F1 to F12, Print, Insert, Del
    uint8_t zone[ZONE_KEYS];         // 1 to 0, Q to P, A to L, Ö (german), Z to M, comma, dot, minus
    int esc, caps, fn;
};
const sova_model MODELS[] = {
    {0x2f76, &SOVA_KEYBOARD, FACTORY_PRIMARY,
     {72, 17, 25, 50, 43, 32, 24, 16, 73, 41, 49, 64, 96, 80, 81},
     {79, 71, 63, 55, 47, 34, 26, 18, 74, 42, 0, 119, 1, 2, 3, 35, 27, 19, 75, 83,
      127, 135, 143, 4, 5, 37, 29, 21, 77, 85, 6, 15, 23, 31, 39, 38, 30, 22, 86, 94},
     120, CAPS_INPUT, FN_INPUT},
    {0x2f94, &SOVA_MK_KEYBOARD, FACTORY_PRIMARY_MK,
     {0, 8, 17, 16, 24, 32, 40, 49, 48, 56, 64, 72, 80, 88, 89},
     {3, 9, 18, 19, 26, 33, 41, 50, 57, 58, 10, 11, 20, 27, 35, 43, 44, 51, 59, 66,
      12, 21, 28, 37, 36, 45, 52, 53, 60, 67, 22, 29, 30, 38, 46, 55, 54, 62, 69, 77},
     1, 5, 71},
};
constexpr int MODEL_COUNT = static_cast<int>(sizeof MODELS / sizeof MODELS[0]);

int model_index(uint16_t pid)
{
    for (int m = 0; m < MODEL_COUNT; ++m)
        if (MODELS[m].pid == pid)
            return m;
    return 0;
}

enum key_kind : uint8_t { K_NONE, K_PLAIN, K_ZONE, K_FUNCTION, K_CAPS };
struct key_place {
    uint8_t kind = K_NONE, at = 0;
};

const key_place &place(int model, int input)
{
    struct table {
        key_place key[INPUTS];
        explicit table(const sova_model &m)
        {
            // every slot a key of the tables sits on can be another key. Esc and Fn cant be anything else (roccat-tools)
            for (int r = 0; r < m.keyboard->region_count; ++r)
                for (int i = 0; i < m.keyboard->regions[r].count; ++i) {
                    int led = m.keyboard->regions[r].keys[i].led;
                    if (led >= 0 && led < SLOTS && led != m.esc && led != m.fn)
                        key[led] = key_place{K_PLAIN, 0};
                }
            for (int i = 0; i < ZONE_KEYS; ++i)
                key[m.zone[i]] = key_place{K_ZONE, static_cast<uint8_t>(i)};
            for (int i = 0; i < FUNCTION_KEYS; ++i)
                key[m.function[i]] = key_place{K_FUNCTION, static_cast<uint8_t>(i)};
            key[m.caps] = key_place{K_CAPS, 0};
        }
    };
    static const table T[MODEL_COUNT] = {table(MODELS[0]), table(MODELS[1])};
    static_assert(MODEL_COUNT == 2, "one table per model");
    static const key_place none;
    return input >= 0 && input < INPUTS ? T[model].key[input] : none;
}

// the factory report of a part, the primary one is the models own
const uint8_t *factory_of(int model, int p)
{
    return p == P_PRIMARY ? MODELS[model].factory_primary : FACTORY[p];
}

// the MK lights every key on its own, one colour (blue), a brightness per key. the leds are numbered like its keys (0 to 95). the
// membrane has one backlight and none of this
constexpr uint16_t PID_MK = 0x2f94;
constexpr int MK_LEDS = 96;
constexpr uint8_t REPORT_LIGHT_CONTROL = 0x13, REPORT_FRAME = 0x18;

bool is_mk(const rockcat_device *dev)
{
    return dev && dev->desc && dev->desc->pid == PID_MK;
}

// which of the 96 leds sit under a key of the MK table. the others stay dark (Swarm leaves them out the same way)
bool mk_key_led(int led)
{
    static const struct table {
        bool lit[MK_LEDS] = {};
        table()
        {
            for (int r = 0; r < SOVA_MK_KEYBOARD.region_count; ++r)
                for (int i = 0; i < SOVA_MK_KEYBOARD.regions[r].count; ++i) {
                    int led = SOVA_MK_KEYBOARD.regions[r].keys[i].led;
                    if (led >= 0 && led < MK_LEDS)
                        lit[led] = true;
                }
        }
    } T;
    return led >= 0 && led < MK_LEDS && T.lit[led];
}

struct sova_profile final : rockcat_profile {
    uint8_t raw[TOTAL] = {};
    bool dirty[PARTS] = {};
    std::vector<rockcat_macro> macros;

    using rockcat_profile::rockcat_profile;

    uint8_t *at(int p) { return raw + offset_of(p); }
    const uint8_t *at(int p) const { return raw + offset_of(p); }
    const rockcat_caps &caps() const { return desc->caps; }
    int model() const { return model_index(desc->pid); }
    rockcat_profile *clone() const override { return new sova_profile(*this); }

    static bool shaped(const uint8_t *b, int p)
    {
        return b[0] == PART[p].id && b[1] == (PART[p].size & 0xff) && (PART[p].profile_at == 2 || b[2] == PART[p].size >> 8);
    }

    int fetch(rockcat_device *dev, int p)
    {
        int r = select_data(dev, static_cast<uint8_t>(index), PART[p].request);
        if (r != ROCKCAT_OK)
            return r;
        uint8_t *b = at(p);
        std::memset(b, 0, PART[p].size);
        b[0] = PART[p].id;
        r = get_raw(dev, b, PART[p].size);
        if (r != ROCKCAT_OK)
            return r;
        if (!shaped(b, p) || b[PART[p].profile_at] != index)
            return ROCKCAT_ERR_PROTOCOL;
        return checksum_ok(b, PART[p].size) ? ROCKCAT_OK : ROCKCAT_ERR_CHECKSUM;
    }

    int read(rockcat_device *dev) override
    {
        std::fill(dirty, dirty + PARTS, false);
        macros.clear();
        for (int p = 0; p < PARTS; ++p) {
            int r = fetch(dev, p);
            if (r != ROCKCAT_OK)
                return r;
        }
        return ROCKCAT_OK;
    }

    int read_light(rockcat_device *dev) override { return fetch(dev, P_LIGHT); }

    int write(rockcat_device *dev) override
    {
        while (!macros.empty()) {
            int r = macro_single_write(dev, REPORT_MACRO, macros.front());
            if (r != ROCKCAT_OK)
                return r;
            macros.erase(macros.begin());
        }
        for (int p = 0; p < PARTS; ++p) {
            if (!dirty[p])
                continue;
            put_checksum(at(p), PART[p].size);
            int r = set_raw(dev, at(p), PART[p].size, true);
            if (r != ROCKCAT_OK)
                return r;
            dirty[p] = false;
        }
        return ROCKCAT_OK;
    }

    int set_index(int i) override
    {
        if (i < 0 || i >= caps().profile_count)
            return ROCKCAT_ERR_ARGUMENT;
        index = i;
        for (int p = 0; p < PARTS; ++p) {
            at(p)[PART[p].profile_at] = static_cast<uint8_t>(i);
            dirty[p] = true;
        }
        for (rockcat_macro &m : macros)
            m.profile = static_cast<uint8_t>(i);
        return ROCKCAT_OK;
    }

    void export_payload(std::vector<uint8_t> &out) const override
    {
        sova_profile copy(*this);
        for (int p = 0; p < PARTS; ++p)
            put_checksum(copy.at(p), PART[p].size);
        out.insert(out.end(), copy.raw, copy.raw + TOTAL);
    }

    int import_payload(const uint8_t *buf, size_t len) override
    {
        if (len != TOTAL)
            return ROCKCAT_ERR_ARGUMENT;
        for (int p = 0; p < PARTS; ++p)
            if (!shaped(buf + offset_of(p), p))
                return ROCKCAT_ERR_ARGUMENT;
        std::memcpy(raw, buf, TOTAL);
        return set_index(index);
    }

    int get_int(rockcat_setting which, int *value) const override
    {
        if (!value)
            return ROCKCAT_ERR_ARGUMENT;
        const uint8_t *l = at(P_LIGHT);
        switch (which) {
        case ROCKCAT_SET_BRIGHTNESS:   *value = std::min<int>(l[L_BRIGHTNESS], 5) * 51; break;
        case ROCKCAT_SET_EFFECT_SPEED: *value = std::min<int>(l[L_SPEED], 2) + 1; break;
        case ROCKCAT_SET_IDLE_MINUTES: *value = l[L_SLEEP_AFTER]; break;
        case ROCKCAT_SET_EFFECT:
            *value = ROCKCAT_EFFECT_FULLY_LIT;
            for (const auto &e : EFFECTS)
                if (e[1] == l[L_EFFECT])
                    *value = e[0];
            break;
        default:
            return ROCKCAT_ERR_UNSUPPORTED;
        }
        return ROCKCAT_OK;
    }

    int set_int(rockcat_setting which, int value) override
    {
        uint8_t *l = at(P_LIGHT);
        switch (which) {
        case ROCKCAT_SET_BRIGHTNESS:
            if (value < 0 || value > 255)
                return ROCKCAT_ERR_ARGUMENT;
            l[L_BRIGHTNESS] = static_cast<uint8_t>((value * 5 + 127) / 255);
            break;
        case ROCKCAT_SET_EFFECT_SPEED:
            if (value < 1 || value > 3)
                return ROCKCAT_ERR_ARGUMENT;
            l[L_SPEED] = static_cast<uint8_t>(value - 1);
            break;
        case ROCKCAT_SET_IDLE_MINUTES:
            if (value < 1 || value > 255)
                return ROCKCAT_ERR_ARGUMENT;
            l[L_SLEEP_AFTER] = static_cast<uint8_t>(value);
            break;
        case ROCKCAT_SET_EFFECT: {
            // one the pc draws (the MK, see the caps): no number for it here, rockcat_profile_select_effect stores the carrier.
            // heatmap has a number, but on the MK that number only shows the last frame from the pc
            if (value >= 0 && value < 32 && ((caps().software_effects >> value) & 1))
                return ROCKCAT_ERR_UNSUPPORTED;
            bool known = false;
            for (const auto &e : EFFECTS)
                if (e[0] == value) {
                    l[L_EFFECT] = static_cast<uint8_t>(e[1]);
                    known = true;
                }
            if (!known)
                return ROCKCAT_ERR_ARGUMENT;
            break;
        }
        default:
            return ROCKCAT_ERR_UNSUPPORTED;
        }
        dirty[P_LIGHT] = true;
        return ROCKCAT_OK;
    }

    // the MK keeps a light per key in its profiles too (report 17 probably), nobody knows how to read it yet. until then the
    // profile says "every key lit at full" in the blue the MK has, which is what the effects that start from the key lights
    // (wave) need
    int get_led(int led, rockcat_color *c, int *enabled) const override
    {
        if (led < 0 || led >= caps().led_count)
            return ROCKCAT_ERR_ARGUMENT;
        const bool lit = mk_key_led(led);
        if (c)
            *c = lit ? ONE_COLOUR_ON : rockcat_color{255, 0, 0, 0};
        if (enabled)
            *enabled = lit;
        return ROCKCAT_OK;
    }

    struct spot {
        int part = -1;
        size_t at = 0;
        bool wide = false;
    };

    spot find(int layer, int input) const
    {
        const key_place &k = place(model(), input);
        if (layer == 0) {
            switch (k.kind) {
            case K_PLAIN:
            case K_ZONE:     return {P_PRIMARY, static_cast<size_t>(3 + input), false};
            case K_FUNCTION: return {P_FUNCTION, static_cast<size_t>(3 + 3 * k.at), true};
            case K_CAPS:     return {P_EXTRA, 3, false};
            default:         return {};
            }
        }
        if (layer == 1 && k.kind == K_ZONE)
            return {P_EASYZONE, static_cast<size_t>(4 + 3 * k.at), true};
        // the second half of the function report is Fn, like on the Ryos (out of the box: mute, volume, calculator ...)
        if (layer == 2 && k.kind == K_FUNCTION)
            return {P_FUNCTION, static_cast<size_t>(3 + 3 * (FUNCTION_KEYS + k.at)), true};
        return {};
    }

    bool known(int layer, int input) const { return layer >= 0 && layer < caps().layer_count && place(model(), input).kind != K_NONE; }

    int get_input(int layer, int input, rockcat_assignment *a) const override
    {
        if (!a || !known(layer, input))
            return ROCKCAT_ERR_ARGUMENT;
        spot s = find(layer, input);
        if (s.part < 0)
            return ROCKCAT_ERR_UNSUPPORTED;
        const uint8_t *p = at(s.part) + s.at;
        *a = s.wide ? rockcat_assignment{p[0], p[1], p[2]} : rockcat_assignment{p[0], 0, 0};
        return ROCKCAT_OK;
    }

    int set_input(int layer, int input, const rockcat_assignment *a) override
    {
        if (!a || !known(layer, input))
            return ROCKCAT_ERR_ARGUMENT;
        spot s = find(layer, input);
        if (s.part < 0)
            return ROCKCAT_ERR_UNSUPPORTED;
        if (!s.wide && (a->param1 || a->param2))
            return ROCKCAT_ERR_ARGUMENT;
        uint8_t *p = at(s.part) + s.at;
        p[0] = a->type;
        if (s.wide) {
            p[1] = a->param1;
            p[2] = a->param2;
        }
        dirty[s.part] = true;
        return ROCKCAT_OK;
    }

    int reset_inputs() override
    {
        for (int p : {P_PRIMARY, P_FUNCTION, P_EXTRA, P_EASYZONE}) {
            // keys only, the header stays ours (profile number) and so do the bytes nobody knows in the extra report
            const size_t head = PART[p].profile_at + 1;
            if (p == P_EXTRA)
                at(p)[3] = factory_of(model(), p)[3];
            else if (p == P_EASYZONE)
                std::memcpy(at(p) + head, factory_of(model(), p) + head, 3 * ZONE_KEYS);
            else
                std::memcpy(at(p) + head, factory_of(model(), p) + head, PART[p].size - head - 2);
            dirty[p] = true;
        }
        return ROCKCAT_OK;
    }

    int input_room(int layer, int input) const override
    {
        if (!known(layer, input))
            return ROCKCAT_ERR_ARGUMENT;
        spot s = find(layer, input);
        if (s.part < 0)
            return 0;
        if (!s.wide)
            return ROCKCAT_ROOM_KEY;
        return ROCKCAT_ROOM_KEY | ROCKCAT_ROOM_PARAMS | (macro_slot(layer, input) >= 0 ? ROCKCAT_ROOM_MACRO : 0);
    }

    int factory_input(int layer, int input, rockcat_assignment *a) const override
    {
        if (!a || !known(layer, input))
            return ROCKCAT_ERR_ARGUMENT;
        spot s = find(layer, input);
        if (s.part < 0)
            return ROCKCAT_ERR_UNSUPPORTED;
        const uint8_t *p = factory_of(model(), s.part) + s.at;
        *a = s.wide ? rockcat_assignment{p[0], p[1], p[2]} : rockcat_assignment{p[0], 0, 0};
        return ROCKCAT_OK;
    }

    // a macro per Easy-Shift key, the slot is its place in the Easy-Shift report
    int macro_slot(int layer, int input) const
    {
        const key_place &k = place(model(), input);
        return layer == 1 && k.kind == K_ZONE ? k.at : -1;
    }

    int get_macro(rockcat_device *dev, int layer, int input, rockcat_macro *m) const override
    {
        if (!m || !known(layer, input))
            return ROCKCAT_ERR_ARGUMENT;
        int slot = macro_slot(layer, input);
        return slot < 0 ? ROCKCAT_ERR_UNSUPPORTED : macro_single_read(dev, REPORT_MACRO, index, slot, m);
    }

    int set_macro(int layer, int input, const rockcat_macro *m) override
    {
        if (!m || m->count > ROCKCAT_MACRO_KEYSTROKES || !known(layer, input))
            return ROCKCAT_ERR_ARGUMENT;
        int slot = macro_slot(layer, input);
        if (slot < 0)
            return ROCKCAT_ERR_UNSUPPORTED;
        rockcat_macro copy = *m;
        copy.profile = static_cast<uint8_t>(index);
        copy.button = static_cast<uint8_t>(slot);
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
    return new sova_profile(desc, index);
}

// [0f 08 firmware ...], 0x7f = 127 = 1.27
int firmware(rockcat_device *dev, char *buf, size_t len)
{
    uint8_t info[8] = {REPORT_INFO};
    int r = get_raw(dev, info, sizeof info);
    if (r != ROCKCAT_OK)
        return r;
    std::snprintf(buf, len, "%d.%02d", info[2] / 100, info[2] % 100);
    return ROCKCAT_OK;
}

// [05 04 active count]. the count says 1 on the real one, whatever that means, it goes back the way it came
int get_active(rockcat_device *dev, uint8_t *profile, uint8_t *count)
{
    uint8_t rep[4] = {REPORT_PROFILE};
    int r = get_raw(dev, rep, sizeof rep);
    if (r != ROCKCAT_OK)
        return r;
    if (profile)
        *profile = rep[2];
    if (count)
        *count = PROFILES;
    return ROCKCAT_OK;
}

int set_active(rockcat_device *dev, uint8_t profile)
{
    if (profile >= PROFILES)
        return ROCKCAT_ERR_ARGUMENT;
    uint8_t rep[4] = {REPORT_PROFILE};
    int r = get_raw(dev, rep, sizeof rep);
    if (r != ROCKCAT_OK)
        return r;
    rep[1] = 0x04;
    rep[2] = profile;
    return set_raw(dev, rep, sizeof rep, true);
}

// light from the pc. like the Ryos: [13 08 01 ...] takes the leds, [13 08 00 ...] gives them back to the profile. the
// membrane takes it the same way (its descriptor is the MKs, seen fading on a real one)
int light_control(rockcat_device *dev, bool host, bool wait)
{
    const uint8_t rep[8] = {REPORT_LIGHT_CONTROL, 0x08, static_cast<uint8_t>(host ? 1 : 0)};
    return set_raw(dev, rep, sizeof rep, wait);
}

int direct_begin(rockcat_device *dev)
{
    return light_control(dev, true, true);
}

int direct_end(rockcat_device *dev)
{
    return light_control(dev, false, true);
}

// nobody timed the switch on the MK, so it gets asked, just without waiting first
int direct_switch(rockcat_device *dev, bool host)
{
    int r = light_control(dev, host, false);
    return r != ROCKCAT_OK ? r : wait_ready_after(dev, 0);
}

// a frame, out of Swarms monitor: [18 a1] a bit per led (on), from byte 17 a brightness per led 0 to 255, checksum. (Swarm
// has a 255 -> 63 scale next to it, thats for something else: on the real one 63 is about a quarter and 255 is full)
// the colour of a led doesnt matter, its brightest channel times its alpha is how bright it gets. afterwards the keyboard
// says through 13 whether it took it (byte 6: 1 yes, 3 still busy), like the Ryos MK FX. the brightness setting of the
// keyboard does not dim these (seen on the real one), the engine does that itself.
// the membrane: one light (its backlight) and the same frame with that level in every slot. on the real one (firmware
// 1.27) the backlight faded softly with it, 144 frames a second went through, none refused
int direct_frame(rockcat_device *dev, const rockcat_color *colors, int count)
{
    const bool mk = is_mk(dev);
    if (!colors || count != (mk ? MK_LEDS : 1))
        return ROCKCAT_ERR_ARGUMENT;
    uint8_t rep[161] = {REPORT_FRAME, sizeof rep};
    for (int k = 0; k < MK_LEDS; ++k) {
        const rockcat_color &c = colors[mk ? k : 0];
        const int level = (std::max({c.r, c.g, c.b}) * c.a + 127) / 255;
        if ((mk && !mk_key_led(k)) || level <= 0)
            continue;
        rep[2 + k / 8] = static_cast<uint8_t>(rep[2 + k / 8] | (1 << (k % 8)));
        rep[17 + k] = static_cast<uint8_t>(level);
    }
    put_checksum(rep, sizeof rep);
    int r = set_raw(dev, rep, sizeof rep, false);
    if (r != ROCKCAT_OK)
        return r;
    for (int i = 0; i < 200; ++i) {
        dev->io->sleep_ms(2);
        uint8_t check[8] = {REPORT_LIGHT_CONTROL};
        r = get_raw(dev, check, sizeof check);
        if (r != ROCKCAT_OK)
            return r;
        if (check[6] == 1)
            return ROCKCAT_OK;
        if (check[6] != 3)
            return ROCKCAT_ERR_REJECTED;
    }
    return ROCKCAT_ERR_BUSY;
}

// nobody has seen the MK or the membrane take their leds back by themselves
int direct_active(rockcat_device *)
{
    return 1;
}

// the event report is the Ryos one, number for number
bool decode_event(const uint8_t *in, int n, rockcat_event *ev)
{
    return RYOS_FAMILY.decode_event(in, n, ev);
}

const char *input_label(int input)
{
    return input == FN_INPUT ? "Fn" : input == CAPS_INPUT ? "Caps Lock" : "?";
}
const char *led_label(int)
{
    return "?";
}
const char *layer_label(int layer)
{
    return layer == 0 ? "Normal" : layer == 1 ? "Easy-Shift[+]" : layer == 2 ? "Fn" : "?";
}

// the Ryos functions plus the windows shortcuts only the Sova has (folders, control panel bits). the numbers the Ryos has
// for profile 1 to 5, macro play / pause and favourites are not in roccat-tools for the Sova, they show as on a Ryos
struct type_names {
    std::string text[256];
    bool function[256] = {};
    type_names()
    {
        for (int i = 0; i < 256; ++i) {
            text[i] = RYOS_FAMILY.type_label(static_cast<uint8_t>(i));
            function[i] = RYOS_FAMILY.type_is_function(static_cast<uint8_t>(i));
        }
        const struct {
            int code;
            const char *name;
        } own[] = {
            {0x73, "mute-microphone"}, {0x74, "folder-desktop"},  {0x75, "folder-favorites"}, {0x76, "folder-fonts"},
            {0x77, "folder-documents"}, {0x78, "folder-downloads"}, {0x79, "folder-music"},  {0x7a, "folder-pictures"},
            {0x7b, "folder-network"},  {0x7c, "folder-printers"}, {0x7d, "folder-system"},   {0x9f, "hibernate"},
            {0xa0, "reboot"},          {0xa1, "lock"},            {0xa2, "logoff"},          {0xa5, "browser-new-tab"},
            {0xa6, "browser-new-window"}, {0xa8, "control-panel"}, {0xa9, "system-panel"},   {0xaa, "task-manager"},
            {0xab, "screen-settings"}, {0xac, "screensaver"},     {0xad, "themes"},          {0xae, "date-time"},
            {0xaf, "network-settings"}, {0xe8, "admin-panel"},    {0xe9, "firewall"},        {0xea, "regedit"},
            {0xeb, "event-monitor"},   {0xec, "performance-monitor"}, {0xed, "sound-settings"}, {0xee, "internet-settings"},
            {0xef, "directx-diag"},    {0xf0, "commandline"},     {0xf2, "open-document"},   {0xf3, "open-folder"},
            {0xf4, "open-website"},
        };
        for (const auto &k : own) {
            text[k.code] = k.name;
            function[k.code] = true;
        }
    }
};

const type_names &names()
{
    static const type_names N;
    return N;
}

const char *type_label(uint8_t type)
{
    return names().text[type].c_str();
}

bool type_is_function(uint8_t type)
{
    return names().function[type];
}

const family_ops SOVA_FAMILY = {firmware,      get_active,    set_active,   new_profile, direct_begin, direct_frame, direct_end,
                                direct_switch, direct_active, decode_event, input_label, led_label,   layer_label,  type_label,
                                type_is_function};

constexpr uint32_t bit(int n)
{
    return 1u << n;
}

// one backlight for the whole board on the membrane: no leds in the caps (the gui shows the whole board lit), but it takes
// frames from the pc like the MK, and the engine draws on it as one light with levels: the equalizer pulsing with the
// music, a flame, a script. the MK lights every key on its own with a brightness per key and takes
// frames from the pc (seen on the real one, docs/protocol/sova.md): one colour with levels, so no RGB but LED_BRIGHTNESS.
// it gets what the engine draws, while it draws the keyboard has "fully lit" stored (the carrier). heatmap is among them:
// the MKs own heatmap only shows the last frame from the pc and does nothing when typing
constexpr uint32_t FIRMWARE_EFFECTS = bit(ROCKCAT_EFFECT_OFF) | bit(ROCKCAT_EFFECT_FULLY_LIT) | bit(ROCKCAT_EFFECT_BLINKING) |
                                      bit(ROCKCAT_EFFECT_BREATHING) | bit(ROCKCAT_EFFECT_HEARTBEAT) | bit(ROCKCAT_EFFECT_IMPULSE);
constexpr uint32_t MK_ENGINE_EFFECTS = bit(ROCKCAT_EFFECT_WAVE) | bit(ROCKCAT_EFFECT_RIPPLE) | bit(ROCKCAT_EFFECT_HEATMAP) |
                                       bit(ROCKCAT_EFFECT_EQUALIZER) | bit(ROCKCAT_EFFECT_FIRE) | bit(ROCKCAT_EFFECT_DRIP) | KB_MORE_EFFECTS;
#define SOVA_CAPS(tested, firmware, features, leds, effects, software)                                                       \
    {ROCKCAT_KIND_KEYBOARD, "sova", tested, firmware, ROCKCAT_HAS_MACROS | ROCKCAT_HAS_EASYSHIFT | (features), PROFILES, INPUTS, \
     3, leds, 0, 0, 0, 0, {0}, (effects) | (software), software, 1, 3, (software) ? ROCKCAT_EFFECT_FULLY_LIT : -1}

const device_desc DEVICES[] = {
    // read, written back and switched on a real one (firmware 1.27), with the 2 ms select wait (a backup takes 0.7 s, not 5)
    {0x2f76, "ROCCAT Sova Membrane", &SOVA_FAMILY, nullptr, 0x06, SOVA_CAPS(ROCKCAT_TESTED_HARDWARE, "1.27", ROCKCAT_HAS_DIRECT_LIGHT, 0, FIRMWARE_EFFECTS | bit(ROCKCAT_EFFECT_HEATMAP),
                                                                   MOUSE_MORE_EFFECTS),
     &SOVA_KEYBOARD, 2},
    // read on a real one (firmware 1.23), nothing written yet. its slots are in another order than the membranes, Swarms MK
    // table has them right (checked key by key against the usages in the slots)
    {0x2f94, "ROCCAT Sova MK", &SOVA_FAMILY, nullptr, 0x06, SOVA_CAPS(ROCKCAT_TESTED_HARDWARE, "1.23",
                                                                         ROCKCAT_HAS_DIRECT_LIGHT | ROCKCAT_HAS_LED_BRIGHTNESS, MK_LEDS,
                                                                         FIRMWARE_EFFECTS, MK_ENGINE_EFFECTS),
     &SOVA_MK_KEYBOARD, 2},
};
const device_registration reg(DEVICES, static_cast<int>(sizeof DEVICES / sizeof DEVICES[0]));

#include "sova_sim.inc"

} // namespace
