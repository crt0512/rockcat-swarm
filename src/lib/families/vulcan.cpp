// Vulcan 100 AIMO, Vulcan 120/121/122 AIMO, Vulcan TKL AIMO and Vulcan 80. the Ryos generation of the protocol (select on 04, key
// reports 06 07 0a 0b, lights in 0d) but the keyboard keeps ONE set of everything, Swarm had the five profiles on the pc and wrote
// whichever was active. the TKL has a longer 07 (more keys with an Fn side), the Vulcan 80 a smaller 0d: one colour (blue), a
// brightness byte per key. the Horde AIMO is the odd one: five real profiles in the keyboard and six light strips instead of a light
// per key. docs/protocol/vulcan.md
// a Vulcan 120 AIMO and a Horde AIMO were here for real, the rest is out of the Swarm modules, ROCCAT_Swarm_Monitor.exe and the firmware

#include "../internal.h"
#include "../keyboards.h"
#include "../sim_vulcan.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

#include "vulcan_keys.inc"
#include "vulcan_tables.inc"
#include "vulcan_80_keys.inc"
#include "vulcan_80_tables.inc"
#include "vulcan_tkl_keys.inc"
#include "vulcan_tkl_tables.inc"
#include "horde_keys.inc"
#include "horde_tables.inc"

const keyboard_layout VULCAN_AIMO_KEYBOARD = {VULCAN_AIMO_REGIONS, static_cast<int>(sizeof VULCAN_AIMO_REGIONS / sizeof VULCAN_AIMO_REGIONS[0]), 680, 370};
const keyboard_layout VULCAN_80_KEYBOARD = {VULCAN_80_REGIONS, static_cast<int>(sizeof VULCAN_80_REGIONS / sizeof VULCAN_80_REGIONS[0]), 680, 370};
const keyboard_layout HORDE_KEYBOARD = {HORDE_REGIONS, static_cast<int>(sizeof HORDE_REGIONS / sizeof HORDE_REGIONS[0]), 680, 370};
// the six strips of the Horde AIMO, left to right, looked at on a real one with a colour on each: 3 4 4 4 3 4 keys wide, which is the
// number row from M1 to the minus of the numpad. the dial is in no strip
constexpr int HORDE_ZONES = 6;
const light_zone HORDE_LIGHTS[HORDE_ZONES] = {};
const int HORDE_BORDERS[HORDE_ZONES - 1] = {134, 229, 325, 448, 526};
const keyboard_layout HORDE_AIMO_KEYBOARD = {HORDE_REGIONS, static_cast<int>(sizeof HORDE_REGIONS / sizeof HORDE_REGIONS[0]), 680, 370,
                                             HORDE_LIGHTS, HORDE_ZONES, HORDE_BORDERS, 259, 1};
// (14 = the mute button next to the dial, no rgb to set there)
const keyboard_layout VULCAN_TKL_KEYBOARD = {VULCAN_TKL_REGIONS, static_cast<int>(sizeof VULCAN_TKL_REGIONS / sizeof VULCAN_TKL_REGIONS[0]), 680, 370,
                                             nullptr, 0, nullptr, 14, 1};

// key numbers are Swarms (kb_matrix.xml index of the module). AIMO: 1 to 113, FX and the volume wheel (112, 113) have no byte anywhere
// we understand. Vulcan 80: 1 to 115, its Mute, Volume down, Volume up and light key (112 to 115) are plain keys in 06.
// TKL: 1 to 123, the numbering of the newer module (the Vulcan Pro one, Caps Lock is 67 there and Fn 116)
constexpr int INPUTS = 114, LEDS = 112, INPUTS_80 = 116, INPUTS_TKL = 124, INPUTS_HORDE = 260;

// which keys have three bytes where. F1 to Pause are key 2 to 16 on the big ones, normal in the first half of 07, with Fn in the
// second half. the 20 Easy-Shift keys are the ones out of the modules key_data_mapping.txt (1 to 5, Q to T, A to G, Z to B on a US board)
constexpr int EASY_KEYS = 20;
constexpr uint8_t EASY_KEY[EASY_KEYS] = {19, 20, 21, 22, 23, 41, 42, 43, 44, 45, 63, 64, 65, 66, 67, 82, 83, 84, 85, 86};
constexpr uint8_t FKEY[15] = {2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};

// what differs between the boards
struct model {
    uint16_t pid;
    bool mono;          // the Vulcan 80 light report: 156 bytes, a brightness per key, no colours
    int inputs;         // key numbers 0 .. inputs - 1
    int silent_from;    // keys from here on exist but have no byte we know of (FX and the volume wheel of the AIMO boards)
    const int16_t *slot; // key number -> byte in 06 after the header
    const int16_t *led; // key number -> led slot (colour boards)
    int leds;
    const uint8_t *fkeys; // the keys of 07 in order, the second half of 07 is the same keys with Fn held
    int fkey_count;
    const uint8_t *easy; // the 20 keys of 0b
    int caps, fn;        // the two keys of 0a
    const uint8_t *factory_06, *factory_07, *factory_0a, *factory_0b, *factory_0d;
    // what only some boards have. 0 / nullptr = not there
    uint16_t keys_size = 133;       // 06: 133 (128 slots), the Horde 149 (144)
    uint16_t light_size = 443;      // 0d
    bool light_known = true;        // false: 0d is read and written back as it is, nothing in it is offered
    bool has_extend = true;         // 09
    const uint8_t *mkeys = nullptr; // the Horde M keys in 08: [08 23 profile] + 5 keys x 3, the same 5 with Easy-Shift, checksum
    const uint8_t *factory_08 = nullptr;
    int profiles = 1;               // how many the keyboard keeps itself
    int zones = 0;                  // light strips instead of a light per key (the 58 byte 0d)
};
const model MODELS[] = {
    {0x307a, false, INPUTS, 112, KEY_SLOT, KEY_LED, LEDS, FKEY, 15, EASY_KEY, 62, 104, FACTORY_06, FACTORY_07, FACTORY_0A, FACTORY_0B, FACTORY_0D},
    {0x3098, false, INPUTS, 112, KEY_SLOT, KEY_LED, LEDS, FKEY, 15, EASY_KEY, 62, 104, FACTORY_06, FACTORY_07, FACTORY_0A, FACTORY_0B, FACTORY_0D},
    {0x2fee, false, INPUTS_TKL, INPUTS_TKL, KEY_SLOT_TKL, KEY_LED_TKL, INPUTS_TKL, FKEY_TKL, 23, EASY_TKL, 67, 116, FACTORY_TKL_06,
     FACTORY_TKL_07, FACTORY_TKL_0A, FACTORY_TKL_0B, FACTORY_TKL_0D},
    {0x5023, false, INPUTS_TKL, INPUTS_TKL, KEY_SLOT_TKL, KEY_LED_TKL, INPUTS_TKL, FKEY_TKL, 23, EASY_TKL, 67, 116, FACTORY_TKL_06,
     FACTORY_TKL_07, FACTORY_TKL_0A, FACTORY_TKL_0B, FACTORY_TKL_0D},
    {0x305c, true, INPUTS_80, INPUTS_80, KEY_SLOT_80, nullptr, INPUTS_80, FKEY, 15, EASY_KEY, 62, 104, FACTORY_80_06, FACTORY_80_07,
     FACTORY_80_0A, FACTORY_80_0B, FACTORY_80_0D},
    // the Horde and Horde AIMO: key number = slot, Caps Lock 258, the dial 259 (no byte we know of). light: 58 bytes. the plain one has
    // the same size but nobody has one to look at, so what we know about the AIMO stays with the AIMO
    {0x300c, false, INPUTS_HORDE, 259, HORDE_SLOT, nullptr, 0, HORDE_FKEY, 15, HORDE_EASY, 258, 69, HORDE_06, HORDE_07, HORDE_0A, HORDE_0B,
     HORDE_0D, 149, 58, false, false, HORDE_MKEY, HORDE_08},
    {0x303e, false, INPUTS_HORDE, 259, HORDE_SLOT, nullptr, 0, HORDE_FKEY, 15, HORDE_EASY, 258, 69, HORDE_06, HORDE_07, HORDE_0A, HORDE_0B,
     HORDE_AIMO_0D, 149, 58, true, false, HORDE_MKEY, HORDE_AIMO_08, 5, HORDE_ZONES},
};
const model &model_of(uint16_t pid)
{
    for (const model &m : MODELS)
        if (m.pid == pid)
            return m;
    return MODELS[0];
}

