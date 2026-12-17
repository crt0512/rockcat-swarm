// Suora FX. related to the Suora (suora.cpp) by name and by the shape of its commands, the rest is its own: commands are 8 byte feature
// reports without an id on interface 3, [request payload(6) checksum], checksum = 0xff - byte sum of the first 7. request | 0x80 asks,
// the answer is the next feature report read. keys, colours and macros follow as 64 byte packets on the interrupt endpoints.
// one setup, no profiles. out of the firmware (3.00) and Swarm, checked on a real one. docs/protocol/suora.md

#include "../internal.h"
#include "../keyboards.h"
#include "../transport.h"
#include "suora_slots.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
#include <thread>
#include <vector>

namespace {

using namespace suora;

#include "suora_fx_keys.inc"
#include "suora_fx_tables.inc"

// key coordinates are in the space of Swarms 1024x768 picture set, which is 676 x 270 for this board
const keyboard_layout KEYBOARD = {SUORA_FX_REGIONS, static_cast<int>(sizeof SUORA_FX_REGIONS / sizeof SUORA_FX_REGIONS[0]), 676, 270};

constexpr int KEYS = 126, PACKET = 64, TABLE_PACKETS = 8, TABLE = TABLE_PACKETS * PACKET, MACRO_PACKETS = 3, MACRO = MACRO_PACKETS * PACKET, MACROS = 35;
enum : uint8_t { REQ_INFO = 0x00, REQ_LIGHT = 0x08, REQ_KEYS = 0x0d, REQ_MACRO = 0x11, REQ_COLOURS = 0x12, REQ_PALETTE = 0x14, REQ_ISO = 0x18, GET = 0x80 };
// first byte of the light: just take it, go dark while the tables get written, light up again
enum : uint8_t { LIGHT_SET = 0, LIGHT_STOP = 1, LIGHT_RESUME = 2 };

// light: [what effect speed brightness colour direction]
enum : size_t { L_WHAT, L_EFFECT, L_SPEED, L_BRIGHTNESS, L_COLOUR, L_DIRECTION, LIGHT_SIZE };
// speed 1 (fast) to 10 (slow), brightness 0 to 50 in steps of 5, colour 1 to 7 out of the palette or 8 = all in turn
constexpr int SPEED_MAX = 10, BRIGHTNESS_STEP = 5, BRIGHTNESS_STEPS = 10;
constexpr uint8_t FACTORY_LIGHT[LIGHT_SIZE] = {0, 3, 5, 50, 1, 1};
// 0x33 to 0x37 show one of the five colour sets, each a colour per key. 1 is the whole board in one palette colour
constexpr uint8_t EFFECT_ONE_COLOUR = 1, EFFECT_SET = 0x33, SETS = 5;

struct effect_number { uint8_t device; rockcat_effect effect; };
// the first one of an effect is the one that gets written. 7 and 9 are variants Swarm had no button for, Fn reaches them
constexpr effect_number EFFECTS[] = {
    {EFFECT_SET, ROCKCAT_EFFECT_FULLY_LIT}, {EFFECT_ONE_COLOUR, ROCKCAT_EFFECT_FULLY_LIT}, {2, ROCKCAT_EFFECT_BREATHING}, {3, ROCKCAT_EFFECT_WAVE},
    {4, ROCKCAT_EFFECT_FADE}, {5, ROCKCAT_EFFECT_SNAKE}, {6, ROCKCAT_EFFECT_RIPPLE}, {7, ROCKCAT_EFFECT_FADE}, {8, ROCKCAT_EFFECT_COLOR_CYCLE},
    {9, ROCKCAT_EFFECT_SNAKE}, {10, ROCKCAT_EFFECT_RAIN}, {11, ROCKCAT_EFFECT_SNAIL}, {12, ROCKCAT_EFFECT_SCANNING}, {13, ROCKCAT_EFFECT_RADAR}};
// direction 1 to 4
constexpr int DIRECTIONS[] = {ROCKCAT_FLOW_RIGHT, ROCKCAT_FLOW_LEFT, ROCKCAT_FLOW_UP, ROCKCAT_FLOW_DOWN};

uint8_t checksum(const uint8_t *cmd) // the 7 bytes in front of the checksum
{
    unsigned sum = 0;
    for (int i = 0; i < 7; ++i)
        sum += cmd[i];
    return static_cast<uint8_t>(0xff - (sum & 0xff));
}

int send(rockcat_device *dev, uint8_t request, const uint8_t *payload)
{
    uint8_t out[9] = {0, request};
    std::memcpy(out + 2, payload, 6);
    out[8] = checksum(out + 1);
    return dev->io->set_feature(out, sizeof out);
}

// the answer starts with the request and, where there is one, the number that was asked for. there is only one buffer for
// commands and answers, so when another program talks to it meanwhile something of that can sit in it instead. so be quick, the
// answer is there right away, and ask again after a pause that isnt always the same: two of us retrying in step never get out of it
int ask(rockcat_device *dev, uint8_t request, const uint8_t *question, uint8_t *payload)
{
    int r = send(dev, GET | request, question);
    if (r != ROCKCAT_OK)
        return r;
    const bool numbered = request == REQ_MACRO || request == REQ_COLOURS || request == REQ_PALETTE;
    for (int tries = 0; tries < 20; ++tries) {
        if (tries) {
            dev->io->sleep_ms(1 + static_cast<int>(std::chrono::steady_clock::now().time_since_epoch().count() / 1000 % 17));
            r = send(dev, GET | request, question);
        }
        if (r != ROCKCAT_OK)
            return r;
        dev->io->sleep_ms(1);
        uint8_t in[9] = {0};
        r = dev->io->get_feature(in, sizeof in);
        if (r < 0)
            return r;
        if (in[1] != (GET | request) || (numbered && in[3] != question[1]))
            continue;
        std::memcpy(payload, in + 2, 6);
        return ROCKCAT_OK;
    }
    return ROCKCAT_ERR_BUSY;
}

int read_bulk(rockcat_device *dev, uint8_t request, const uint8_t *question, uint8_t *buf, int packets)
{
    int r = ROCKCAT_ERR_BUSY;
    for (int tries = 0; tries < 4 && r == ROCKCAT_ERR_BUSY; ++tries) {
        uint8_t answer[6], junk[PACKET];
        for (int i = 0; i < 64 && dev->io->read(junk, sizeof junk, 0) > 0; ++i) {
        }
        r = ask(dev, request, question, answer);
        for (int i = 0; r == ROCKCAT_OK && i < packets; ++i) {
            int n = dev->io->read(buf + PACKET * i, PACKET, 500);
            r = n < 0 ? n : n == PACKET ? ROCKCAT_OK : ROCKCAT_ERR_BUSY;
        }
    }
    return r;
}

// nothing says "stored", so look at what came out of it. the keyboard needs a moment for its flash
int write_bulk(rockcat_device *dev, uint8_t request, const uint8_t *declaration, const uint8_t *buf, int packets)
{
    int r = ROCKCAT_OK;
    for (int tries = 0; tries < 3; ++tries) {
        r = send(dev, request, declaration);
        dev->io->sleep_ms(50);
        for (int i = 0; r == ROCKCAT_OK && i < packets; ++i) {
            uint8_t out[PACKET + 1] = {0};
            std::memcpy(out + 1, buf + PACKET * i, PACKET);
            r = dev->io->write(out, sizeof out);
        }
        if (r != ROCKCAT_OK)
            return r;
        dev->io->sleep_ms(200);
        uint8_t back[TABLE];
        r = read_bulk(dev, request, declaration, back, packets);
        if (r == ROCKCAT_OK && std::memcmp(back, buf, static_cast<size_t>(packets * PACKET)) == 0)
            return ROCKCAT_OK;
        if (r == ROCKCAT_OK)
            r = ROCKCAT_ERR_REJECTED;
    }
    return r;
}

// the light from the pc. a colour per key only gets in through the flash, but the palette sits in RAM and the one colour
// effect looks into it all the time. so that effect goes on and its palette entry gets changed as often as we like: the
// whole board in one colour. entry 6 makes the firmware save the palette, every other one costs the flash nothing
constexpr uint8_t PC_ENTRY = 5, PC_COLOUR = PC_ENTRY + 1;

// what the keyboard had before the pc took the light. in the config file and not in here, so it survives a crash and the
// cli knows it too: whoever reads the profile meanwhile should see that and not our own doing
struct before_pc {
    uint8_t light[LIGHT_SIZE], rgb[3];
};
const char *const BEFORE_KEY = "light_before_pc";

bool load_before(rockcat_device *dev, before_pc *b)
{
    const std::string text = config_get(dev->desc->pid, 0, BEFORE_KEY);
    uint8_t v[sizeof *b];
    if (text.size() != 2 * sizeof v)
        return false;
    for (size_t i = 0; i < sizeof v; ++i) {
        char *end = nullptr;
        const std::string byte = text.substr(2 * i, 2);
        v[i] = static_cast<uint8_t>(std::strtoul(byte.c_str(), &end, 16));
        if (*end)
            return false;
    }
    std::memcpy(b, v, sizeof v);
    return true;
}

bool save_before(rockcat_device *dev, const before_pc *b) // nullptr = the keyboard has its own light
{
    std::string text;
    for (size_t i = 0; b && i < sizeof *b; ++i) {
        char t[4];
        std::snprintf(t, sizeof t, "%02x", reinterpret_cast<const uint8_t *>(b)[i]);
        text += t;
    }
    return config_set(dev->desc->pid, 0, BEFORE_KEY, text);
}

// somebody at the keyboard can pick another effect with Fn while the pc draws, then its theirs again
bool pc_light_on(const uint8_t *light) { return light[L_EFFECT] == EFFECT_ONE_COLOUR && light[L_COLOUR] == PC_COLOUR; }

constexpr uint8_t NOTHING[6] = {};

// looks if it arrived, a frame from another program can wipe it before the keyboard gets to it
int put_light(rockcat_device *dev, const uint8_t *light, uint8_t what)
{
    uint8_t out[LIGHT_SIZE], now[LIGHT_SIZE];
    std::memcpy(out, light, sizeof out);
    out[L_WHAT] = what;
    for (int tries = 0; tries < 3; ++tries) {
        int r = send(dev, REQ_LIGHT, out);
        if (r != ROCKCAT_OK)
            return r;
        dev->io->sleep_ms(50);
        r = ask(dev, REQ_LIGHT, NOTHING, now);
        if (r != ROCKCAT_OK)
            return r;
        if (std::memcmp(now + 1, out + 1, LIGHT_SIZE - 1) == 0)
            return ROCKCAT_OK;
    }
    return ROCKCAT_ERR_REJECTED;
}

int set_palette(rockcat_device *dev, int entry, const uint8_t *rgb)
{
    const uint8_t p[6] = {0, static_cast<uint8_t>(entry), rgb[0], rgb[1], rgb[2], 0};
    return send(dev, REQ_PALETTE, p);
}

constexpr uint8_t KEYS_DECLARATION[6] = {0x01, 0, TABLE_PACKETS, 0, 0, 0};

// a key slot: [type modifier key modifier]
enum : uint8_t { T_KEY = 0x00, T_SYSTEM = 0x01, T_FN = 0x02, T_CONSUMER = 0x03, T_MACRO = 0x04 };
// macros: played so many times (a second press stops it), or as long as the key is held
enum : uint8_t { PLAY_COUNT = 1, PLAY_HELD = 2 };
// 0xffff would be "no macro here". that many times is endless enough
constexpr uint16_t PLAY_ENDLESS = 0xfffe;
// Fn and the key that switches the game mode: losing those is no fun. Enter and the key next to it are swapped on an ISO
// board, by always taking them from the factory table
constexpr int SLOT_WIN = 6, SLOT_FN = 60, SLOT_ENTER = 80, SLOT_HASH = 81, SLOT_MODE = 125;

rockcat_assignment decode(const uint8_t *k)
{
    const uint8_t second = k[3] > 1 ? k[3] : 0; // the windows key comes with a 1 there
    switch (k[0]) {
    case T_KEY:
        if (!k[1] && !second)
            return rockcat_assignment{k[2], 0, 0};
        if (mask_of(k[1]) && (!second || mask_of(second)))
            return rockcat_assignment{ROCKCAT_KF_SHORTCUT, static_cast<uint8_t>(mask_of(k[1]) | mask_of(second)), k[2]};
        break;
    case T_SYSTEM:
        for (const auto &s : SYSTEM)
            if (s[0] == k[2])
                return rockcat_assignment{s[1], 0, 0};
        break;
    case T_FN:
        return rockcat_assignment{ROCKCAT_KF_FN, 0, 0};
    case T_CONSUMER:
        if (uint8_t f = function_of(static_cast<uint16_t>(k[2] | k[3] << 8)))
            return rockcat_assignment{f, 0, 0};
        break;
    case T_MACRO:
        return rockcat_assignment{ROCKCAT_KF_MACRO, 0, 0};
    default:
        break;
    }
    return rockcat_assignment{KEPT, k[0], k[2]};
}

// false = cant be written. macros are not in here, they need a number first
bool encode(int slot, const rockcat_assignment &a, uint8_t *k)
{
    uint8_t out[4] = {T_KEY, 0, 0, 0};
    if (a.type == ROCKCAT_KF_SHORTCUT) {
        if (!two_modifiers(a.param1, &out[1], &out[3]))
            return false;
        out[2] = a.param2;
    } else if (a.param1 || a.param2) {
        return false;
    } else if (!is_function(a.type) || a.type == 0x00) {
        out[2] = a.type;
        if (slot == SLOT_WIN && a.type == FACTORY_KEYS[4 * SLOT_WIN + 2])
            out[3] = FACTORY_KEYS[4 * SLOT_WIN + 3];
    } else if (uint16_t usage = consumer_of(a.type)) {
        out[0] = T_CONSUMER;
        out[2] = usage & 0xff;
        out[3] = static_cast<uint8_t>(usage >> 8);
    } else {
        for (const auto &s : SYSTEM)
            if (s[1] == a.type) {
                out[0] = T_SYSTEM;
                out[2] = s[0];
            }
        if (!out[0])
            return false;
    }
    std::memcpy(k, out, 4);
    return true;
}

// a macro is 96 words, high byte first: how often to play it, then a word per event, 0000 at the end. an event is
// [bit 15: let go, bits 8 to 14: wait before it in ms, HID usage]. 7f as the wait = the next word is the wait
constexpr int MACRO_WORDS = MACRO / 2;
constexpr uint16_t LONG_WAIT = 0x7f;
// the keyboard counts in tens, and a wait of 0 makes it count down from 65536
constexpr int SHORTEST_WAIT = 10;

void put_word(uint8_t *buf, int at, int value)
{
    buf[2 * at] = static_cast<uint8_t>(value >> 8);
    buf[2 * at + 1] = static_cast<uint8_t>(value);
}
uint16_t word(const uint8_t *buf, int at) { return static_cast<uint16_t>(buf[2 * at] << 8 | buf[2 * at + 1]); }

// false = too long. the keyboard waits before an event and rockcat after it, so the wait after the last one gets lost
bool encode_macro(const rockcat_macro &m, uint8_t *buf)
{
    std::memset(buf, 0, MACRO);
    put_word(buf, 0, m.mode == ROCKCAT_MACRO_INFINITE ? PLAY_ENDLESS : std::max<int>(1, m.loop));
    int at = 1, wait = SHORTEST_WAIT;
    for (int i = 0; i < m.count; ++i) {
        const bool extra = wait >= LONG_WAIT;
        if (at + extra + 1 >= MACRO_WORDS)
            return false;
        put_word(buf, at++, (m.keys[i].action == ROCKCAT_KEY_RELEASE ? 0x8000 : 0) | (extra ? LONG_WAIT : wait) << 8 | m.keys[i].key);
        if (extra)
            put_word(buf, at++, wait);
        wait = std::max<int>(SHORTEST_WAIT, m.keys[i].delay_ms);
    }
    return true;
}

void decode_macro(const uint8_t *buf, uint8_t mode, rockcat_macro *m)
{
    std::memset(m, 0, sizeof *m);
    const uint16_t times = word(buf, 0);
    m->loop = static_cast<uint8_t>(std::min<int>(times, 255));
    m->mode = mode == PLAY_HELD ? ROCKCAT_MACRO_WHILE_PRESSED : times == PLAY_ENDLESS ? ROCKCAT_MACRO_INFINITE : ROCKCAT_MACRO_ON_PRESS;
    if (m->mode == ROCKCAT_MACRO_INFINITE)
        m->loop = 1;
    if (times == 0xffff)
        return; // never written
    for (int at = 1; at < MACRO_WORDS && word(buf, at); ++at) {
        const uint16_t w = word(buf, at);
        int wait = (w >> 8) & 0x7f;
        if (wait == LONG_WAIT && at + 1 < MACRO_WORDS)
            wait = word(buf, ++at);
        if (m->count)
            m->keys[m->count - 1].delay_ms = static_cast<uint16_t>(wait);
        m->keys[m->count].key = static_cast<uint8_t>(w);
        m->keys[m->count].action = w & 0x8000 ? ROCKCAT_KEY_RELEASE : ROCKCAT_KEY_PRESS;
        ++m->count;
    }
}

struct fx_profile final : rockcat_profile {
    uint8_t keys[TABLE] = {}, colours[TABLE] = {}, light[LIGHT_SIZE] = {};
    uint8_t iso = 0;
    bool keys_dirty = false, colours_dirty = false, light_dirty = false;
    std::map<int, std::vector<uint8_t>> macros; // by number, waiting for the next write

