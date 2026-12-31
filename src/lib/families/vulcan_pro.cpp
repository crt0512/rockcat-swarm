// Vulcan Pro, Vulcan TKL Pro, Vulcan II, II Max, II Mini, Pyro, Magma and Magma Mini: the newer Vulcans and their cheaper siblings (optical / Titan II switches). same feature report habits as the
// AIMO boards (select on 04, status on 04, 16 bit byte sum at the end) but five profiles on the board again, a select of four
// bytes [04 profile request 00], and key actions as 4 byte entries [00 00 code kind] instead of one Ryos byte.
// light from the pc goes out as raw packets on a second interface. the Turtle Beach Vulcan II is the ROCCAT one with another vendor id,
// the Turtle Beach Vulcan II TKL Pro is a relative of which only the light is known.
// docs/protocol/vulcan-pro.md. only a Magma was here so far, everything else is out of ROCCAT_Swarm_Monitor.exe (vulcan_pro_device_c,
// vulcan_tkl_pro_device_c, vulcan2_mk_device_c, vulcan2_max_device_c, vulcan2_mini_device_c) and the Swarm modules, the firmware in
// the modules is encrypted

#include "../internal.h"
#include "../keyboards.h"
#include "../transport.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

#include "vulcan_pro_keys.inc"
#include "vulcan_tkl_pro_keys.inc"
#include "vulcan_ii_keys.inc"
#include "vulcan_ii_max_keys.inc"
#include "vulcan_ii_mini_keys.inc"
#include "pyro_keys.inc"
#include "magma_keys.inc"
#include "magma_mini_keys.inc"
#include "vulcan_pro_tables.inc"

constexpr int INPUTS = 124, PROFILES = 5;

// the reports of one profile: id, what goes into the select, size (0 = the board has none), where the profile byte is.
// 06 is what Swarm calls game_mode_default_data: one byte per key matrix slot like the AIMO 06, after a 4 byte header
enum { P_MATRIX, P_CAPS, P_FN, P_M, P_ES, P_LIGHT, PARTS };
struct part {
    uint8_t id, request;
};
constexpr part PART[PARTS] = {{0x06, 0xa0}, {0x07, 0xa2}, {0x0a, 0xa3}, {0x0b, 0xa4}, {0x0c, 0xa5}, {0x11, 0xb0}};
constexpr size_t ROOM[PARTS] = {150, 14, 294, 53, 518, 542};
constexpr size_t offset_of(int p)
{
    size_t o = 0;
    for (int i = 0; i < p; ++i)
        o += ROOM[i];
    return o;
}
constexpr size_t TOTAL = offset_of(PARTS);
// a report longer than 255 has a two byte size, so its profile byte and everything after it sit one further. 06 has a 01 after
// the profile byte
size_t head_of(int p, size_t size) { return p == P_MATRIX || size > 255 ? 4 : 3; }
size_t profile_at(int p, size_t size) { return p == P_MATRIX ? 2 : head_of(p, size) - 1; }

struct model {
    uint16_t pid;
    uint16_t size[PARTS];
    const uint8_t *factory[PARTS];
    const int16_t *slot; // key -> byte in 06 after the header
    const int16_t *rgb; // key -> red, green, blue offsets in 11
    const int16_t *fn; // keys of 0a (the second half of the report is the same keys with Fn held), -1 = no key
    int fn_count;
    const int16_t *es; // keys of 0c (Easy-Shift), -1 = no key. the II Max and Mini have one entry per matrix slot
    int es_count;
    uint16_t stream; // a light frame from the pc in bytes, its 4 byte header (3 on the Magmas) included
    uint8_t stream_interface = 3;
    uint8_t profiles = PROFILES; // how many the board has. only the Magma could be asked so far
};

// the Turtle Beach Vulcan II TKL Pro has a light number per key, row after row, and all reds before all greens before all blues. from
// OpenRGB, which has the ISO board only: that 41, the one number missing in the letter rows, is the backslash of an ANSI board is a GUESS
constexpr int TB_TKL_PRO_LIGHTS = 91;
struct tb_tkl_pro_tables {
    int16_t rgb[3 * INPUTS], none[INPUTS];
    tb_tkl_pro_tables()
    {
        std::fill(rgb, rgb + 3 * INPUTS, int16_t(-1));
        std::fill(none, none + INPUTS, int16_t(-1));
        // first key, last key, light of the first one
        static constexpr uint8_t RUNS[][3] = {{1, 13, 0},     {22, 34, 13},   {36, 36, 27},   {45, 58, 28},   {67, 80, 42},   {86, 97, 56},
                                              {99, 99, 69},   {106, 108, 70}, {111, 111, 74}, {114, 114, 77}, {116, 118, 78}, {100, 100, 81},
                                              {119, 121, 82}, {59, 61, 85},   {39, 39, 88},   {38, 38, 89},   {37, 37, 90}};
        for (const auto &run : RUNS)
            for (int key = run[0]; key <= run[1]; ++key)
                for (int c = 0; c < 3; ++c)
                    rgb[3 * key + c] = static_cast<int16_t>(9 + c * TB_TKL_PRO_LIGHTS + run[2] + key - run[0]);
    }
};
const tb_tkl_pro_tables TB_TKL_PRO;