// the parts of a profile: report id, size, what goes into the select. sizes are what the firmware (VULCAN_AIMO_v1.36) checks,
// the Vulcan 80 firmware (V1.19) checks the same ones, only its 0d is LIGHT_80 bytes. the TKL has 07 with 23 keys instead of 15,
// size() below. here the sizes are the room we keep
// except 0b: the firmware takes 65 bytes ([0b 41 profile] + 20 keys), Swarm keeps a 294 byte one ([0b 26 01 profile] + 96 keys,
// the Ryos layout) in its default profile. maybe a newer firmware, maybe Swarm being Swarm. we keep room for the big one and
// use whichever the keyboard answers with
struct part {
    uint8_t id, request;
    uint16_t size;
};
// 08 (the Horde M keys) comes last so a backup of the other boards keeps its layout
enum { P_KEYS, P_FKEYS, P_EXTEND, P_CAPSFN, P_EASY, P_LIGHT, P_MKEYS, PARTS };
constexpr part PART[PARTS] = {{0x06, 0xa0, 149}, {0x07, 0xa1, 143}, {0x09, 0xa3, 43}, {0x0a, 0xa4, 8},
                              {0x0b, 0xa5, 294}, {0x0d, 0xb1, 443}, {0x08, 0xa2, 35}};
constexpr int MKEYS = 5;
constexpr size_t EASY_SHORT = 65;
constexpr uint16_t LIGHT_80 = 156;

// the real size of a part on a board
size_t size(const model &m, int p)
{
    switch (p) {
    case P_KEYS:   return m.keys_size;
    case P_FKEYS:  return 3 + 6 * static_cast<size_t>(m.fkey_count) + 2;
    case P_EXTEND: return m.has_extend ? PART[p].size : 0;
    case P_LIGHT:  return m.mono ? LIGHT_80 : m.light_size;
    case P_MKEYS:  return m.mkeys ? PART[p].size : 0;
    default:       return PART[p].size;
    }
}

// how long the 0b in front of us really is, and where its first key starts. 0 = makes no sense
size_t easy_length(const uint8_t *b)
{
    if (b[1] == EASY_SHORT)
        return EASY_SHORT;
    if (b[1] == (PART[P_EASY].size & 0xff) && b[2] == (PART[P_EASY].size >> 8))
        return PART[P_EASY].size;
    return 0;
}
size_t easy_head(const uint8_t *b) { return easy_length(b) == EASY_SHORT ? 3 : 4; }

constexpr size_t offset_of(int p)
{
    size_t o = 0;
    for (int i = 0; i < p; ++i)
        o += PART[i].size;
    return o;
}
constexpr size_t TOTAL = offset_of(PARTS);

// light report 0d: [0d bb 01 profile effect speed ? brightness theme] then the colours, then the checksum
enum : size_t { L_EFFECT = 4, L_SPEED = 5, L_BRIGHTNESS = 7, L_THEME = 8, L_COLOURS = 9 };

// Vulcan 80 0d: [0d 9c profile ? effect speed 05 ...] then brightness at 11 (a step 0 to 9, the keyboard stores what its own keys set it
// to there too), then from 14 one byte per key: 14 + the keys slot in 06. effects are the ones the firmware draws: 0 off, 1 lit (the
// bytes per key), 7 and 8, 0x11 keys light up when pressed and fade out. Swarm calls 7 and 8 breathing and heartbeat, what the
// firmware draws for them are sweeps across the board (a band running to and fro, the board filling up and emptying). anything
// else turns into 7 on the keyboard
enum : size_t { L80_BRIGHTNESS = 11, L80_KEYS = 14 };
constexpr uint8_t BRIGHTNESS_80[10] = {0x00, 0x0f, 0x1e, 0x32, 0x46, 0x64, 0x82, 0xa0, 0xc8, 0xff}; // firmware table at 0xa682
constexpr int EFFECTS_80[][2] = {{ROCKCAT_EFFECT_OFF, 0},       {ROCKCAT_EFFECT_FULLY_LIT, 1}, {ROCKCAT_EFFECT_BREATHING, 7},
                                 {ROCKCAT_EFFECT_HEARTBEAT, 8}, {ROCKCAT_EFFECT_FADE, 0x11}};

// Horde AIMO 0d: [0d 3a profile ? effect speed 05 theme ? ? ? brightness dim minutes] then six strips of [index r g b ff], zeros, checksum.
// the brightness is the step the dial counts (0 to 23). an index up to 0x32 means "the colour out of the keyboards own palette" and the
// rgb next to it is ignored, 0x33 means the rgb counts. out of the box the index is 0 = red everywhere, whatever the rgb says
enum : size_t { LH_BRIGHTNESS = 11, LH_DIM = 12, LH_MINUTES = 13, LH_ZONES = 14 };
constexpr int BRIGHTNESS_STEPS_H = 23, DIM_STEPS_H = 5;
constexpr uint8_t ZONE_OWN_COLOUR = 0x33;
// the palette, firmware 1.28 at 0xc8a7
constexpr uint32_t PALETTE_H[ZONE_OWN_COLOUR] = {
    0xff0000, 0xff1c00, 0xff3800, 0xff5400, 0xff7000, 0xff8c00, 0xffa800, 0xffc400, 0xffe000, 0xfffc00, 0xe8ff00, 0xccff00, 0xb0ff00,
    0x94ff00, 0x78ff00, 0x5cff00, 0x40ff00, 0x24ff00, 0x08ff00, 0x00ff14, 0x00ff30, 0x00ff4c, 0x00ff68, 0x00ff84, 0x00ffa0, 0x00ffbc,
    0x00ffd8, 0x00fff4, 0x00f0ff, 0x00d4ff, 0x00b8ff, 0x009cff, 0x0080ff, 0x0048ff, 0x0010ff, 0x0c00ff, 0x2800ff, 0x4400ff, 0x6000ff,
    0x7c00ff, 0x9800ff, 0xd000ff, 0xec00ff, 0xff00f8, 0xff00dc, 0xff00a4, 0xff0088, 0xff0050, 0xff0034, 0xff0018, 0xfe0b00};

// Swarms table for the brightness byte (index 1 to 69 -> pwm), out of ROCCAT_Swarm_Monitor.exe at 0x827780
constexpr uint8_t BRIGHTNESS[70] = {0,   0,   48,  51,  54,  57,  60,  63,  66,  69,  72,  75,  78,  81,  84,  87,  90,  93,
                                    96,  99,  102, 105, 108, 111, 114, 117, 120, 123, 126, 129, 132, 135, 138, 141, 144, 147,
                                    150, 153, 156, 159, 162, 165, 168, 171, 174, 177, 180, 183, 186, 189, 192, 195, 198, 201,
                                    204, 207, 210, 213, 216, 219, 222, 225, 228, 231, 234, 237, 240, 245, 250, 255};

int index_in(const uint8_t *list, int n, int key)
{
    for (int i = 0; i < n; ++i)
        if (list[i] == key)
            return i;
    return -1;
}