    using rockcat_profile::rockcat_profile;
    rockcat_profile *clone() const override { return new fx_profile(*this); }

    int set_shown() const { return light[L_EFFECT] >= EFFECT_SET && light[L_EFFECT] < EFFECT_SET + SETS ? light[L_EFFECT] - EFFECT_SET : 0; }
    void colour_question(uint8_t *q) const
    {
        std::memset(q, 0, 6);
        q[1] = static_cast<uint8_t>(set_shown());
        q[2] = TABLE_PACKETS;
    }

    int read_light(rockcat_device *dev) override
    {
        light_dirty = colours_dirty = false;
        int r = ask(dev, REQ_LIGHT, NOTHING, light);
        if (r != ROCKCAT_OK)
            return r;
        before_pc b;
        if (pc_light_on(light) && load_before(dev, &b)) {
            b.light[L_BRIGHTNESS] = light[L_BRIGHTNESS]; // (Fn still dims it)
            std::memcpy(light, b.light, sizeof light);
        }
        uint8_t q[6];
        colour_question(q);
        return read_bulk(dev, REQ_COLOURS, q, colours, TABLE_PACKETS);
    }

    int read(rockcat_device *dev) override
    {
        uint8_t answer[6];
        int r = ask(dev, REQ_ISO, NOTHING, answer);
        if (r != ROCKCAT_OK)
            return r;
        iso = answer[0];
        r = read_light(dev);
        if (r != ROCKCAT_OK)
            return r;
        keys_dirty = false;
        macros.clear();
        return read_bulk(dev, REQ_KEYS, KEYS_DECLARATION, keys, TABLE_PACKETS);
    }