const model MODELS[] = {
    {0x30f7, {134, 11, 125, 45, 85, 371}, {PRO_06, PRO_07, PRO_0A, PRO_0B, PRO_0C, PRO_11}, PRO_SLOT, PRO_RGB, PRO_FN, 15, PRO_ES, 20,
     384},
    {0x311a, {134, 11, 189, 0, 85, 299}, {TKL_PRO_06, TKL_PRO_07, TKL_PRO_0A, nullptr, TKL_PRO_0C, TKL_PRO_11}, TKL_PRO_SLOT,
     TKL_PRO_RGB, TKL_PRO_FN, 23, TKL_PRO_ES, 20, 308},
    {0x3167, {134, 11, 189, 0, 85, 299}, {TKL_PRO_06, TKL_PRO_07, TKL_PRO_0A, nullptr, TKL_PRO_0C, TKL_PRO_11}, TKL_PRO_SLOT,
     TKL_PRO_RGB, TKL_PRO_FN, 23, TKL_PRO_ES, 20, 308},
    {0x2f4e, {134, 11, 189, 53, 89, 377}, {II_06, II_07, II_0A, II_0B, II_0C, II_11}, II_SLOT, II_RGB, II_FN, 23, II_ES, 21,
     394},
    {0x501b, {134, 11, 189, 53, 89, 377}, {II_06, II_07, II_0A, II_0B, II_0C, II_11}, II_SLOT, II_RGB, II_FN, 23, II_ES, 21, 394},
    {0x2ee2, {134, 14, 181, 53, 518, 542}, {II_MAX_06, II_MAX_07, II_MAX_0A, II_MAX_0B, II_MAX_0C, II_MAX_11}, II_MAX_SLOT, II_MAX_RGB,
     II_MAX_FN, 22, II_MAX_ES, 128, 567},
    {0x2f09, {134, 11, 262, 0, 518, 332}, {II_MINI_06, II_MINI_07, II_MINI_0A, nullptr, II_MINI_0C, II_MINI_11}, II_MINI_SLOT,
     II_MINI_RGB, II_MINI_FN, 32, II_MINI_ES, 128, 345},
    {0x3124, {150, 11, 157, 0, 85, 26}, {MAGMA_06, MAGMA_07, MAGMA_0A, nullptr, MAGMA_0C, MAGMA_11}, MAGMA_SLOT, MAGMA_RGB, MAGMA_FN,
     19, MAGMA_ES, 20, 64, 3, 1},
    {0x69a0, {150, 11, 294, 0, 61, 26}, {MAGMA_MINI_06, MAGMA_MINI_07, MAGMA_MINI_0A, nullptr, MAGMA_MINI_0C, MAGMA_MINI_11},
     MAGMA_MINI_SLOT, MAGMA_MINI_RGB, MAGMA_MINI_FN, 36, MAGMA_MINI_ES, 14, 64, 3, 1}, // one profile like the Magma is a GUESS
    {0x314c, {134, 11, 157, 0, 85, 365}, {PYRO_06, PYRO_07, PYRO_0A, nullptr, PYRO_0C, PYRO_11}, PYRO_SLOT, PYRO_RGB, PYRO_FN, 19,
     PYRO_ES, 20, 378},
    // the light and nothing else, nobody knows what its other reports look like
    {0x5001, {0, 0, 0, 0, 0, 284}, {}, TB_TKL_PRO.none, TB_TKL_PRO.rgb, nullptr, 0, nullptr, 0, 320, 4},
};
const model &model_of(uint16_t pid)
{
    for (const model &m : MODELS)
        if (m.pid == pid)
            return m;
    return MODELS[0];
}

// light report 11: [11 size16 profile effect speed brightness theme ?] then the colours where the rgb table says. a light report
// that fits a one byte size (the Magmas, 26 bytes) has everything one byte earlier
enum : size_t { L_EFFECT = 0, L_SPEED = 1, L_BRIGHTNESS = 2, L_THEME = 3 }; // after the header
// Swarms brightness steps (1 to 69 -> pwm), the same table as the AIMO boards (monitor 0x827780, and 0x82b8e1 for these)
constexpr uint8_t BRIGHTNESS[70] = {0,   0,   48,  51,  54,  57,  60,  63,  66,  69,  72,  75,  78,  81,  84,  87,  90,  93,
                                    96,  99,  102, 105, 108, 111, 114, 117, 120, 123, 126, 129, 132, 135, 138, 141, 144, 147,
                                    150, 153, 156, 159, 162, 165, 168, 171, 174, 177, 180, 183, 186, 189, 192, 195, 198, 201,
                                    204, 207, 210, 213, 216, 219, 222, 225, 228, 231, 234, 237, 240, 245, 250, 255};

// a key action: [a b code kind]. kind 0c = the key with HID usage `code`, 07 = macro, the rest are functions. rockcat shows them
// with the Ryos names: what the AIMO boards have on the same key out of the box is what these have, so Fn + F1..F4 [08 04..07]
// is Ryos b3..b6, Fn + F5..F8 [03 10 09 12 11] is c2 c3 c0 c1, Fn + F9..F12 [03 02 05 04 03] is ce cf cc cd. 03 06/07/08 as
// mute / volume up / down is a GUESS (the volume knob of the Pro has 07 and 08). everything else is kept as it is and shows as
// KEPT with code and kind in the two parameters. [00 00 00 0c] is Ryos 00, disabled
constexpr uint8_t KEPT = 0xfe;
constexpr uint8_t KIND_KEY = 0x0c;
constexpr uint8_t FUNCTIONS[][3] = {
    {0x0c, 0x00, 0x00}, // the key with usage 0: nothing, the II Mini has that on every Easy-Shift key out of the box
    {0x08, 0x04, 0xb3}, {0x08, 0x05, 0xb4}, {0x08, 0x06, 0xb5}, {0x08, 0x07, 0xb6}, {0x03, 0x02, 0xce}, {0x03, 0x03, 0xcd},
    {0x03, 0x04, 0xcc}, {0x03, 0x05, 0xcf}, {0x03, 0x06, 0xd2}, {0x03, 0x07, 0xd0}, {0x03, 0x08, 0xd1}, {0x03, 0x09, 0xc3},
    {0x03, 0x10, 0xc2}, {0x03, 0x11, 0xc1}, {0x03, 0x12, 0xc0},
};

bool is_function(uint8_t t) { return RYOS_FAMILY.type_is_function(t); }

rockcat_assignment decode(const uint8_t *e)
{
    if (e[0] == 0 && e[1] == 0) {
        if (e[3] == KIND_KEY && !is_function(e[2]))
            return rockcat_assignment{e[2], 0, 0};
        for (const auto &f : FUNCTIONS)
            if (f[0] == e[3] && f[1] == e[2])
                return rockcat_assignment{f[2], 0, 0};
    }
    return rockcat_assignment{KEPT, e[2], e[3]};
}