bool is_key(const model &m, int key)
{
    return key > 0 && key < m.inputs &&
           (m.slot[key] >= 0 || (m.mkeys && index_in(m.mkeys, MKEYS, key) >= 0) || key == m.caps || key == m.fn || key >= m.silent_from || index_in(m.fkeys, m.fkey_count, key) >= 0);
}

// where the byte(s) of a key on a layer are: part, offset, three bytes or one. part < 0 = nothing there
struct spot {
    int part = -1;
    size_t at = 0;
    bool wide = false;
};

spot find(const model &m, int layer, int key)
{
    spot s;
    const int f = index_in(m.fkeys, m.fkey_count, key);
    const int mk = m.mkeys ? index_in(m.mkeys, MKEYS, key) : -1;
    if (mk >= 0 && layer <= 1)
        return spot{P_MKEYS, 3 + 3 * static_cast<size_t>(layer * MKEYS + mk), true};
    if (layer == 0) {
        if (f >= 0)
            s = spot{P_FKEYS, 3 + 3 * static_cast<size_t>(f), true};
        else if (key == m.caps)
            s = spot{P_CAPSFN, 3, false};
        else if (key == m.fn)
            s = spot{P_CAPSFN, 4, false};
        else if (m.slot[key] >= 0)
            s = spot{P_KEYS, 3 + static_cast<size_t>(m.slot[key]), false};
    } else if (layer == 1) {
        int e = index_in(m.easy, EASY_KEYS, key);
        if (e >= 0)
            s = spot{P_EASY, 3 * static_cast<size_t>(e), true}; // from the first key, the header length depends on the report
    } else if (layer == 2) {
        if (f >= 0)
            s = spot{P_FKEYS, 3 + 3 * static_cast<size_t>(m.fkey_count + f), true};
    }
    return s;
}

const uint8_t *factory(const model &m, int p)
{
    switch (p) {
    case P_KEYS:   return m.factory_06;
    case P_FKEYS:  return m.factory_07;
    case P_CAPSFN: return m.factory_0a;
    case P_EASY:   return m.factory_0b;
    case P_MKEYS:  return m.factory_08;
    default:       return nullptr;
    }
}

// device effect byte <-> rockcat_effect. 1 to 4 are the numbers every Swarm device uses and the effect list in utility.dll has them,
// the module itself stores 9 for AIMO. anything else is read as is and not offered
int effect_from_device(uint8_t v) { return v; }

struct vulcan_profile final : rockcat_profile {
    uint8_t data[TOTAL] = {};
    bool dirty[PARTS] = {};

    using rockcat_profile::rockcat_profile;

    const rockcat_caps &caps() const { return desc->caps; }
    const model &board() const { return model_of(desc->pid); }
    bool mono() const { return board().mono; }
    rockcat_profile *clone() const override { return new vulcan_profile(*this); }
    uint8_t *at(int p) { return data + offset_of(p); }
    const uint8_t *at(int p) const { return data + offset_of(p); }
    size_t size_of(int p) const { return size(board(), p); }
    size_t total() const
    {
        size_t n = 0;
        for (int p = 0; p < PARTS; ++p)
            n += size_of(p);
        return n;
    }
    size_t length(int p) const { return p == P_EASY ? easy_length(at(p)) : size_of(p); }
    // the long 0b has its size in two bytes, so its profile sits one further
    size_t profile_byte(int p) const { return p == P_EASY && easy_length(at(p)) != EASY_SHORT ? 3 : 2; }
    size_t where(const spot &s) const { return s.part == P_EASY ? easy_head(at(P_EASY)) + s.at : s.at; }

    int read(rockcat_device *dev) override
    {
        for (int p = 0; p < PARTS; ++p) {
            dirty[p] = false;
            if (!size_of(p))
                continue;
            int r = select_data(dev, static_cast<uint8_t>(index), PART[p].request);
            if (r != ROCKCAT_OK)
                return r;
            uint8_t *b = at(p);
            std::memset(b, 0, PART[p].size);
            b[0] = PART[p].id;
            r = get_raw(dev, b, size_of(p));
            if (r != ROCKCAT_OK)
                return r;
            size_t n = length(p);
            if (n == 0 || b[1] != (n & 0xff) || (board().profiles > 1 && b[profile_byte(p)] != index))
                return ROCKCAT_ERR_PROTOCOL;
            if (!checksum_ok(b, n)) {
                // the Horde AIMO makes its factory M keys itself and forgets to start its sum at 0 for every profile, so out of the box
                // 2 to 5 never add up (and the select says 4 on top). the keys in there are fine
                if (p != P_MKEYS)
                    return ROCKCAT_ERR_CHECKSUM;
                put_checksum(b, n);
            }
        }
        return ROCKCAT_OK;
    }

    int read_light(rockcat_device *dev) override { return read(dev); }

    int write(rockcat_device *dev) override
    {
        for (int p = 0; p < PARTS; ++p) {
            if (!dirty[p] || !size_of(p))
                continue;
            uint8_t *b = at(p);
            put_checksum(b, length(p));
            int r = set_raw(dev, b, length(p), true);
            if (r != ROCKCAT_OK)
                return r;
            dirty[p] = false;
        }
        return ROCKCAT_OK;
    }

    // one stored setup and nothing else, so there is only "profile" 0. except on the Horde AIMO
    int set_index(int i) override
    {
        if (i < 0 || i >= board().profiles)
            return ROCKCAT_ERR_ARGUMENT;
        index = i;
        for (int p = 0; p < PARTS; ++p) {
            dirty[p] = true;
            if (board().profiles > 1 && size_of(p))
                at(p)[profile_byte(p)] = static_cast<uint8_t>(i);
        }
        return ROCKCAT_OK;
    }

    // the parts back to back, each as long as it is on this board (on the 100 / 120 AIMO that is the room we keep, so a backup
    // from before the TKL came along still fits)
    void export_payload(std::vector<uint8_t> &out) const override
    {
        for (int p = 0; p < PARTS; ++p)
            out.insert(out.end(), at(p), at(p) + size_of(p));
    }

    int import_payload(const uint8_t *buf, size_t len) override
    {
        if (len != total())
            return ROCKCAT_ERR_ARGUMENT;
        size_t o = 0;
        for (int p = 0; p < PARTS; o += size_of(p), ++p)
            if (size_of(p) && (buf[o] != PART[p].id || (p == P_EASY && easy_length(buf + o) == 0)))
                return ROCKCAT_ERR_ARGUMENT;
        o = 0;
        for (int p = 0; p < PARTS; o += size_of(p), ++p)
            std::memcpy(at(p), buf + o, size_of(p));
        return set_index(index);
    }

    int get_int(rockcat_setting which, int *value) const override
    {
        if (!value)
            return ROCKCAT_ERR_ARGUMENT;
        const uint8_t *l = at(P_LIGHT);
        if (!board().light_known)
            return ROCKCAT_ERR_UNSUPPORTED;
        if (mono())
            return get_int_80(l, which, value);
        if (board().zones)
            return get_int_horde(l, which, value);
        switch (which) {
        case ROCKCAT_SET_EFFECT:       *value = effect_from_device(l[L_EFFECT]); break;
        case ROCKCAT_SET_EFFECT_SPEED: *value = l[L_SPEED]; break;
        case ROCKCAT_SET_BRIGHTNESS:   *value = BRIGHTNESS[l[L_BRIGHTNESS] < 70 ? l[L_BRIGHTNESS] : 69]; break;
        case ROCKCAT_SET_COLOR_THEME:  *value = l[L_THEME] & 0x7f; break;
        default:                       return ROCKCAT_ERR_UNSUPPORTED;
        }
        return ROCKCAT_OK;
    }