    int send_light(rockcat_device *dev, uint8_t what)
    {
        uint8_t out[LIGHT_SIZE];
        std::memcpy(out, light, sizeof out);
        before_pc b;
        if (load_before(dev, &b)) {
            uint8_t now[LIGHT_SIZE];
            int a = ask(dev, REQ_LIGHT, NOTHING, now);
            if (a != ROCKCAT_OK)
                return a;
            if (pc_light_on(now)) {
                // the pc has the light: this is for later, for now only the brightness of it counts
                std::memcpy(b.light, light, sizeof light);
                if (!save_before(dev, &b))
                    return ROCKCAT_ERR_IO;
                out[L_EFFECT] = EFFECT_ONE_COLOUR;
                out[L_COLOUR] = PC_COLOUR;
            }
        }
        return put_light(dev, out, what);
    }

    int write_tables(rockcat_device *dev)
    {
        // macros first, so no key ever points at one that isnt there yet
        while (!macros.empty()) {
            const uint8_t q[6] = {0, static_cast<uint8_t>(macros.begin()->first), MACRO_PACKETS, 0, 0, 0};
            int r = write_bulk(dev, REQ_MACRO, q, macros.begin()->second.data(), MACRO_PACKETS);
            if (r != ROCKCAT_OK)
                return r;
            macros.erase(macros.begin());
        }
        if (keys_dirty) {
            int r = write_bulk(dev, REQ_KEYS, KEYS_DECLARATION, keys, TABLE_PACKETS);
            if (r != ROCKCAT_OK)
                return r;
            keys_dirty = false;
        }
        if (colours_dirty) {
            uint8_t q[6];
            colour_question(q);
            int r = write_bulk(dev, REQ_COLOURS, q, colours, TABLE_PACKETS);
            if (r != ROCKCAT_OK)
                return r;
            colours_dirty = false;
        }
        return ROCKCAT_OK;
    }