// false = nothing we can write for that
bool encode(const rockcat_assignment &a, uint8_t *e)
{
    if (a.type == KEPT) {
        e[0] = e[1] = 0;
        e[2] = a.param1;
        e[3] = a.param2;
        return true;
    }
    if (a.param1 || a.param2)
        return false;
    if (!is_function(a.type)) {
        const uint8_t out[4] = {0, 0, a.type, KIND_KEY};
        std::memcpy(e, out, 4);
        return true;
    }
    for (const auto &f : FUNCTIONS)
        if (f[2] == a.type) {
            const uint8_t out[4] = {0, 0, f[1], f[0]};
            std::memcpy(e, out, 4);
            return true;
        }
    return false;
}

int index_in(const int16_t *list, int n, int key)
{
    for (int i = 0; i < n; ++i)
        if (list[i] == key)
            return i;
    return -1;
}

// where a key sits on a layer: a 4 byte entry in a part, or (normal layer, everything else) one byte in 06
// the normal keys (06 on select a0). the factory tables are the ones for game mode (a1, 01 in byte 3), a real Magma has the same
// on a0 except for the left windows key, thats off in game mode
constexpr int L_WIN = 107;
void normal_keys(const model &m, uint8_t *b)
{
    const size_t n = m.size[P_MATRIX];
    std::memcpy(b, m.factory[P_MATRIX], n);
    b[3] = 0;
    if (m.slot[L_WIN] >= 0 && b[4 + m.slot[L_WIN]] == 0)
        b[4 + m.slot[L_WIN]] = 0xe3;
    put_checksum(b, n);
}

struct spot {
    int part = -1;
    size_t at = 0;
    bool entry = false;
};

spot find(const model &m, int layer, int key)
{
    spot s;
    const int f = index_in(m.fn, m.fn_count, key);
    const size_t fh = head_of(P_FN, m.size[P_FN]);
    if (layer == 0) {
        if (f >= 0)
            s = spot{P_FN, fh + 4 * static_cast<size_t>(f), true};
        else if (m.slot[key] >= 0)
            s = spot{P_MATRIX, 4 + static_cast<size_t>(m.slot[key]), false};
    } else if (layer == 1) {
        int e = index_in(m.es, m.es_count, key);
        if (e >= 0)
            s = spot{P_ES, head_of(P_ES, m.size[P_ES]) + 4 * static_cast<size_t>(e), true};
    } else if (layer == 2 && f >= 0) {
        s = spot{P_FN, fh + 4 * static_cast<size_t>(m.fn_count + f), true};
    }
    return s;
}

int select_part(rockcat_device *dev, uint8_t profile, uint8_t request)
{
    const uint8_t sel[4] = {REPORT_CONTROL, profile, request, 0};
    int r = set_raw(dev, sel, sizeof sel, false);
    return r == ROCKCAT_OK ? wait_ready_after(dev, dev->wait.select_delay_ms) : r;
}

// [05 04 active count]. the monitor reads it like that for these (FUN_004b1e10, the 4 byte branch) and writes it back to switch
int board_profiles(rockcat_device *dev, uint8_t *profile, uint8_t *count)
{
    const uint8_t most = model_of(dev->desc->pid).profiles;
    uint8_t rep[4] = {0x05};
    int r = get_raw(dev, rep, sizeof rep);
    if (r != ROCKCAT_OK)
        return r;
    if (profile)
        *profile = rep[2] < most ? rep[2] : 0;
    if (count)
        *count = rep[3] >= 1 && rep[3] <= most ? rep[3] : most;
    return ROCKCAT_OK;
}

struct pro_profile final : rockcat_profile {
    uint8_t data[TOTAL] = {};
    bool dirty[PARTS] = {};

    using rockcat_profile::rockcat_profile;

    const model &board() const { return model_of(desc->pid); }
    const rockcat_caps &caps() const { return desc->caps; }
    rockcat_profile *clone() const override { return new pro_profile(*this); }
    uint8_t *at(int p) { return data + offset_of(p); }
    const uint8_t *at(int p) const { return data + offset_of(p); }
    size_t size_of(int p) const { return board().size[p]; }

    int read_parts(rockcat_device *dev, bool light_only)
    {
        for (int p = light_only ? P_LIGHT : 0; p < PARTS; ++p) {
            dirty[p] = false;
            size_t n = size_of(p);
            if (!n)
                continue;
            int r = select_part(dev, static_cast<uint8_t>(index), PART[p].request);
            if (r != ROCKCAT_OK)
                return r;
            uint8_t *b = at(p);
            std::memset(b, 0, ROOM[p]);
            b[0] = PART[p].id;
            r = get_raw(dev, b, n);
            if (r != ROCKCAT_OK)
                return r;
            if (b[0] != PART[p].id || b[1] != (n & 0xff))
                return ROCKCAT_ERR_PROTOCOL;
            if (!checksum_ok(b, n)) {
                if (p != P_MATRIX)
                    return ROCKCAT_ERR_CHECKSUM;
                normal_keys(board(), b); // only there to look at, see write()
            }
        }
        return ROCKCAT_OK;
    }

    int read(rockcat_device *dev) override { return read_parts(dev, false); }
    int read_light(rockcat_device *dev) override { return read_parts(dev, true); }

    int write(rockcat_device *dev) override
    {
        // a board with fewer profiles than expected hands out its only one for every number (the Magma does), dont write over that
        if (index > 0) {
            uint8_t count = 0;
            const int r = board_profiles(dev, nullptr, &count);
            if (r != ROCKCAT_OK)
                return r;
            if (index >= count)
                return ROCKCAT_ERR_UNSUPPORTED;
        }
        for (int p = 0; p < PARTS; ++p) {
            size_t n = size_of(p);
            // NEVER 06: a real Magma (firmware 1.06) erased the game mode keys (a1) when it got one and wrote the new ones over the
            // table on a0 without erasing that. a0 was whole again after replugging, a1 stayed empty. Swarm doesnt send it
            // to the Vulcan Pro either
            if (p == P_MATRIX)
                dirty[p] = false;
            if (!dirty[p] || !n)
                continue;
            uint8_t *b = at(p);
            b[profile_at(p, n)] = static_cast<uint8_t>(index);
            put_checksum(b, n);
            int r = set_raw(dev, b, n, true);
            if (r != ROCKCAT_OK)
                return r;
            dirty[p] = false;
        }
        return ROCKCAT_OK;
    }