    static int get_int_horde(const uint8_t *l, rockcat_setting which, int *value)
    {
        switch (which) {
        case ROCKCAT_SET_EFFECT:          *value = effect_from_device(l[L_EFFECT]); break;
        case ROCKCAT_SET_EFFECT_SPEED:    *value = l[L_SPEED]; break;
        case ROCKCAT_SET_BRIGHTNESS:      *value = (std::min<int>(l[LH_BRIGHTNESS], BRIGHTNESS_STEPS_H) * 255 + BRIGHTNESS_STEPS_H / 2) / BRIGHTNESS_STEPS_H; break;
        case ROCKCAT_SET_IDLE_BRIGHTNESS: *value = std::min<int>(l[LH_DIM], DIM_STEPS_H) * 255 / DIM_STEPS_H; break;
        case ROCKCAT_SET_IDLE_MINUTES:    *value = l[LH_MINUTES]; break;
        default:                          return ROCKCAT_ERR_UNSUPPORTED;
        }
        return ROCKCAT_OK;
    }

    // everything but effect and speed, which go the way of the other AIMO boards. the theme is not offered: Swarm painted the strips
    // with it, the keyboard itself only keeps the number
    int set_int_horde(uint8_t *l, rockcat_setting which, int value)
    {
        const bool level = which == ROCKCAT_SET_BRIGHTNESS || which == ROCKCAT_SET_IDLE_BRIGHTNESS;
        if (!level && which != ROCKCAT_SET_IDLE_MINUTES)
            return ROCKCAT_ERR_UNSUPPORTED;
        if (value < (level ? 0 : 1) || value > 255)
            return ROCKCAT_ERR_ARGUMENT;
        if (which == ROCKCAT_SET_BRIGHTNESS)
            l[LH_BRIGHTNESS] = static_cast<uint8_t>((value * BRIGHTNESS_STEPS_H + 127) / 255);
        else if (which == ROCKCAT_SET_IDLE_BRIGHTNESS)
            l[LH_DIM] = static_cast<uint8_t>((value * DIM_STEPS_H + 127) / 255);
        else
            l[LH_MINUTES] = static_cast<uint8_t>(value);
        dirty[P_LIGHT] = true;
        return ROCKCAT_OK;
    }

    static int get_int_80(const uint8_t *l, rockcat_setting which, int *value)
    {
        switch (which) {
        case ROCKCAT_SET_EFFECT:
            *value = ROCKCAT_EFFECT_BREATHING; // what the firmware makes of a byte it doesnt know
            for (const auto &e : EFFECTS_80)
                if (e[1] == l[L_EFFECT])
                    *value = e[0];
            break;
        case ROCKCAT_SET_EFFECT_SPEED: *value = l[L_SPEED]; break;
        case ROCKCAT_SET_BRIGHTNESS:   *value = BRIGHTNESS_80[l[L80_BRIGHTNESS] < 10 ? l[L80_BRIGHTNESS] : 9]; break;
        default:                       return ROCKCAT_ERR_UNSUPPORTED;
        }
        return ROCKCAT_OK;
    }

    int set_int_80(uint8_t *l, rockcat_setting which, int value)
    {
        switch (which) {
        case ROCKCAT_SET_EFFECT: {
            int byte = -1;
            for (const auto &e : EFFECTS_80)
                if (e[0] == value)
                    byte = e[1];
            if (byte < 0)
                return ROCKCAT_ERR_ARGUMENT;
            l[L_EFFECT] = static_cast<uint8_t>(byte);
            break;
        }
        case ROCKCAT_SET_EFFECT_SPEED:
            // the firmware takes 0 to 11 (bigger is faster), the AIMO one drops 0, so we stay with 1 to 11 on both
            if (value < caps().effect_speed_min || value > caps().effect_speed_max)
                return ROCKCAT_ERR_ARGUMENT;
            l[L_SPEED] = static_cast<uint8_t>(value);
            break;
        case ROCKCAT_SET_BRIGHTNESS: {
            if (value < 0 || value > 255)
                return ROCKCAT_ERR_ARGUMENT;
            int best = 0;
            for (int i = 1; i < 10; ++i)
                if (std::abs(BRIGHTNESS_80[i] - value) < std::abs(BRIGHTNESS_80[best] - value))
                    best = i;
            l[L80_BRIGHTNESS] = static_cast<uint8_t>(best);
            break;
        }
        default:
            return ROCKCAT_ERR_UNSUPPORTED;
        }
        dirty[P_LIGHT] = true;
        return ROCKCAT_OK;
    }

    int set_int(rockcat_setting which, int value) override
    {
        uint8_t *l = at(P_LIGHT);
        if (!board().light_known)
            return ROCKCAT_ERR_UNSUPPORTED;
        if (mono())
            return set_int_80(l, which, value);
        if (board().zones && which != ROCKCAT_SET_EFFECT && which != ROCKCAT_SET_EFFECT_SPEED)
            return set_int_horde(l, which, value);
        switch (which) {
        case ROCKCAT_SET_EFFECT:
            // one the pc draws: no number for it here, rockcat_profile_select_effect stores the carrier
            if (value >= 0 && value < 32 && ((caps().software_effects >> value) & 1))
                return ROCKCAT_ERR_UNSUPPORTED;
            // (the carrier goes in too, on the TKL its not an effect anybody gets to pick)
            if (value < 0 || value > 31 || (!(caps().effects & (1u << value)) && value != caps().carrier_effect))
                return ROCKCAT_ERR_ARGUMENT;
            l[L_EFFECT] = static_cast<uint8_t>(value);
            break;
        case ROCKCAT_SET_EFFECT_SPEED:
            // the firmware throws the whole report away for anything outside 1 to 11
            if (value < caps().effect_speed_min || value > caps().effect_speed_max)
                return ROCKCAT_ERR_ARGUMENT;
            l[L_SPEED] = static_cast<uint8_t>(value);
            break;
        case ROCKCAT_SET_BRIGHTNESS: {
            if (value < 0 || value > 255)
                return ROCKCAT_ERR_ARGUMENT;
            // and for a brightness byte of 0 too, so the darkest we can ask for is step 1 (which Swarm maps to 0 anyway)
            int best = 1;
            for (int i = 1; i < 70; ++i)
                if (std::abs(BRIGHTNESS[i] - value) < std::abs(BRIGHTNESS[best] - value))
                    best = i;
            l[L_BRIGHTNESS] = static_cast<uint8_t>(best);
            break;
        }
        case ROCKCAT_SET_COLOR_THEME:
            if (value < 0 || value >= ROCKCAT_AIMO_THEMES)
                return ROCKCAT_ERR_ARGUMENT;
            l[L_THEME] = static_cast<uint8_t>((l[L_THEME] & 0x80) | value);
            break;
        default:
            return ROCKCAT_ERR_UNSUPPORTED;
        }
        dirty[P_LIGHT] = true;
        return ROCKCAT_OK;
    }

    // colours sit in blocks of 12 leds: 12 red, 12 green, 12 blue, next block
    static size_t colour_at(int slot) { return L_COLOURS + 36 * static_cast<size_t>(slot / 12) + static_cast<size_t>(slot % 12); }

    // Vulcan 80: led number = key number, a brightness byte per key. shown as the boards blue with that alpha
    int light_80_at(int led) const
    {
        const model &m = board();
        return led > 0 && led < m.inputs && m.slot[led] >= 0 ? static_cast<int>(L80_KEYS) + m.slot[led] : -1;
    }