    int write(rockcat_device *dev) override
    {
        if (!keys_dirty && !colours_dirty && macros.empty()) {
            if (!light_dirty)
                return ROCKCAT_OK;
            int r = send_light(dev, LIGHT_SET);
            light_dirty = light_dirty && r != ROCKCAT_OK;
            return r;
        }
        // dark meanwhile like Swarm does it, and back on whatever happens
        int r = send_light(dev, LIGHT_STOP);
        if (r != ROCKCAT_OK)
            return r;
        r = write_tables(dev);
        int on = send_light(dev, LIGHT_RESUME);
        if (on == ROCKCAT_OK)
            light_dirty = false;
        return r != ROCKCAT_OK ? r : on;
    }

    int set_index(int i) override
    {
        if (i != 0)
            return ROCKCAT_ERR_ARGUMENT;
        keys_dirty = colours_dirty = light_dirty = true;
        return ROCKCAT_OK;
    }

    void export_payload(std::vector<uint8_t> &out) const override
    {
        out.insert(out.end(), keys, keys + TABLE);
        out.insert(out.end(), light, light + LIGHT_SIZE);
        out.insert(out.end(), colours, colours + TABLE);
    }

    int import_payload(const uint8_t *buf, size_t len) override
    {
        if (len != TABLE + LIGHT_SIZE + TABLE)
            return ROCKCAT_ERR_ARGUMENT;
        std::memcpy(keys, buf, TABLE);
        std::memcpy(light, buf + TABLE, LIGHT_SIZE);
        std::memcpy(colours, buf + TABLE + LIGHT_SIZE, TABLE);
        return set_index(index);
    }