    int set_index(int i) override
    {
        if (i < 0 || i >= board().profiles)
            return ROCKCAT_ERR_ARGUMENT;
        index = i;
        for (int p = 0; p < PARTS; ++p) {
            if (size_of(p))
                at(p)[profile_at(p, size_of(p))] = static_cast<uint8_t>(i);
            dirty[p] = true;
        }
        return ROCKCAT_OK;
    }

    // the parts back to back, each as long as it is on this board
    void export_payload(std::vector<uint8_t> &out) const override
    {
        for (int p = 0; p < PARTS; ++p)
            out.insert(out.end(), at(p), at(p) + size_of(p));
    }

    int import_payload(const uint8_t *buf, size_t len) override
    {
        size_t total = 0;
        for (int p = 0; p < PARTS; ++p)
            total += size_of(p);
        if (len != total)
            return ROCKCAT_ERR_ARGUMENT;
        size_t o = 0;
        for (int p = 0; p < PARTS; o += size_of(p), ++p)
            if (size_of(p) && buf[o] != PART[p].id)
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
        const uint8_t *l = at(P_LIGHT) + head_of(P_LIGHT, size_of(P_LIGHT));
        switch (which) {
        case ROCKCAT_SET_EFFECT:       *value = l[L_EFFECT]; break;
        case ROCKCAT_SET_EFFECT_SPEED: *value = l[L_SPEED]; break;
        case ROCKCAT_SET_BRIGHTNESS:   *value = BRIGHTNESS[l[L_BRIGHTNESS] < 70 ? l[L_BRIGHTNESS] : 69]; break;
        case ROCKCAT_SET_COLOR_THEME:  *value = l[L_THEME] & 0x7f; break;
        default:                       return ROCKCAT_ERR_UNSUPPORTED;
        }
        return ROCKCAT_OK;
    }