    int get_led(int led, rockcat_color *c, int *enabled) const override
    {
        if (mono()) {
            int at80 = light_80_at(led);
            if (at80 < 0)
                return ROCKCAT_ERR_ARGUMENT;
            uint8_t v = at(P_LIGHT)[at80];
            if (c)
                *c = rockcat_color{v, ONE_COLOUR_ON.r, ONE_COLOUR_ON.g, ONE_COLOUR_ON.b};
            if (enabled)
                *enabled = v != 0;
            return ROCKCAT_OK;
        }
        const model &m = board();
        if (m.zones) {
            if (led < 0 || led >= m.zones)
                return ROCKCAT_ERR_ARGUMENT;
            // what the strip shows, so the palette colour where the keyboard takes that one
            const uint8_t *z = at(P_LIGHT) + LH_ZONES + 5 * led;
            const uint32_t v = z[0] < ZONE_OWN_COLOUR ? PALETTE_H[z[0]] : static_cast<uint32_t>(z[1] << 16 | z[2] << 8 | z[3]);
            if (c)
                *c = rockcat_color{255, static_cast<uint8_t>(v >> 16), static_cast<uint8_t>(v >> 8), static_cast<uint8_t>(v)};
            if (enabled)
                *enabled = v != 0;
            return ROCKCAT_OK;
        }
        if (led < 0 || led >= m.leds || m.led[led] < 0)
            return ROCKCAT_ERR_ARGUMENT;
        const uint8_t *p = at(P_LIGHT) + colour_at(m.led[led]);
        if (c)
            *c = rockcat_color{255, p[0], p[12], p[24]};
        if (enabled)
            *enabled = 1;
        return ROCKCAT_OK;
    }

    int set_led(int led, rockcat_color c, int enabled) override
    {
        if (mono()) {
            // the colour cant be had, how bright it is can: the brightest channel times alpha
            int at80 = light_80_at(led);
            if (at80 < 0)
                return ROCKCAT_ERR_ARGUMENT;
            int level = enabled ? std::max({c.r, c.g, c.b}) * c.a / 255 : 0;
            at(P_LIGHT)[at80] = static_cast<uint8_t>(level);
            dirty[P_LIGHT] = true;
            return ROCKCAT_OK;
        }
        const model &m = board();
        if (led < 0 || led >= (m.zones ? m.zones : m.leds) || (!m.zones && m.led[led] < 0))
            return ROCKCAT_ERR_ARGUMENT;
        // there is no "this key is off", a dark key is black. alpha goes into the colour, the brightness is for the whole board
        int a = enabled ? c.a : 0;
        if (m.zones) {
            uint8_t *z = at(P_LIGHT) + LH_ZONES + 5 * led;
            z[0] = ZONE_OWN_COLOUR;
            z[1] = static_cast<uint8_t>((c.r * a + 127) / 255);
            z[2] = static_cast<uint8_t>((c.g * a + 127) / 255);
            z[3] = static_cast<uint8_t>((c.b * a + 127) / 255);
            z[4] = 0xff;
            dirty[P_LIGHT] = true;
            return ROCKCAT_OK;
        }
        uint8_t *p = at(P_LIGHT) + colour_at(m.led[led]);
        p[0] = static_cast<uint8_t>((c.r * a + 127) / 255);
        p[12] = static_cast<uint8_t>((c.g * a + 127) / 255);
        p[24] = static_cast<uint8_t>((c.b * a + 127) / 255);
        dirty[P_LIGHT] = true;
        return ROCKCAT_OK;
    }

    int get_input(int layer, int input, rockcat_assignment *a) const override
    {
        if (!a || layer < 0 || layer >= caps().layer_count || !is_key(board(), input))
            return ROCKCAT_ERR_ARGUMENT;
        spot s = find(board(), layer, input);
        if (s.part < 0)
            return ROCKCAT_ERR_UNSUPPORTED;
        const uint8_t *p = at(s.part) + where(s);
        *a = s.wide ? rockcat_assignment{p[0], p[1], p[2]} : rockcat_assignment{p[0], 0, 0};
        return ROCKCAT_OK;
    }

    int set_input(int layer, int input, const rockcat_assignment *a) override
    {
        if (!a || layer < 0 || layer >= caps().layer_count || !is_key(board(), input))
            return ROCKCAT_ERR_ARGUMENT;
        spot s = find(board(), layer, input);
        if (s.part < 0)
            return ROCKCAT_ERR_UNSUPPORTED;
        if (!s.wide && (a->param1 || a->param2))
            return ROCKCAT_ERR_ARGUMENT;
        uint8_t *p = at(s.part) + where(s);
        p[0] = a->type;
        if (s.wide) {
            p[1] = a->param1;
            p[2] = a->param2;
        }
        dirty[s.part] = true;
        return ROCKCAT_OK;
    }

    int input_room(int layer, int input) const override
    {
        if (layer < 0 || layer >= caps().layer_count || !is_key(board(), input))
            return ROCKCAT_ERR_ARGUMENT;
        spot s = find(board(), layer, input);
        if (s.part < 0)
            return 0;
        return s.wide ? ROCKCAT_ROOM_KEY | ROCKCAT_ROOM_PARAMS : ROCKCAT_ROOM_KEY;
    }

    int factory_input(int layer, int input, rockcat_assignment *a) const override
    {
        if (!a || layer < 0 || layer >= caps().layer_count || !is_key(board(), input))
            return ROCKCAT_ERR_ARGUMENT;
        spot s = find(board(), layer, input);
        const uint8_t *t = s.part >= 0 ? factory(board(), s.part) : nullptr;
        if (!t)
            return ROCKCAT_ERR_UNSUPPORTED;
        const uint8_t *p = t + (s.part == P_EASY ? 3 : 0) + s.at;
        *a = s.wide ? rockcat_assignment{p[0], p[1], p[2]} : rockcat_assignment{p[0], 0, 0};
        return ROCKCAT_OK;
    }

    int reset_inputs() override
    {
        // everything after the three byte header, the profile byte stays whatever the keyboard said
        for (int p : {P_KEYS, P_FKEYS, P_CAPSFN, P_MKEYS}) {
            if (!size_of(p))
                continue;
            std::memcpy(at(p) + 3, factory(board(), p) + 3, size_of(p) - 5);
            dirty[p] = true;
        }
        // the factory table has the 20 keys, a long 0b gets those and empty entries after them
        size_t n = length(P_EASY), head = easy_head(at(P_EASY));
        std::memset(at(P_EASY) + head, 0, n - head - 2);
        std::memcpy(at(P_EASY) + head, board().factory_0b + 3, 3 * EASY_KEYS);
        dirty[P_EASY] = true;
        return ROCKCAT_OK;
    }
};

rockcat_profile *new_profile(const device_desc *desc, int index)
{
    return new vulcan_profile(desc, index);
}

// the Horde AIMO has an info report: [0f 08 version ...], 128 = 1.28
int horde_firmware(rockcat_device *dev, char *buf, size_t len)
{
    uint8_t info[8] = {0x0f};
    int r = get_raw(dev, info, sizeof info);
    if (r != ROCKCAT_OK)
        return r;
    std::snprintf(buf, len, "%d.%02d", info[2] / 100, info[2] % 100);
    return ROCKCAT_OK;
}

// the others have the same report (a real 120 said [0f 08 83 ...], 1.31, with bcdDevice at 1.00). nobody asked a Vulcan 80 or a plain
// Horde yet, those fall back to bcdDevice if they dont know it
int firmware(rockcat_device *dev, char *buf, size_t len) { return info_firmware(dev, 0x0f, 8, buf, len); }

// report 05 is [05 04 active count] like on the mice, but the keyboard has one setup only and the number is just a label Swarm used
// to pick which of its pc side profiles to send. so: always profile 0 of 1, after making sure the keyboard answers at all.
// on the Horde AIMO it is the real thing, the keyboard switches when its written
int get_active(rockcat_device *dev, uint8_t *profile, uint8_t *count)
{
    const model &m = model_of(dev->desc->pid);
    uint8_t rep[4] = {0x05};
    int r = get_raw(dev, rep, sizeof rep);
    if (r != ROCKCAT_OK)
        return r;
    if (profile)
        *profile = m.profiles > 1 ? rep[2] : 0;
    if (count)
        *count = static_cast<uint8_t>(m.profiles);
    return ROCKCAT_OK;
}