    int get_int(rockcat_setting which, int *value) const override
    {
        if (!value)
            return ROCKCAT_ERR_ARGUMENT;
        switch (which) {
        case ROCKCAT_SET_EFFECT:
            *value = ROCKCAT_EFFECT_FULLY_LIT; // the other four colour sets
            for (const effect_number &e : EFFECTS)
                if (e.device == light[L_EFFECT])
                    *value = e.effect;
            break;
        case ROCKCAT_SET_EFFECT_SPEED:
            *value = SPEED_MAX + 1 - std::min<int>(SPEED_MAX, std::max<int>(1, light[L_SPEED]));
            break;
        case ROCKCAT_SET_BRIGHTNESS:
            *value = std::min(light[L_BRIGHTNESS] / BRIGHTNESS_STEP, BRIGHTNESS_STEPS) * 255 / BRIGHTNESS_STEPS;
            break;
        case ROCKCAT_SET_EFFECT_COLOR:
            *value = std::min<int>(ROCKCAT_EFFECT_COLORS, std::max<int>(1, light[L_COLOUR])) - 1;
            break;
        case ROCKCAT_SET_EFFECT_DIRECTION:
            *value = DIRECTIONS[light[L_DIRECTION] >= 1 && light[L_DIRECTION] <= 4 ? light[L_DIRECTION] - 1 : 0];
            break;
        default:
            return ROCKCAT_ERR_UNSUPPORTED;
        }
        return ROCKCAT_OK;
    }

    int set_int(rockcat_setting which, int value) override
    {
        int now = 0;
        int r = get_int(which, &now);
        if (r != ROCKCAT_OK || now == value)
            return r; // (what it has can be a variant of the same thing, that stays)
        uint8_t l[LIGHT_SIZE];
        std::memcpy(l, light, sizeof l);
        switch (which) {
        case ROCKCAT_SET_EFFECT: {
            const effect_number *found = nullptr;
            for (const effect_number &e : EFFECTS)
                if (!found && e.effect == value)
                    found = &e;
            if (!found)
                return ROCKCAT_ERR_ARGUMENT;
            l[L_EFFECT] = found->device;
            break;
        }
        case ROCKCAT_SET_EFFECT_SPEED:
            if (value < 1 || value > SPEED_MAX)
                return ROCKCAT_ERR_ARGUMENT;
            l[L_SPEED] = static_cast<uint8_t>(SPEED_MAX + 1 - value);
            break;
        case ROCKCAT_SET_BRIGHTNESS:
            if (value < 0 || value > 255)
                return ROCKCAT_ERR_ARGUMENT;
            l[L_BRIGHTNESS] = static_cast<uint8_t>((value * BRIGHTNESS_STEPS + 127) / 255 * BRIGHTNESS_STEP);
            break;
        case ROCKCAT_SET_EFFECT_COLOR:
            if (value < 0 || value >= ROCKCAT_EFFECT_COLORS)
                return ROCKCAT_ERR_ARGUMENT;
            l[L_COLOUR] = static_cast<uint8_t>(value + 1);
            break;
        case ROCKCAT_SET_EFFECT_DIRECTION: {
            const int *d = std::find(std::begin(DIRECTIONS), std::end(DIRECTIONS), value);
            if (d == std::end(DIRECTIONS))
                return ROCKCAT_ERR_ARGUMENT;
            l[L_DIRECTION] = static_cast<uint8_t>(d - DIRECTIONS + 1);
            break;
        }
        default:
            return ROCKCAT_ERR_UNSUPPORTED;
        }
        if (std::memcmp(l, light, sizeof l) != 0) {
            std::memcpy(light, l, sizeof l);
            light_dirty = true;
        }
        return ROCKCAT_OK;
    }

    // the colours of "fully lit". while some other effect runs they are what comes back when it gets picked
    int get_led(int led, rockcat_color *c, int *enabled) const override
    {
        if (led < 0 || led >= KEYS)
            return ROCKCAT_ERR_ARGUMENT;
        const uint8_t *k = colours + 4 * led;
        rockcat_color colour{255, k[1], k[2], k[3]};
        if (light[L_EFFECT] == EFFECT_ONE_COLOUR) {
            int which = 0;
            get_int(ROCKCAT_SET_EFFECT_COLOR, &which);
            rockcat_effect_color(which, &colour);
        }
        if (c)
            *c = colour;
        if (enabled)
            *enabled = colour.r || colour.g || colour.b;
        return ROCKCAT_OK;
    }

    int set_led(int led, rockcat_color c, int enabled) override
    {
        rockcat_color now;
        int r = get_led(led, &now, nullptr);
        if (r != ROCKCAT_OK)
            return r;
        // no "this key is off" here, a dark key is black. alpha goes into the colour, the brightness is for the whole board
        const int a = enabled ? c.a : 0;
        const uint8_t want[4] = {0, static_cast<uint8_t>((c.r * a + 127) / 255), static_cast<uint8_t>((c.g * a + 127) / 255),
                                 static_cast<uint8_t>((c.b * a + 127) / 255)};
        if (want[1] == now.r && want[2] == now.g && want[3] == now.b)
            return ROCKCAT_OK;
        if (light[L_EFFECT] == EFFECT_ONE_COLOUR) {
            // one colour for all cant do that: same look as a colour set, then change the one key
            for (int i = 0; i < KEYS; ++i) {
                const uint8_t same[4] = {0, now.r, now.g, now.b};
                std::memcpy(colours + 4 * i, same, 4);
            }
            light[L_EFFECT] = EFFECT_SET;
            light_dirty = true;
        }
        std::memcpy(colours + 4 * led, want, 4);
        colours_dirty = true;
        return ROCKCAT_OK;
    }

    bool known(int layer, int input) const { return layer == 0 && input >= 0 && input < KEYS && on_board(KEYBOARD, input); }
    bool fixed(int input) const
    {
        return input == SLOT_FN || input == SLOT_MODE || (iso && (input == SLOT_ENTER || input == SLOT_HASH));
    }