    int set_int(rockcat_setting which, int value) override
    {
        uint8_t *l = at(P_LIGHT) + head_of(P_LIGHT, size_of(P_LIGHT));
        switch (which) {
        case ROCKCAT_SET_EFFECT:
            // one the pc draws has no number here, whoever asked stores the carrier instead
            if (value >= 0 && value < 32 && ((caps().software_effects >> value) & 1))
                return ROCKCAT_ERR_UNSUPPORTED;
            if (value < 0 || value > 31 || (!(caps().effects & (1u << value)) && value != caps().carrier_effect))
                return ROCKCAT_ERR_ARGUMENT;
            l[L_EFFECT] = static_cast<uint8_t>(value);
            break;
        case ROCKCAT_SET_EFFECT_SPEED:
            if (value < caps().effect_speed_min || value > caps().effect_speed_max)
                return ROCKCAT_ERR_ARGUMENT;
            l[L_SPEED] = static_cast<uint8_t>(value);
            break;
        case ROCKCAT_SET_BRIGHTNESS: {
            if (value < 0 || value > 255)
                return ROCKCAT_ERR_ARGUMENT;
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

    const int16_t *rgb_of(int led) const
    {
        if (led <= 0 || led >= INPUTS)
            return nullptr;
        const int16_t *c = board().rgb + 3 * led;
        return c[0] >= 0 ? c : nullptr;
    }

    int get_led(int led, rockcat_color *c, int *enabled) const override
    {
        const int16_t *o = rgb_of(led);
        if (!o)
            return ROCKCAT_ERR_ARGUMENT;
        const uint8_t *l = at(P_LIGHT);
        if (c)
            *c = rockcat_color{255, l[o[0]], l[o[1]], l[o[2]]};
        if (enabled)
            *enabled = 1;
        return ROCKCAT_OK;
    }

    // no "this key is off" either, a dark key is black and alpha goes into the colour
    int set_led(int led, rockcat_color c, int enabled) override
    {
        const int16_t *o = rgb_of(led);
        if (!o)
            return ROCKCAT_ERR_ARGUMENT;
        int a = enabled ? c.a : 0;
        uint8_t *l = at(P_LIGHT);
        l[o[0]] = static_cast<uint8_t>((c.r * a + 127) / 255);
        l[o[1]] = static_cast<uint8_t>((c.g * a + 127) / 255);
        l[o[2]] = static_cast<uint8_t>((c.b * a + 127) / 255);
        dirty[P_LIGHT] = true;
        return ROCKCAT_OK;
    }

    bool known(int layer, int input) const { return layer >= 0 && layer < caps().layer_count && input > 0 && input < INPUTS; }

    int get_input(int layer, int input, rockcat_assignment *a) const override
    {
        if (!a || !known(layer, input))
            return ROCKCAT_ERR_ARGUMENT;
        spot s = find(board(), layer, input);
        if (s.part < 0)
            return ROCKCAT_ERR_UNSUPPORTED;
        const uint8_t *p = at(s.part) + s.at;
        *a = s.entry ? decode(p) : rockcat_assignment{p[0], 0, 0};
        return ROCKCAT_OK;
    }

    int set_input(int layer, int input, const rockcat_assignment *a) override
    {
        if (!a || !known(layer, input))
            return ROCKCAT_ERR_ARGUMENT;
        spot s = find(board(), layer, input);
        if (s.part < 0)
            return ROCKCAT_ERR_UNSUPPORTED;
        if (!s.entry)
            return ROCKCAT_ERR_UNSUPPORTED; // a key in 06, that one never gets written
        uint8_t *p = at(s.part) + s.at;
        uint8_t e[4];
        if (!encode(*a, e))
            return ROCKCAT_ERR_ARGUMENT;
        // a KEPT that is what is there already leaves the entry alone (its first two bytes too)
        rockcat_assignment now = decode(p);
        if (a->type == KEPT && now.type == KEPT && now.param1 == a->param1 && now.param2 == a->param2)
            return ROCKCAT_OK;
        std::memcpy(p, e, 4);
        dirty[s.part] = true;
        return ROCKCAT_OK;
    }

    int input_room(int layer, int input) const override
    {
        if (!known(layer, input))
            return ROCKCAT_ERR_ARGUMENT;
        return find(board(), layer, input).entry ? ROCKCAT_ROOM_KEY : 0;
    }

    int factory_input(int layer, int input, rockcat_assignment *a) const override
    {
        if (!a || !known(layer, input))
            return ROCKCAT_ERR_ARGUMENT;
        spot s = find(board(), layer, input);
        if (s.part < 0)
            return ROCKCAT_ERR_UNSUPPORTED;
        uint8_t keys[ROOM[P_MATRIX]];
        if (!s.entry)
            normal_keys(board(), keys);
        const uint8_t *p = (s.entry ? board().factory[s.part] : keys) + s.at;
        *a = s.entry ? decode(p) : rockcat_assignment{p[0], 0, 0};
        return ROCKCAT_OK;
    }

    // everything after the header, the profile byte stays
    int reset_inputs() override
    {
        if (!size_of(P_MATRIX))
            return ROCKCAT_ERR_UNSUPPORTED;
        for (int p : {P_FN, P_ES}) {
            size_t head = head_of(p, size_of(p));
            std::memcpy(at(p) + head, board().factory[p] + head, size_of(p) - head - 2);
            dirty[p] = true;
        }
        return ROCKCAT_OK;
    }
};

rockcat_profile *new_profile(const device_desc *desc, int index)
{
    return new pro_profile(desc, index);
}

// [09 09 version ...] like the mice of that time have it (that these do too is from OpenRGB), bcdDevice if it doesnt answer
int firmware(rockcat_device *dev, char *buf, size_t len) { return info_firmware(dev, 0x09, 9, buf, len); }

int get_active(rockcat_device *dev, uint8_t *profile, uint8_t *count) { return board_profiles(dev, profile, count); }

int set_active(rockcat_device *dev, uint8_t profile)
{
    const uint8_t count = model_of(dev->desc->pid).profiles;
    if (profile >= count)
        return ROCKCAT_ERR_ARGUMENT;
    const uint8_t rep[4] = {0x05, 0x04, profile, count};
    return set_raw(dev, rep, sizeof rep, true);
}

// lights from the pc: [0e 05 01 00 00] says the pc has them, [0e 05 00 00 00] gives them back (from OpenRGB). a frame goes out as raw 64
// byte packets on another interface, [a1 n] with n counting from 1, the first one with the size of the frame behind that. the colours
// sit in the order of the light report, but every packet leaves the place of the header free and not just the first one.
// packets, sizes and the low byte of the size first are how the monitor does it (FUN_005d5a50 sends them, 1 ms apart). OpenRGB turns
// the size around on a firmware from 1.16 on, thats the AIMO way and nothing in Swarm does it here
constexpr int STREAM_PACKET = 64, STREAM_PACKETS = 9;
constexpr int STREAM_GAP_MS = 25; // the AIMO boards got confused by more than 40 a second, see vulcan.cpp

long long now_ms()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

transport *stream_of(rockcat_device *dev)
{
    if (std::strncmp(dev->info.path, "/dev/", 5) != 0)
        return dev->io.get();
    if (!dev->side) {
        const std::string path = hid_sibling(dev->info.path, model_of(dev->desc->pid).stream_interface);
        if (!path.empty())
            dev->side = transport_open_hid(path);
    }
    return dev->side.get();
}

// the II Max has eight keys in another order in its frames than in its light report (its module has a table for each): F4 and 5,
// V and G, F5 and Space, numpad 1 and 3
int stream_key(uint16_t pid, int key)
{
    static constexpr uint8_t SWAP[][2] = {{5, 27}, {91, 72}, {6, 111}, {101, 103}};
    if (pid == 0x2ee2)
        for (const auto &s : SWAP) {
            if (key == s[0])
                return s[1];
            if (key == s[1])
                return s[0];
        }
    return key;
}

int host(rockcat_device *dev, bool on, bool wait)
{
    const uint8_t rep[5] = {0x0e, 0x05, static_cast<uint8_t>(on ? 1 : 0)};
    const int r = set_raw(dev, rep, sizeof rep, false);
    return r == ROCKCAT_OK && wait ? wait_ready_after(dev, 10) : r;
}

int direct_begin(rockcat_device *dev)
{
    if (!stream_of(dev))
        return ROCKCAT_ERR_IO;
    // OpenRGB stores 11 before it draws and the TKL AIMO needs that, so these get it too
    const int r = park_effect(dev, true);
    return r == ROCKCAT_OK ? host(dev, true, true) : r;
}

int direct_frame(rockcat_device *dev, const rockcat_color *colors, int count)
{
    if (!colors || count != INPUTS)
        return ROCKCAT_ERR_ARGUMENT;
    transport *out = stream_of(dev);
    if (!out)
        return ROCKCAT_ERR_IO;
    const model &m = model_of(dev->desc->pid);
    const int packets = (m.stream + STREAM_PACKET - 1) / STREAM_PACKET, head = m.stream > 255 ? 4 : 3, room = STREAM_PACKET - head;
    // several keys can share a light (the zones of the Magmas), it gets the average of them
    int sum[STREAM_PACKET * STREAM_PACKETS] = {}, keys[STREAM_PACKET * STREAM_PACKETS] = {};
    for (int key = 1; key < INPUTS; ++key) {
        const int16_t *at = m.rgb + 3 * stream_key(m.pid, key);
        if (at[0] < 0)
            continue;
        const rockcat_color &c = colors[key];
        const uint8_t v[3] = {c.r, c.g, c.b};
        for (int i = 0; i < 3; ++i) {
            const int n = at[i] - 9; // the colours of the light report start at 9
            const int pos = n / room * STREAM_PACKET + head + n % room;
            if (pos >= packets * STREAM_PACKET)
                continue;
            sum[pos] += (v[i] * c.a + 127) / 255;
            ++keys[pos];
        }
    }
    const long long wait = dev->side_last_ms + STREAM_GAP_MS - now_ms();
    if (wait > 0)
        dev->io->sleep_ms(static_cast<int>(wait));
    for (int i = 0; i < packets; ++i) {
        uint8_t packet[1 + STREAM_PACKET] = {0, 0xa1, static_cast<uint8_t>(i + 1)}; // the leading 0 is the report number, there are none
        for (int k = head; k < STREAM_PACKET; ++k) {
            const int pos = i * STREAM_PACKET + k;
            if (keys[pos])
                packet[1 + k] = static_cast<uint8_t>(sum[pos] / keys[pos]);
        }
        if (i == 0) {
            packet[3] = m.stream & 0xff;
            if (head == 4)
                packet[4] = static_cast<uint8_t>(m.stream >> 8);
        }
        const int r = out->write(packet, sizeof packet);
        if (r != ROCKCAT_OK)
            return r;
        if (i + 1 < packets)
            dev->io->sleep_ms(1);
    }
    dev->side_last_ms = now_ms();
    return ROCKCAT_OK;
}

int direct_end(rockcat_device *dev)
{
    const int r = host(dev, false, true);
    return r == ROCKCAT_OK ? park_effect(dev, false) : r;
}

int direct_switch(rockcat_device *dev, bool on) { return host(dev, on, false); }
int direct_active(rockcat_device *) { return 1; }
bool decode_event(const uint8_t *, int, rockcat_event *) { return false; }
const char *input_label(int) { return "?"; }
const char *led_label(int) { return "?"; }
const char *layer_label(int layer) { return layer == 0 ? "Normal" : layer == 1 ? "Easy-Shift[+]" : layer == 2 ? "Fn" : "?"; }

const char *type_label(uint8_t t) { return t == KEPT ? "kept" : RYOS_FAMILY.type_label(t); }
bool type_is_function(uint8_t t) { return t == KEPT || is_function(t); }

// the same average direct_frame sends
void share_lights(const device_desc *desc, rockcat_color *colors, int count)
{
    const model &m = model_of(desc->pid);
    for (int key = 1; key < count; ++key) {
        const int at = m.rgb[3 * key];
        bool first = at >= 0;
        for (int k = 1; k < key && first; ++k)
            first = m.rgb[3 * k] != at;
        if (!first)
            continue;
        int sum[3] = {}, keys = 0;
        for (int k = key; k < count; ++k)
            if (m.rgb[3 * k] == at) {
                const rockcat_color &c = colors[k];
                sum[0] += (c.r * c.a + 127) / 255;
                sum[1] += (c.g * c.a + 127) / 255;
                sum[2] += (c.b * c.a + 127) / 255;
                ++keys;
            }
        if (keys < 2)
            continue;
        const rockcat_color all{255, static_cast<uint8_t>(sum[0] / keys), static_cast<uint8_t>(sum[1] / keys), static_cast<uint8_t>(sum[2] / keys)};
        for (int k = key; k < count; ++k)
            if (m.rgb[3 * k] == at)
                colors[k] = all;
    }
}

const family_ops VULCAN_PRO_FAMILY = [] {
    family_ops f = {firmware,      get_active,    set_active,   new_profile, direct_begin, direct_frame, direct_end,
                    direct_switch, direct_active, decode_event, input_label, led_label,    layer_label,  type_label,
                    type_is_function};
    f.share_lights = share_lights;
    return f;
}();

constexpr uint32_t bit(int n) { return 1u << n; }

// the engine draws what does not start at a key, nobody knows how these say that one went down. 11 is stored meanwhile
constexpr uint32_t ENGINE_EFFECTS = bit(ROCKCAT_EFFECT_WAVE) | bit(ROCKCAT_EFFECT_EQUALIZER) | bit(ROCKCAT_EFFECT_FIRE) | KB_MORE_EFFECTS;
#define VULCAN_PRO_CAPS_N(tested, firmware, profiles, easyshift, layers)                                                                                           \
    {ROCKCAT_KIND_KEYBOARD, "vulcan-pro", tested, firmware, (easyshift) | ROCKCAT_HAS_RGB | ROCKCAT_HAS_DIRECT_LIGHT, profiles,  \
     INPUTS, layers, INPUTS, 0, 0, 0, 0, {0},                                                                                        \
     bit(ROCKCAT_EFFECT_FULLY_LIT) | bit(ROCKCAT_EFFECT_BLINKING) | bit(ROCKCAT_EFFECT_BREATHING) | bit(ROCKCAT_EFFECT_HEARTBEAT) |   \
         bit(ROCKCAT_EFFECT_COLORWAVE) | ENGINE_EFFECTS,                                                                             \
     ENGINE_EFFECTS, 1, 11, ROCKCAT_EFFECT_FADE}
#define VULCAN_PRO_CAPS(easyshift, layers) VULCAN_PRO_CAPS_N(ROCKCAT_TESTED_NO, "", PROFILES, easyshift, layers)
// that they dim frames by their own brightness is taken from the AIMO boards
#define BOARD(pid, name, layout, caps, vid) {pid, name, &VULCAN_PRO_FAMILY, nullptr, 0x11, caps, &layout, 150, -1, true, false, true, nullptr, -1, vid}
#define ROCCAT_BOARD(pid, name, layout) BOARD(pid, name, layout, VULCAN_PRO_CAPS(ROCKCAT_HAS_EASYSHIFT, 3), ROCKCAT_VID)

const keyboard_layout PRO_KEYBOARD = {VULCAN_PRO_REGIONS, static_cast<int>(sizeof VULCAN_PRO_REGIONS / sizeof VULCAN_PRO_REGIONS[0]), 680, 370};
// (14 = the mute button next to the dial, no rgb to set there)
const keyboard_layout TKL_PRO_KEYBOARD = {VULCAN_TKL_PRO_REGIONS,
                                          static_cast<int>(sizeof VULCAN_TKL_PRO_REGIONS / sizeof VULCAN_TKL_PRO_REGIONS[0]), 680, 370,
                                          nullptr, 0, nullptr, 14, 1};
// (17 to 19 on the II and the II Max: previous, play and next beside the dial, there is no rgb under those)
const keyboard_layout II_KEYBOARD = {VULCAN_II_REGIONS, static_cast<int>(sizeof VULCAN_II_REGIONS / sizeof VULCAN_II_REGIONS[0]), 680, 370,
                                     nullptr, 0, nullptr, 17, 3};
const keyboard_layout PYRO_KEYBOARD = {PYRO_REGIONS, static_cast<int>(sizeof PYRO_REGIONS / sizeof PYRO_REGIONS[0]), 680, 370};
const keyboard_layout MAGMA_KEYBOARD = {MAGMA_REGIONS, static_cast<int>(sizeof MAGMA_REGIONS / sizeof MAGMA_REGIONS[0]), 680, 370};
const keyboard_layout MAGMA_MINI_KEYBOARD = {MAGMA_MINI_REGIONS, static_cast<int>(sizeof MAGMA_MINI_REGIONS / sizeof MAGMA_MINI_REGIONS[0]),
                                             680, 370};
const keyboard_layout II_MAX_KEYBOARD = {VULCAN_II_MAX_REGIONS,
                                         static_cast<int>(sizeof VULCAN_II_MAX_REGIONS / sizeof VULCAN_II_MAX_REGIONS[0]), 680, 370,
                                         nullptr, 0, nullptr, 17, 3};
const keyboard_layout II_MINI_KEYBOARD = {VULCAN_II_MINI_REGIONS,
                                          static_cast<int>(sizeof VULCAN_II_MINI_REGIONS / sizeof VULCAN_II_MINI_REGIONS[0]), 680, 370};

const device_desc DEVICES[] = {
    ROCCAT_BOARD(0x30f7, "ROCCAT Vulcan Pro", PRO_KEYBOARD),
    ROCCAT_BOARD(0x311a, "ROCCAT Vulcan TKL Pro", TKL_PRO_KEYBOARD),
    ROCCAT_BOARD(0x3167, "ROCCAT Vulcan TKL Pro", TKL_PRO_KEYBOARD),
    ROCCAT_BOARD(0x2f4e, "ROCCAT Vulcan II", II_KEYBOARD),
    ROCCAT_BOARD(0x2ee2, "ROCCAT Vulcan II Max", II_MAX_KEYBOARD),
    ROCCAT_BOARD(0x2f09, "ROCCAT Vulcan II Mini", II_MINI_KEYBOARD),
    ROCCAT_BOARD(0x314c, "ROCCAT Pyro", PYRO_KEYBOARD),
    BOARD(0x3124, "ROCCAT Magma", MAGMA_KEYBOARD, VULCAN_PRO_CAPS_N(ROCKCAT_TESTED_HARDWARE, "1.06", 1, ROCKCAT_HAS_EASYSHIFT, 3), ROCKCAT_VID),
    BOARD(0x69a0, "ROCCAT Magma Mini", MAGMA_MINI_KEYBOARD, VULCAN_PRO_CAPS_N(ROCKCAT_TESTED_NO, "", 1, ROCKCAT_HAS_EASYSHIFT, 3), ROCKCAT_VID),
    BOARD(0x501b, "Turtle Beach Vulcan II", II_KEYBOARD, VULCAN_PRO_CAPS(ROCKCAT_HAS_EASYSHIFT, 3), ROCKCAT_VID_TURTLE_BEACH),
    // its keys sit like on the TKL Pro
    BOARD(0x5001, "Turtle Beach Vulcan II TKL Pro", TKL_PRO_KEYBOARD, VULCAN_PRO_CAPS(0, 0), ROCKCAT_VID_TURTLE_BEACH),
};

const device_registration reg(DEVICES, static_cast<int>(sizeof DEVICES / sizeof DEVICES[0]));

// the pretend ones: five profiles of every report, starting on the factory ones. answers the 4 byte select, refuses a write with a
// wrong size, checksum or profile byte
struct pro_sim final : transport {
    const model &m;
    std::map<int, std::vector<uint8_t>> store; // profile * 256 + id
    uint8_t active = 0, sel_profile = 0, sel_request = 0;
    std::vector<int> status_queue;
    std::mutex lock;
    bool host = false;           // 0e
    int frames = 0;              // light frames that came in whole
    std::vector<uint8_t> stream; // and the packets of the last one, one after the other

    explicit pro_sim(const model &mm) : m(mm)
    {
        for (int p = 0; p < PARTS; ++p) {
            if (!m.size[p])
                continue;
            for (uint8_t i = 0; i < m.profiles; ++i) {
                std::vector<uint8_t> b(m.size[p], 0);
                if (m.factory[p]) {
                    b.assign(m.factory[p], m.factory[p] + m.size[p]);
                    if (p == P_MATRIX)
                        normal_keys(m, b.data());
                } else { // the Turtle Beach one, a light report like the others start with
                    const uint8_t start[9] = {PART[p].id, static_cast<uint8_t>(m.size[p] & 0xff), static_cast<uint8_t>(m.size[p] >> 8), 0, 1, 6, 69, 0, 0};
                    std::memcpy(b.data(), start, sizeof start);
                }
                b[profile_at(p, b.size())] = i;
                put_checksum(b.data(), b.size());
                store[i * 256 + PART[p].id] = b;
            }
        }
    }

    int part_of(uint8_t id) const
    {
        for (int p = 0; p < PARTS; ++p)
            if (PART[p].id == id && m.size[p])
                return p;
        return -1;
    }

    int get_feature(uint8_t *buf, size_t len) override
    {
        std::vector<uint8_t> out;
        if (buf[0] == 0x04) {
            int st = 1;
            if (!status_queue.empty()) {
                st = status_queue.front();
                status_queue.erase(status_queue.begin());
            }
            out = {0x04, static_cast<uint8_t>(st), 0};
        } else if (buf[0] == 0x05) {
            out = {0x05, 0x04, active, m.profiles};
        } else if (buf[0] == 0x09) {
            out = {0x09, 0x09, 121, 0, 0, 0, 0, 0, 0};
        } else {
            int p = part_of(buf[0]);
            if (p < 0 || PART[p].request != sel_request || sel_profile >= PROFILES)
                return ROCKCAT_ERR_IO;
            out = store[(sel_profile < m.profiles ? sel_profile : 0) * 256 + buf[0]]; // a real Magma ignores the number
        }
        size_t n = std::min(len, out.size());
        std::memcpy(buf, out.data(), n);
        return static_cast<int>(n);
    }

    int set_feature(const uint8_t *buf, size_t len) override
    {
        if (buf[0] == 0x04) {
            if (len != 4)
                return ROCKCAT_ERR_IO;
            sel_profile = buf[1];
            sel_request = buf[2];
            return ROCKCAT_OK;
        }
        if (buf[0] == 0x05) {
            if (len != 4 || buf[2] >= m.profiles)
                return ROCKCAT_ERR_IO;
            active = buf[2];
            return ROCKCAT_OK;
        }
        if (buf[0] == 0x0e) {
            if (len != 5 || buf[1] != 5)
                return ROCKCAT_ERR_IO;
            host = buf[2] != 0;
            return ROCKCAT_OK;
        }
        int p = part_of(buf[0]);
        if (p < 0 || p == P_MATRIX || len != m.size[p]) // 06 breaks a real one
            return ROCKCAT_ERR_IO;
        uint8_t profile = buf[profile_at(p, len)];
        if (profile >= m.profiles || !checksum_ok(buf, len) || (p == P_LIGHT && (buf[head_of(p, len) + L_SPEED] == 0 || buf[head_of(p, len) + L_SPEED] > 11))) {
            status_queue = {2};
            return ROCKCAT_OK;
        }
        store[profile * 256 + buf[0]].assign(buf, buf + len);
        status_queue = {3};
        return ROCKCAT_OK;
    }

    // the stream interface: packets in order, the size in the first one has to be the one of this board
    int write(const uint8_t *buf, size_t len) override
    {
        if (len != 65 || buf[0] != 0 || buf[1] != 0xa1)
            return ROCKCAT_ERR_IO;
        if (buf[2] == 1) {
            stream.clear();
            const int size = m.stream > 255 ? get16(buf + 3) : buf[3];
            if (size != m.stream)
                return ROCKCAT_ERR_IO;
        }
        if (!host || buf[2] != stream.size() / 64 + 1)
            return ROCKCAT_ERR_IO;
        stream.insert(stream.end(), buf + 1, buf + len);
        frames += stream.size() == (static_cast<size_t>(m.stream) + 63) / 64 * 64;
        return ROCKCAT_OK;
    }

    int read(uint8_t *, size_t, int timeout_ms) override
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(timeout_ms));
        return 0;
    }
    void sleep_ms(int) override {}
};

pro_sim &shared(uint16_t pid)
{
    static std::map<uint16_t, pro_sim> sims;
    static std::mutex guard;
    std::lock_guard<std::mutex> g(guard);
    auto it = sims.find(pid);
    if (it == sims.end())
        it = sims.emplace(std::piecewise_construct, std::forward_as_tuple(pid), std::forward_as_tuple(model_of(pid))).first;
    return it->second;
}

template <uint16_t PID> struct door final : transport {
    int get_feature(uint8_t *buf, size_t len) override
    {
        pro_sim &s = shared(PID);
        std::lock_guard<std::mutex> g(s.lock);
        return s.get_feature(buf, len);
    }
    int set_feature(const uint8_t *buf, size_t len) override
    {
        pro_sim &s = shared(PID);
        std::lock_guard<std::mutex> g(s.lock);
        return s.set_feature(buf, len);
    }
    int write(const uint8_t *buf, size_t len) override
    {
        pro_sim &s = shared(PID);
        std::lock_guard<std::mutex> g(s.lock);
        return s.write(buf, len);
    }
    int read(uint8_t *, size_t, int timeout_ms) override
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(timeout_ms));
        return 0;
    }
    void sleep_ms(int) override {}
};