int set_active(rockcat_device *dev, uint8_t profile)
{
    const model &m = model_of(dev->desc->pid);
    if (profile >= m.profiles)
        return ROCKCAT_ERR_ARGUMENT;
    if (m.profiles == 1)
        return ROCKCAT_OK;
    uint8_t rep[4] = {0x05};
    int r = get_raw(dev, rep, sizeof rep);
    if (r != ROCKCAT_OK)
        return r;
    rep[1] = 0x04;
    rep[2] = profile;
    // the last byte is how many profiles Swarm had in use. the firmware keeps it and as far as i can read it doesnt care
    rep[3] = std::max<uint8_t>(rep[3], static_cast<uint8_t>(profile + 1));
    return set_raw(dev, rep, sizeof rep, true);
}

// lights from the pc: a frame of 436 bytes, [a1 01 01 b4] + the colours laid out like in 0d, goes out as 7 output reports of 64
// bytes (no report id) on interface 3, 1 ms apart. no 13 needed before it. writing 05 back (what it already holds) brings the
// stored lights back. seen on a real Vulcan 120 AIMO, see the doc. the size is big endian, the firmware of the 120 (1.36) and of the
// TKL (1.16) compare all four header bytes and drop the frame if one is off
// the TKL does it the same way but ignores frames as long as fully lit or colour wave is stored (its firmware at 0x3930), so its
// carrier is another one, see park_effect. [15 00 01] in front and [15 00 00] at the end is what OpenRGB sends, it works there
constexpr int STREAM_INTERFACE = 3, STREAM_PACKET = 64, STREAM_PACKETS = 7;
// back to back (71 frames a second) the lower rows came out garbled, 42 a second flickered at first, 23 was clean. the engine
// sends one every 33 ms, this keeps anybody else from going faster than 40 a second
constexpr int STREAM_GAP_MS = 25;

bool streams(const rockcat_device *dev)
{
    return dev && dev->desc && (dev->desc->caps.features & ROCKCAT_HAS_DIRECT_LIGHT);
}

bool is_tkl(const rockcat_device *dev) { return dev->desc->pid == 0x2fee || dev->desc->pid == 0x5023; }

int tkl_host(rockcat_device *dev, bool host)
{
    const uint8_t rep[3] = {0x15, 0x00, static_cast<uint8_t>(host ? 1 : 0)};
    const int r = set_raw(dev, rep, sizeof rep, false);
    return r == ROCKCAT_OK ? wait_ready_after(dev, 10) : r;
}

long long now_ms()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// the stream node. a pretend keyboard (no /dev path) takes the frames on its one door
transport *stream_of(rockcat_device *dev)
{
    if (std::strncmp(dev->info.path, "/dev/", 5) != 0)
        return dev->io.get();
    if (!dev->side) {
        const std::string path = hid_sibling(dev->info.path, STREAM_INTERFACE);
        if (!path.empty())
            dev->side = transport_open_hid(path);
    }
    return dev->side.get();
}

// the Horde AIMO does it the way of the Skeltr: [13 08 mode] says who owns the strips (1 = us), [18 18 00 00] + rgb x 6 + 00 00 is a frame, no
// checksum. lives in ram only, without the 13 first it says no to the 18
int strips_control(rockcat_device *dev, bool host, bool wait)
{
    const uint8_t rep[8] = {0x13, 0x08, static_cast<uint8_t>(host ? 1 : 0)};
    const int r = set_raw(dev, rep, sizeof rep, wait);
    return r != ROCKCAT_OK || wait ? r : wait_ready_after(dev, 10);
}

int strips_begin(rockcat_device *dev) { return strips_control(dev, true, true); }
int strips_end(rockcat_device *dev) { return strips_control(dev, false, true); }
int strips_switch(rockcat_device *dev, bool host) { return strips_control(dev, host, false); }
int strips_active(rockcat_device *) { return 1; }

int strips_frame(rockcat_device *dev, const rockcat_color *colors, int count)
{
    if (!colors || count != HORDE_ZONES)
        return ROCKCAT_ERR_ARGUMENT;
    uint8_t rep[24] = {0x18, sizeof rep};
    for (int z = 0; z < HORDE_ZONES; ++z) {
        const rockcat_color &c = colors[z];
        rep[4 + 3 * z] = static_cast<uint8_t>((c.r * c.a + 127) / 255);
        rep[5 + 3 * z] = static_cast<uint8_t>((c.g * c.a + 127) / 255);
        rep[6 + 3 * z] = static_cast<uint8_t>((c.b * c.a + 127) / 255);
    }
    // asked after 10 ms a real one has always taken it already
    const int r = set_raw(dev, rep, sizeof rep, false);
    return r != ROCKCAT_OK ? r : wait_ready_after(dev, 10);
}

int direct_begin(rockcat_device *dev)
{
    if (!streams(dev))
        return ROCKCAT_ERR_UNSUPPORTED;
    if (!stream_of(dev))
        return ROCKCAT_ERR_IO;
    if (!is_tkl(dev))
        return ROCKCAT_OK;
    const int r = park_effect(dev, true);
    return r == ROCKCAT_OK ? tkl_host(dev, true) : r;
}

int direct_frame(rockcat_device *dev, const rockcat_color *colors, int count)
{
    if (!streams(dev))
        return ROCKCAT_ERR_UNSUPPORTED;
    const model &m = model_of(dev->desc->pid);
    if (!colors || count != m.leds)
        return ROCKCAT_ERR_ARGUMENT;
    transport *out = stream_of(dev);
    if (!out)
        return ROCKCAT_ERR_IO;
    uint8_t frame[STREAM_PACKET * STREAM_PACKETS] = {0xa1, 0x01, 0x01, 0xb4};
    for (int led = 0; led < count; ++led) {
        if (m.led[led] < 0)
            continue;
        const rockcat_color &c = colors[led];
        // the same blocks as in 0d (12 red, 12 green, 12 blue), behind a 4 byte header instead of 9
        uint8_t *p = frame + 4 + 36 * (m.led[led] / 12) + m.led[led] % 12;
        p[0] = static_cast<uint8_t>((c.r * c.a + 127) / 255);
        p[12] = static_cast<uint8_t>((c.g * c.a + 127) / 255);
        p[24] = static_cast<uint8_t>((c.b * c.a + 127) / 255);
    }
    const long long wait = dev->side_last_ms + STREAM_GAP_MS - now_ms();
    if (wait > 0)
        dev->io->sleep_ms(static_cast<int>(wait));
    for (int i = 0; i < STREAM_PACKETS; ++i) {
        uint8_t packet[1 + STREAM_PACKET] = {0}; // report number 0, the device has no ids on that interface
        std::memcpy(packet + 1, frame + i * STREAM_PACKET, STREAM_PACKET);
        int r = out->write(packet, sizeof packet);
        if (r != ROCKCAT_OK)
            return r;
        if (i + 1 < STREAM_PACKETS)
            dev->io->sleep_ms(1);
    }
    dev->side_last_ms = now_ms();
    return ROCKCAT_OK;
}

// 05 written back as it is makes the firmware load its stored lights again
int direct_end(rockcat_device *dev)
{
    if (!streams(dev))
        return ROCKCAT_ERR_UNSUPPORTED;
    if (is_tkl(dev)) {
        int r = tkl_host(dev, false);
        if (r == ROCKCAT_OK)
            r = park_effect(dev, false);
        if (r != ROCKCAT_OK)
            return r;
    }
    uint8_t rep[4] = {0x05};
    int r = get_raw(dev, rep, sizeof rep);
    if (r != ROCKCAT_OK)
        return r;
    return set_raw(dev, rep, sizeof rep, true);
}