    int get_input(int layer, int input, rockcat_assignment *a) const override
    {
        if (!a || !known(layer, input))
            return ROCKCAT_ERR_ARGUMENT;
        *a = input == SLOT_MODE ? rockcat_assignment{KEPT, keys[4 * input], 0} : decode(keys + 4 * input);
        return ROCKCAT_OK;
    }

    int set_input(int layer, int input, const rockcat_assignment *a) override
    {
        rockcat_assignment now;
        if (!a || get_input(layer, input, &now) != ROCKCAT_OK)
            return ROCKCAT_ERR_ARGUMENT;
        if (now.type == a->type && now.param1 == a->param1 && now.param2 == a->param2)
            return ROCKCAT_OK;
        if (a->type == KEPT || fixed(input))
            return ROCKCAT_ERR_ARGUMENT;
        uint8_t *k = keys + 4 * input;
        if (a->type == ROCKCAT_KF_MACRO) {
            auto p = parked.find(input);
            const int number = p != parked.end() ? p->second.number : free_macro();
            if (number < 0)
                return ROCKCAT_ERR_ARGUMENT;
            const uint8_t mode = p != parked.end() ? p->second.mode : static_cast<uint8_t>(PLAY_COUNT);
            const uint8_t slot[4] = {T_MACRO, mode, static_cast<uint8_t>(number), 0};
            std::memcpy(k, slot, 4);
        } else if (!encode(input, *a, k)) {
            return ROCKCAT_ERR_ARGUMENT;
        }
        keys_dirty = true;
        return ROCKCAT_OK;
    }

    int input_room(int layer, int input) const override
    {
        if (!known(layer, input))
            return ROCKCAT_ERR_ARGUMENT;
        return fixed(input) ? 0 : ROCKCAT_ROOM_KEY | ROCKCAT_ROOM_PARAMS | ROCKCAT_ROOM_MACRO;
    }

    int factory_input(int layer, int input, rockcat_assignment *a) const override
    {
        if (!a || !known(layer, input))
            return ROCKCAT_ERR_ARGUMENT;
        *a = input == SLOT_MODE ? rockcat_assignment{KEPT, FACTORY_KEYS[4 * input], 0} : decode(FACTORY_KEYS + 4 * input);
        return ROCKCAT_OK;
    }

    int reset_inputs() override
    {
        std::memcpy(keys, FACTORY_KEYS, sizeof FACTORY_KEYS);
        keys_dirty = true;
        parked.clear();
        return ROCKCAT_OK;
    }

    // 35 macros for the whole board, a key says which. which one a key got before its assignment says so is in parked
    struct parking {
        int number;
        uint8_t mode;
    };
    std::map<int, parking> parked;

    int free_macro() const
    {
        for (int n = 0; n < MACROS; ++n) {
            bool used = false;
            for (int i = 0; i < KEYS; ++i)
                used = used || (keys[4 * i] == T_MACRO && keys[4 * i + 2] == n);
            for (const auto &p : parked)
                used = used || p.second.number == n;
            if (!used)
                return n;
        }
        return -1;
    }

    int get_macro(rockcat_device *dev, int layer, int input, rockcat_macro *m) const override
    {
        if (!m || !known(layer, input))
            return ROCKCAT_ERR_ARGUMENT;
        const uint8_t *k = keys + 4 * input;
        if (k[0] != T_MACRO || k[2] >= MACROS) {
            std::memset(m, 0, sizeof *m);
            return ROCKCAT_OK;
        }
        uint8_t buf[MACRO];
        auto waiting = macros.find(k[2]);
        if (waiting != macros.end()) {
            std::memcpy(buf, waiting->second.data(), MACRO);
        } else {
            const uint8_t q[6] = {0, k[2], MACRO_PACKETS, 0, 0, 0};
            int r = read_bulk(dev, REQ_MACRO, q, buf, MACRO_PACKETS);
            if (r != ROCKCAT_OK)
                return r;
        }
        decode_macro(buf, k[1], m);
        return ROCKCAT_OK;
    }