const sim_registration sim_pro({"vulcan-pro", 0x30f7, "ROCCAT Vulcan Pro", 1, [] { return std::unique_ptr<transport>(new door<0x30f7>); }});
const sim_registration sim_tkl_pro({"vulcan-tkl-pro", 0x311a, "ROCCAT Vulcan TKL Pro", 1,
                                    [] { return std::unique_ptr<transport>(new door<0x311a>); }});
const sim_registration sim_ii_max({"vulcan-ii-max", 0x2ee2, "ROCCAT Vulcan II Max", 1,
                                   [] { return std::unique_ptr<transport>(new door<0x2ee2>); }});
const sim_registration sim_ii_mini({"vulcan-ii-mini", 0x2f09, "ROCCAT Vulcan II Mini", 1,
                                    [] { return std::unique_ptr<transport>(new door<0x2f09>); }});
const sim_registration sim_magma({"magma", 0x3124, "ROCCAT Magma", 1, [] { return std::unique_ptr<transport>(new door<0x3124>); }});
const sim_registration sim_magma_mini({"magma-mini", 0x69a0, "ROCCAT Magma Mini", 1,
                                       [] { return std::unique_ptr<transport>(new door<0x69a0>); }});
const sim_registration sim_pyro({"pyro", 0x314c, "ROCCAT Pyro", 1, [] { return std::unique_ptr<transport>(new door<0x314c>); }});
const sim_registration sim_tb_tkl_pro({"vulcan-ii-tkl-pro", 0x5001, "Turtle Beach Vulcan II TKL Pro", 1,
                                       [] { return std::unique_ptr<transport>(new door<0x5001>); }});
const sim_registration sim_ii({"vulcan-ii", 0x2f4e, "ROCCAT Vulcan II", 1, [] { return std::unique_ptr<transport>(new door<0x2f4e>); }});

} // namespace