int direct_switch(rockcat_device *dev, bool host)
{
    return host ? direct_begin(dev) : direct_end(dev);
}

// the keyboard keeps showing the last frame until it is told otherwise
int direct_active(rockcat_device *dev)
{
    return streams(dev) ? 1 : 0;
}

// the keyboard talks on report 03 like the Ryos. a key: [03 00 fb slot+16 01] down, [.. 00] up, where slot is its place in 06
// (seen on a real Vulcan 120 AIMO: Esc 11, A 1c). turned back into the key number through the slot table of the 100 / 120 AIMO,
// the only ones whose events anybody reads (the engine, and only on boards it can draw on). the rest goes the Ryos way
bool decode_event(const uint8_t *in, int n, rockcat_event *ev)
{
    if (n >= 5 && in[0] == 0x03 && in[2] == 0xfb) {
        static const struct table {
            int16_t key[256];
            table()
            {
                std::fill(key, key + 256, -1);
                for (int k = 0; k < INPUTS; ++k)
                    if (KEY_SLOT[k] >= 0 && KEY_SLOT[k] < 256)
                        key[KEY_SLOT[k]] = static_cast<int16_t>(k);
            }
        } T;
        const int slot = in[3] - 16;
        if (slot < 0 || T.key[slot] < 0)
            return false;
        *ev = rockcat_event{ROCKCAT_EVENT_KEY, T.key[slot], in[4] == 1};
        return true;
    }
    return RYOS_FAMILY.decode_event(in, n, ev);
}

const char *input_label(int) { return "?"; }
const char *led_label(int) { return "?"; } // a light is a key here and has its name
const char *strips_label(int led)
{
    static const char *const strips[HORDE_ZONES] = {"Strip 1", "Strip 2", "Strip 3", "Strip 4", "Strip 5", "Strip 6"};
    return led >= 0 && led < HORDE_ZONES ? strips[led] : "?";
}

const char *layer_label(int layer)
{
    return layer == 0 ? "Normal" : layer == 1 ? "Easy-Shift[+]" : layer == 2 ? "Fn" : "?";
}

// the key and function codes are the ones of the Ryos (Swarms defaults for this board use the same: f1 Fn, ff Easy-Shift,
// cc..cf media, b3..b6 on Fn + F1..F4), so the names come from there
const char *type_label(uint8_t t) { return RYOS_FAMILY.type_label(t); }
bool type_is_function(uint8_t t) { return RYOS_FAMILY.type_is_function(t); }

const family_ops VULCAN_FAMILY = {firmware,     get_active,   set_active,    new_profile, direct_begin, direct_frame, direct_end,
                                  direct_switch, direct_active, decode_event, input_label, led_label,    layer_label,  type_label,
                                  type_is_function};
// the same keys, another light
const family_ops HORDE_AIMO_FAMILY = {horde_firmware, get_active,    set_active,   new_profile, strips_begin, strips_frame, strips_end,
                                      strips_switch,  strips_active, decode_event, input_label, strips_label, layer_label,  type_label,
                                      type_is_function};

constexpr uint32_t bit(int n) { return 1u << n; }

// 1 profile (see get_active), keys numbered like Swarm, 112 led numbers of which 111 are real keys, three layers like the Ryos.
// effects: the four whose numbers every Swarm device shares and the colour wave (10, in the firmware and in OpenRGB). speed 1 to 11 is what the firmware lets through.
// the 100 / 120 AIMO take frames from the pc, so they get what the engine draws, with fully lit stored meanwhile. key presses
// come in on 03 (decode_event), so ripple and heatmap work too
constexpr uint32_t VULCAN_ENGINE_EFFECTS = bit(ROCKCAT_EFFECT_WAVE) | bit(ROCKCAT_EFFECT_RIPPLE) | bit(ROCKCAT_EFFECT_HEATMAP) |
                                           bit(ROCKCAT_EFFECT_EQUALIZER) | bit(ROCKCAT_EFFECT_FIRE) | bit(ROCKCAT_EFFECT_DRIP) | KB_MORE_EFFECTS;
#define VULCAN_CAPS(tested, firmware)                                                                                                \
    {ROCKCAT_KIND_KEYBOARD, "vulcan", tested, firmware, ROCKCAT_HAS_EASYSHIFT | ROCKCAT_HAS_RGB | ROCKCAT_HAS_DIRECT_LIGHT, 1, INPUTS, \
     3, LEDS, 0, 0, 0, 0, {0},                                                                                                       \
     bit(ROCKCAT_EFFECT_FULLY_LIT) | bit(ROCKCAT_EFFECT_BLINKING) | bit(ROCKCAT_EFFECT_BREATHING) | bit(ROCKCAT_EFFECT_HEARTBEAT) |  \
         bit(ROCKCAT_EFFECT_COLORWAVE) | VULCAN_ENGINE_EFFECTS,                                                                      \
     VULCAN_ENGINE_EFFECTS, 1, 11, ROCKCAT_EFFECT_FULLY_LIT}

// the Vulcan 80: one colour, so no HAS_RGB (the gui and engine treat it like the blue Ryos boards). its own five effects, none drawn
// by the pc. 116 key numbers, led number = key number
#define VULCAN_80_CAPS                                                                                                              \
    {ROCKCAT_KIND_KEYBOARD, "vulcan", ROCKCAT_TESTED_NO, "", ROCKCAT_HAS_EASYSHIFT, 1, INPUTS_80, 3, INPUTS_80, 0, 0, 0, 0, {0},     \
     bit(ROCKCAT_EFFECT_OFF) | bit(ROCKCAT_EFFECT_FULLY_LIT) | bit(ROCKCAT_EFFECT_BREATHING) | bit(ROCKCAT_EFFECT_HEARTBEAT) |        \
         bit(ROCKCAT_EFFECT_FADE),                                                                                                   \
     0, 1, 11, -1}

// the TKL: the AIMO caps with its own key numbers (1 to 123, led number = key number). nobody has looked at its key events, so
// nothing from the engine that starts at a key. the carrier is 11, what OpenRGB stores while it draws (see direct_begin)
constexpr uint32_t TKL_ENGINE_EFFECTS = bit(ROCKCAT_EFFECT_WAVE) | bit(ROCKCAT_EFFECT_EQUALIZER) | bit(ROCKCAT_EFFECT_FIRE) | KB_MORE_EFFECTS;
#define VULCAN_TKL_CAPS                                                                                                             \
    {ROCKCAT_KIND_KEYBOARD, "vulcan", ROCKCAT_TESTED_NO, "", ROCKCAT_HAS_EASYSHIFT | ROCKCAT_HAS_RGB | ROCKCAT_HAS_DIRECT_LIGHT, 1, \
     INPUTS_TKL, 3, INPUTS_TKL, 0, 0, 0, 0, {0},                                                                                    \
     bit(ROCKCAT_EFFECT_FULLY_LIT) | bit(ROCKCAT_EFFECT_BLINKING) | bit(ROCKCAT_EFFECT_BREATHING) | bit(ROCKCAT_EFFECT_HEARTBEAT) |  \
         bit(ROCKCAT_EFFECT_COLORWAVE) | TKL_ENGINE_EFFECTS,                                                                         \
     TKL_ENGINE_EFFECTS, 1, 11, ROCKCAT_EFFECT_FADE}

// the plain Horde: keys on three layers (the M keys on two), the light is kept but not offered (nobody has one to look at)
#define HORDE_CAPS                                                                                                                   \
    {ROCKCAT_KIND_KEYBOARD, "vulcan", ROCKCAT_TESTED_NO, "", ROCKCAT_HAS_EASYSHIFT, 1, INPUTS_HORDE, 3, 0, 0, 0, 0, 0, {0}, 0, 0, 0, 0, -1}