    int set_macro(int layer, int input, const rockcat_macro *m) override
    {
        if (!m || m->count > ROCKCAT_MACRO_KEYSTROKES || !known(layer, input) || fixed(input))
            return ROCKCAT_ERR_ARGUMENT;
        std::vector<uint8_t> buf(MACRO);
        if (!encode_macro(*m, buf.data()))
            return ROCKCAT_ERR_ARGUMENT;
        uint8_t *k = keys + 4 * input;
        auto p = parked.find(input);
        const int number = k[0] == T_MACRO && k[2] < MACROS ? k[2] : p != parked.end() ? p->second.number : free_macro();
        if (number < 0)
            return ROCKCAT_ERR_ARGUMENT;
        const uint8_t mode = m->mode == ROCKCAT_MACRO_WHILE_PRESSED ? PLAY_HELD : PLAY_COUNT;
        parked[input] = parking{number, mode};
        macros[number] = buf;
        if (k[0] == T_MACRO && k[1] != mode) {
            k[1] = mode;
            keys_dirty = true;
        }
        return ROCKCAT_OK;
    }
};

rockcat_profile *new_profile(const device_desc *desc, int index) { return new fx_profile(desc, index); }

int firmware(rockcat_device *dev, char *buf, size_t len)
{
    uint8_t info[6];
    int r = ask(dev, REQ_INFO, NOTHING, info);
    if (r == ROCKCAT_OK)
        std::snprintf(buf, len, "%x.%02x", info[0], info[1]);
    return r;
}

// one setup and nothing to switch. asking for something proves somebody answers
int get_active(rockcat_device *dev, uint8_t *profile, uint8_t *count)
{
    uint8_t info[6];
    int r = ask(dev, REQ_INFO, NOTHING, info);
    if (r != ROCKCAT_OK)
        return r;
    if (profile)
        *profile = 0;
    if (count)
        *count = 1;
    return ROCKCAT_OK;
}

int set_active(rockcat_device *, uint8_t profile) { return profile == 0 ? ROCKCAT_OK : ROCKCAT_ERR_ARGUMENT; }

// (gets called again after every profile write and read, the light only goes into the flash when there is something new)
int direct_begin(rockcat_device *dev)
{
    uint8_t light[LIGHT_SIZE];
    int r = ask(dev, REQ_LIGHT, NOTHING, light);
    if (r != ROCKCAT_OK)
        return r;
    before_pc b;
    const bool known = load_before(dev, &b);
    if (known && pc_light_on(light))
        return ROCKCAT_OK;
    std::memcpy(b.light, light, sizeof light);
    if (!known) {
        const uint8_t q[6] = {0, PC_ENTRY, 0, 0, 0, 0};
        uint8_t answer[6];
        r = ask(dev, REQ_PALETTE, q, answer);
        if (r != ROCKCAT_OK)
            return r;
        std::memcpy(b.rgb, answer + 2, sizeof b.rgb);
    }
    if (!save_before(dev, &b))
        return ROCKCAT_ERR_IO;
    const uint8_t dark[3] = {};
    r = set_palette(dev, PC_ENTRY, dark);
    if (r != ROCKCAT_OK)
        return r;
    light[L_EFFECT] = EFFECT_ONE_COLOUR;
    light[L_COLOUR] = PC_COLOUR;
    dev->io->sleep_ms(5);
    return put_light(dev, light, LIGHT_SET);
}

int direct_frame(rockcat_device *dev, const rockcat_color *colors, int count)
{
    if (count != 1 && count != KEYS)
        return ROCKCAT_ERR_ARGUMENT;
    int sum[3] = {};
    for (int i = 0; i < count; ++i) {
        sum[0] += colors[i].r * colors[i].a / 255;
        sum[1] += colors[i].g * colors[i].a / 255;
        sum[2] += colors[i].b * colors[i].a / 255;
    }
    const uint8_t rgb[3] = {static_cast<uint8_t>(sum[0] / count), static_cast<uint8_t>(sum[1] / count), static_cast<uint8_t>(sum[2] / count)};
    int r = set_palette(dev, PC_ENTRY, rgb);
    dev->io->sleep_ms(2); // it only looks for a command once per round
    return r;
}

int direct_end(rockcat_device *dev)
{
    before_pc b;
    if (!load_before(dev, &b))
        return ROCKCAT_OK;
    uint8_t light[LIGHT_SIZE];
    int r = ask(dev, REQ_LIGHT, NOTHING, light);
    if (r == ROCKCAT_OK && pc_light_on(light)) {
        b.light[L_BRIGHTNESS] = light[L_BRIGHTNESS];
        r = put_light(dev, b.light, LIGHT_SET);
    }
    if (r == ROCKCAT_OK)
        r = set_palette(dev, PC_ENTRY, b.rgb);
    if (r == ROCKCAT_OK && !save_before(dev, nullptr))
        r = ROCKCAT_ERR_IO;
    return r;
}

int direct_active(rockcat_device *dev)
{
    uint8_t light[LIGHT_SIZE];
    return ask(dev, REQ_LIGHT, NOTHING, light) == ROCKCAT_OK && pc_light_on(light);
}
bool decode_event(const uint8_t *, int, rockcat_event *) { return false; }
const char *no_label(int) { return "?"; }
// the keys only do what the table says while the Mode key is lit, the rest of the time they are themselves
const char *layer_label(int layer) { return layer == 0 ? "Game mode" : "?"; }

int effect_takes(int effect, rockcat_setting which)
{
    switch (which) {
    case ROCKCAT_SET_EFFECT_SPEED:
        return effect != ROCKCAT_EFFECT_FULLY_LIT;
    case ROCKCAT_SET_EFFECT_COLOR:
        return effect != ROCKCAT_EFFECT_FULLY_LIT && effect != ROCKCAT_EFFECT_WAVE && effect != ROCKCAT_EFFECT_COLOR_CYCLE;
    case ROCKCAT_SET_EFFECT_DIRECTION:
        return effect == ROCKCAT_EFFECT_WAVE || effect == ROCKCAT_EFFECT_RADAR;
    default:
        return 1;
    }
}

const family_ops FAMILY = {firmware,      get_active,    set_active,   new_profile, direct_begin, direct_frame, direct_end,
                           nullptr,       direct_active, decode_event, no_label,    no_label,     layer_label,  type_label,
                           type_is_function, nullptr,    nullptr,      nullptr,     effect_takes};

// what makes sense with one colour for the whole board
constexpr uint64_t ENGINE_EFFECTS = uint64_t(1) << ROCKCAT_EFFECT_COLOR_FLOW | uint64_t(1) << ROCKCAT_EFFECT_HEARTBEAT |
                                    uint64_t(1) << ROCKCAT_EFFECT_BLINKING | MOUSE_MORE_EFFECTS;

constexpr uint64_t effect_mask()
{
    uint64_t mask = ENGINE_EFFECTS;
    for (const effect_number &e : EFFECTS)
        mask |= uint64_t(1) << e.effect;
    return mask;
}

const device_desc DEVICES[] = {
    {0x3246, "ROCCAT Suora FX", &FAMILY, nullptr, 0x00,
     {ROCKCAT_KIND_KEYBOARD, "suora-fx", ROCKCAT_TESTED_HARDWARE, "3.00", ROCKCAT_HAS_RGB | ROCKCAT_HAS_MACROS | ROCKCAT_HAS_DIRECT_LIGHT | ROCKCAT_DIRECT_ONE_COLOUR,
      1, KEYS, 1, KEYS, 0, 0, 0, 0, {0}, effect_mask(), ENGINE_EFFECTS, 1, SPEED_MAX, -1},
     &KEYBOARD, 150, 3, true, true, true},
};
const device_registration reg(DEVICES, static_cast<int>(sizeof DEVICES / sizeof DEVICES[0]));

// the pretend one. picky where the real one just does nothing (a wrong checksum), so a test notices
struct fx_sim final : transport {
    uint8_t keys[TABLE] = {}, colours[SETS][TABLE] = {}, macros[MACROS][MACRO];
    uint8_t light[LIGHT_SIZE], palette[7][3];
    uint8_t answer[8] = {};
    std::deque<std::vector<uint8_t>> queue;
    uint8_t *into = nullptr; // where the packets that come next belong
    int incoming = 0;
    std::mutex lock;