// the Horde AIMO: five profiles, six strips. its own effects are the ones the renderer (firmware 1.28 at 0x26c8) has: 7 runs from the
// middle to the sides and back, 8 is a band going to and fro, 10 the rainbow. 6 and 0x0b exist too, they drift through colours of their
// own like AIMO does and are nothing like a snake or a fade, so nobody gets to pick them here. there is no "off", thats brightness 0.
// the engine: what six lights in a row can show without knowing about key presses, the keyboard doesnt report those
constexpr uint32_t HORDE_ENGINE_EFFECTS = bit(ROCKCAT_EFFECT_WAVE) | bit(ROCKCAT_EFFECT_EQUALIZER) | bit(ROCKCAT_EFFECT_FIRE) |
                                          bit(ROCKCAT_EFFECT_COLOR_FLOW) | bit(ROCKCAT_EFFECT_LUA);
#define HORDE_AIMO_CAPS                                                                                                               \
    {ROCKCAT_KIND_KEYBOARD, "vulcan", ROCKCAT_TESTED_HARDWARE, "1.28", ROCKCAT_HAS_EASYSHIFT | ROCKCAT_HAS_RGB | ROCKCAT_HAS_DIRECT_LIGHT, 5, \
     INPUTS_HORDE, 3, HORDE_ZONES, 0, 0, 0, 0, {0},                                                                                  \
     bit(ROCKCAT_EFFECT_FULLY_LIT) | bit(ROCKCAT_EFFECT_BLINKING) | bit(ROCKCAT_EFFECT_BREATHING) | bit(ROCKCAT_EFFECT_HEARTBEAT) |  \
         bit(ROCKCAT_EFFECT_BREATHING_2) | bit(ROCKCAT_EFFECT_HEARTBEAT_2) | bit(ROCKCAT_EFFECT_AIMO) | bit(ROCKCAT_EFFECT_COLORWAVE) | \
         HORDE_ENGINE_EFFECTS,                                                                                                       \
     HORDE_ENGINE_EFFECTS, 1, 11, ROCKCAT_EFFECT_FULLY_LIT}

const device_desc DEVICES[] = {
    // both dim frames from the pc by their own brightness (seen on the 120: turning the wheel in FX mode dimmed a running wave)
    {0x307a, "ROCCAT Vulcan 100 AIMO", &VULCAN_FAMILY, nullptr, 0x0d, VULCAN_CAPS(ROCKCAT_TESTED_NO, ""), &VULCAN_AIMO_KEYBOARD, 150, -1, true},
    // a real one here since 2026-12-01: reads, the light report and the light stream, see the doc
    {0x3098, "ROCCAT Vulcan 120 AIMO", &VULCAN_FAMILY, nullptr, 0x0d, VULCAN_CAPS(ROCKCAT_TESTED_HARDWARE, "1.31"), &VULCAN_AIMO_KEYBOARD, 150,
     -1, true},
    {0x305c, "ROCCAT Vulcan 80", &VULCAN_FAMILY, nullptr, 0x0d, VULCAN_80_CAPS, &VULCAN_80_KEYBOARD},
    {0x300c, "ROCCAT Horde", &VULCAN_FAMILY, nullptr, 0x0d, HORDE_CAPS, &HORDE_KEYBOARD},
    // a real one here since 2026-12-14. dims frames by its brightness like the Vulcans (except with AIMO stored, the carrier is not AIMO)
    {0x303e, "ROCCAT Horde AIMO", &HORDE_AIMO_FAMILY, nullptr, 0x0d, HORDE_AIMO_CAPS, &HORDE_AIMO_KEYBOARD, 150, -1, true, false, true},
    // with 11 stored its firmware dims frames by the brightness step like the others
    {0x2fee, "ROCCAT Vulcan TKL AIMO", &VULCAN_FAMILY, nullptr, 0x0d, VULCAN_TKL_CAPS, &VULCAN_TKL_KEYBOARD, 150, -1, true, false, true},
    // the same board with another name on it (OpenRGB treats the two alike)
    {0x5023, "Turtle Beach Vulcan II TKL", &VULCAN_FAMILY, nullptr, 0x0d, VULCAN_TKL_CAPS, &VULCAN_TKL_KEYBOARD, 150, -1, true, false, true,
     nullptr, -1, ROCKCAT_VID_TURTLE_BEACH},
};

const device_registration reg(DEVICES, static_cast<int>(sizeof DEVICES / sizeof DEVICES[0]));

// the pretend ones, one per board and shared by every handle in the process like the Ryos one, so the gui can write and read back
vulcan_sim &shared(uint16_t pid)
{
    static vulcan_sim aimo(FACTORY_06, FACTORY_07, FACTORY_0A, FACTORY_0B, FACTORY_0D);
    static vulcan_sim v80(FACTORY_80_06, FACTORY_80_07, FACTORY_80_0A, FACTORY_80_0B, FACTORY_80_0D, LIGHT_80);
    static vulcan_sim tkl(FACTORY_TKL_06, FACTORY_TKL_07, FACTORY_TKL_0A, FACTORY_TKL_0B, FACTORY_TKL_0D, 443, 143);
    static vulcan_sim horde(HORDE_06, HORDE_07, HORDE_0A, HORDE_0B, HORDE_0D, 58, 95, 149, HORDE_08);
    static vulcan_sim horde_aimo(HORDE_06, HORDE_07, HORDE_0A, HORDE_0B, HORDE_AIMO_0D, 58, 95, 149, HORDE_AIMO_08, 5);
    if (pid == 0x300c)
        return horde;
    if (pid == 0x303e)
        return horde_aimo;
    return pid == 0x305c ? v80 : pid == 0x2fee || pid == 0x5023 ? tkl : aimo;
}

template <uint16_t PID> struct door final : transport {
    int get_feature(uint8_t *buf, size_t len) override
    {
        std::lock_guard<std::mutex> g(shared(PID).lock);
        return shared(PID).get_feature(buf, len);
    }
    int set_feature(const uint8_t *buf, size_t len) override
    {
        std::lock_guard<std::mutex> g(shared(PID).lock);
        return shared(PID).set_feature(buf, len);
    }
    int read(uint8_t *, size_t, int timeout_ms) override
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(timeout_ms));
        return 0;
    }
    int write(const uint8_t *buf, size_t len) override
    {
        std::lock_guard<std::mutex> g(shared(PID).lock);
        return shared(PID).write(buf, len);
    }
    void sleep_ms(int) override {}
};

const sim_registration sim({"vulcan-120-aimo", 0x3098, "ROCCAT Vulcan 120 AIMO", 1, [] { return std::unique_ptr<transport>(new door<0x3098>); }});
const sim_registration sim_tkl({"vulcan-tkl-aimo", 0x2fee, "ROCCAT Vulcan TKL AIMO", 1, [] { return std::unique_ptr<transport>(new door<0x2fee>); }});
const sim_registration sim_ii_tkl({"vulcan-ii-tkl", 0x5023, "Turtle Beach Vulcan II TKL", 1, [] { return std::unique_ptr<transport>(new door<0x5023>); }});
const sim_registration sim_horde({"horde", 0x300c, "ROCCAT Horde", 1, [] { return std::unique_ptr<transport>(new door<0x300c>); }});
const sim_registration sim_horde_aimo({"horde-aimo", 0x303e, "ROCCAT Horde AIMO", 1,
                                       [] { return std::unique_ptr<transport>(new door<0x303e>); }});
const sim_registration sim_80({"vulcan-80", 0x305c, "ROCCAT Vulcan 80", 1, [] { return std::unique_ptr<transport>(new door<0x305c>); }});

} // namespace