    fx_sim()
    {
        std::memcpy(keys, FACTORY_KEYS, sizeof FACTORY_KEYS);
        std::memcpy(light, FACTORY_LIGHT, sizeof light);
        std::memset(macros, 0xff, sizeof macros);
        for (int i = 0; i < 7; ++i) {
            rockcat_color c;
            rockcat_effect_color(i, &c);
            const uint8_t rgb[3] = {c.r, c.g, c.b};
            std::memcpy(palette[i], rgb, 3);
        }
        for (int s = 0; s < SETS; ++s)
            for (int i = 0; i < KEYS; ++i) {
                rockcat_color c;
                rockcat_effect_color(s, &c);
                const uint8_t k[4] = {0, c.r, c.g, c.b};
                std::memcpy(colours[s] + 4 * i, k, 4);
            }
    }

    // the table a request is about, nullptr = there is no such thing
    uint8_t *table(uint8_t request, const uint8_t *p, int *packets)
    {
        *packets = request == REQ_MACRO ? MACRO_PACKETS : TABLE_PACKETS;
        if (p[2] != *packets)
            return nullptr;
        return request == REQ_KEYS                           ? keys
               : request == REQ_COLOURS && p[1] < SETS       ? colours[p[1]]
               : request == REQ_MACRO && p[1] < MACROS       ? macros[p[1]]
                                                             : nullptr;
    }

    int get_feature(uint8_t *buf, size_t len) override
    {
        if (len != 9 || buf[0] != 0)
            return ROCKCAT_ERR_IO;
        std::memcpy(buf + 1, answer, 8);
        return 9;
    }

    int set_feature(const uint8_t *buf, size_t len) override
    {
        if (len != 9 || buf[0] != 0 || buf[8] != checksum(buf + 1) || incoming)
            return ROCKCAT_ERR_IO;
        const uint8_t request = buf[1] & 0x7f, *p = buf + 2;
        int packets = 0;
        uint8_t *t = table(request, p, &packets);
        if (!(buf[1] & GET)) {
            if (request == REQ_LIGHT) {
                std::memcpy(light, p, LIGHT_SIZE);
                light[L_WHAT] = 0;
            } else if (request == REQ_PALETTE && p[1] < 6) { // (6 = into the flash, nobody should)
                std::memcpy(palette[p[1]], p + 2, 3);
            } else if (request == REQ_PALETTE) {
                return ROCKCAT_ERR_IO;
            } else if (t) {
                into = t;
                incoming = packets;
            }
            return ROCKCAT_OK;
        }
        std::memcpy(answer, buf + 1, 7);
        answer[7] = 0;
        if (request == REQ_LIGHT)
            std::memcpy(answer + 1, light, LIGHT_SIZE);
        else if (request == REQ_PALETTE && p[1] < 7)
            std::memcpy(answer + 3, palette[p[1]], 3);
        else if (request == REQ_INFO)
            answer[1] = 3;
        else if (request == REQ_ISO)
            answer[1] = 1;
        for (int i = 0; t && i < packets; ++i)
            queue.emplace_back(t + PACKET * i, t + PACKET * (i + 1));
        return ROCKCAT_OK;
    }

    int write(const uint8_t *buf, size_t len) override
    {
        if (len != PACKET + 1 || buf[0] != 0 || !incoming)
            return ROCKCAT_ERR_IO;
        std::memcpy(into, buf + 1, PACKET);
        into += PACKET;
        --incoming;
        return ROCKCAT_OK;
    }

    int read(uint8_t *buf, size_t len, int timeout_ms) override
    {
        if (queue.empty()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(std::min(timeout_ms, 5)));
            return 0;
        }
        std::vector<uint8_t> r = queue.front();
        queue.pop_front();
        size_t n = std::min(len, r.size());
        std::memcpy(buf, r.data(), n);
        return static_cast<int>(n);
    }
    void sleep_ms(int) override {}
};

// one keyboard, however many handles are open on it
struct door final : transport {
    static fx_sim &shared()
    {
        static fx_sim s;
        return s;
    }
    int get_feature(uint8_t *buf, size_t len) override
    {
        std::lock_guard<std::mutex> g(shared().lock);
        return shared().get_feature(buf, len);
    }
    int set_feature(const uint8_t *buf, size_t len) override
    {
        std::lock_guard<std::mutex> g(shared().lock);
        return shared().set_feature(buf, len);
    }
    int write(const uint8_t *buf, size_t len) override
    {
        std::lock_guard<std::mutex> g(shared().lock);
        return shared().write(buf, len);
    }
    int read(uint8_t *buf, size_t len, int timeout_ms) override
    {
        std::lock_guard<std::mutex> g(shared().lock);
        return shared().read(buf, len, timeout_ms);
    }
    void sleep_ms(int) override {}
};

const sim_registration sim({"suora-fx", 0x3246, "ROCCAT Suora FX", 3, [] { return std::unique_ptr<transport>(new door); }});

} // namespace
