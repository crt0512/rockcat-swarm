// Kain 100 and 120 AIMO (kain_base_c in ROCCAT_Swarm_Monitor.exe, the 200 has a class of its own and isnt in here).
// roccat-tools never saw them, so this is the monitor, the module presets and a real gray 120 (firmware 1.15)
// same conversation as the Kone AIMO, a select on 04 and then settings on 06 and buttons on 07. the select is four bytes
// here ([04 profile 80 00]) because the report is that long. what every button group does was found by pressing them on
// the real one, one after the other (group 05 is the system power keys, that one put the pc to sleep, it stays out lol).
// macros are not in here yet. docs/protocol/kain.md

#include "../internal.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace {

constexpr uint8_t REPORT_SETTINGS = 0x06, REPORT_BUTTONS = 0x07, REPORT_INFO = 0x09, REPORT_FRAME = 0x0d, REPORT_HOST = 0x0e;
constexpr uint8_t SELECT_SETTINGS = 0x80, SELECT_BUTTONS = 0x90;
constexpr size_t SETTINGS_SIZE = 0x3f, BUTTONS_SIZE = 0x45;
constexpr int LEDS = 2;

// where things sit in the settings report. the factory profiles of a real one: dpi 400 800 1200 1600 3200 with 800 picked,
// 1000 Hz, the lights in roccat blue
enum : size_t {
    S_PROFILE = 2,
    // 3 and 4 are 06 06 on every profile seen so far, the middle of a 1 to 11 scale on other mice. left alone
    S_DPI_ENABLED = 5, // bit n = level n
    S_DPI_ACTIVE = 6,
    S_DPI_X = 7,       // 5 levels, 16 bit little endian, times 50 (the monitor: dpi / 50 for 50 to 16000)
    S_DPI_Y = 0x11,
    // 1b was 01 on the one profile somebody had changed and 00 on the factory ones, nobody knows what it is yet
    S_POLLING = 0x1d,  // 0 125 Hz to 3 1000 Hz, 3 on every profile seen
    S_EFFECT = 0x1e,   // rockcat_effect numbers: 1 to 4 and 10 the mouse draws itself, 9 (AIMO) the monitor drew
    S_SPEED = 0x1f,    // factory 6, like the Kone AIMO
    S_BRIGHTNESS = 0x20,
    S_LIGHT = 0x24,    // 3 x [palette index, brightness, r, g, b]. the monitor takes the first two: logo and wheel
    S_THEME = 0x33,    // bit 7 a flag, the rest the AIMO theme (the monitor reads it that way)
    S_SUM = 0x3d,
};
constexpr int LIGHT_STRIDE = 5;
// the palette index a light gets once somebody picks a colour for it: what Swarm left on the profile that had been changed
// (the factory ones have 14 for roccat blue and 01 for the red and orange ones)
constexpr uint8_t OWN_COLOUR = 0xff;

// the Kain 100 has its own sensor: a code per 100 dpi from 200 to 8500 (config/kain/kain_dpi.ini of the monitor), the
// 120 simply counts in 50s
constexpr uint8_t KAIN_100_DPI[84] = {
    0x04, 0x06, 0x08, 0x0b, 0x0d, 0x0f, 0x12, 0x14, 0x16, 0x19, 0x1b, 0x1d, 0x20, 0x22, 0x24, 0x27, 0x29, 0x2b, 0x2e, 0x30, 0x32,
    0x34, 0x37, 0x39, 0x3b, 0x3e, 0x40, 0x42, 0x45, 0x47, 0x49, 0x4c, 0x4e, 0x50, 0x53, 0x55, 0x57, 0x5a, 0x5c, 0x5e, 0x61, 0x63,
    0x65, 0x68, 0x6a, 0x6c, 0x6f, 0x71, 0x73, 0x76, 0x78, 0x7a, 0x7d, 0x7f, 0x81, 0x84, 0x86, 0x88, 0x8b, 0x8d, 0x8f, 0x92, 0x94,
    0x96, 0x99, 0x9b, 0x9d, 0xa0, 0xa2, 0xa4, 0xa7, 0xa9, 0xab, 0xad, 0xb0, 0xb2, 0xb4, 0xb7, 0xb9, 0xbc, 0xbe, 0xc0, 0xc3, 0xc5};
constexpr uint16_t PID_KAIN_100 = 0x2d00;

// ---- buttons. report 07 is [07 45 profile], 16 slots of [b0 b1 code group], checksum. 0-7 the buttons in the order of
// input_label, 8-15 the same with Easy-Shift held. all zero = nothing
constexpr int INPUTS = 8, LAYERS = 2, SLOTS = INPUTS * LAYERS;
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
uint8_t mods_from_hid(uint8_t m)
{
    return static_cast<uint8_t>(((m & 0x01) ? ROCKCAT_MOD_CTRL : 0) | ((m & 0x02) ? ROCKCAT_MOD_SHIFT : 0) |
                                ((m & 0x04) ? ROCKCAT_MOD_ALT : 0) | ((m & 0x08) ? ROCKCAT_MOD_WIN : 0));
}
uint8_t mods_to_hid(uint8_t m)
{
    return static_cast<uint8_t>(((m & ROCKCAT_MOD_CTRL) ? 0x01 : 0) | ((m & ROCKCAT_MOD_SHIFT) ? 0x02 : 0) |
                                ((m & ROCKCAT_MOD_ALT) ? 0x04 : 0) | ((m & ROCKCAT_MOD_WIN) ? 0x08 : 0));
}

rockcat_assignment slot_decode(const uint8_t *s, int layer)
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
bool slot_encode(const rockcat_assignment &a, uint8_t *s)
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

// the Basic preset of the module, what a new one has: the buttons do what they say, the DPI button cycles, no Easy-Shift
constexpr uint8_t FACTORY[INPUTS][2] = {{0x01, 0x01}, {0x01, 0x02}, {0x01, 0x03}, {0x01, 0x09},
                                        {0x01, 0x0a}, {0x01, 0x05}, {0x01, 0x06}, {0x02, 0x01}};

// [04 profile what 00], then the status wait every write gets
int select(rockcat_device *dev, int profile, uint8_t what)
{
    const uint8_t sel[4] = {REPORT_CONTROL, static_cast<uint8_t>(profile), what, 0};
    int r = set_raw(dev, sel, sizeof sel, false);
    return r == ROCKCAT_OK ? wait_ready_after(dev, dev->wait.select_delay_ms) : r;
}

struct kain_profile final : rockcat_profile {
    uint8_t settings[SETTINGS_SIZE] = {};
    uint8_t buttons[BUTTONS_SIZE] = {};
    bool settings_dirty = false, buttons_dirty = false;

    using rockcat_profile::rockcat_profile;

    const rockcat_caps &caps() const { return desc->caps; }
    rockcat_profile *clone() const override { return new kain_profile(*this); }

    int read(rockcat_device *dev) override
    {
        settings_dirty = buttons_dirty = false;
        int r = select(dev, index, SELECT_SETTINGS);
        if (r != ROCKCAT_OK)
            return r;
        std::memset(settings, 0, sizeof settings);
        settings[0] = REPORT_SETTINGS;
        r = get_raw(dev, settings, sizeof settings);
        if (r != ROCKCAT_OK)
            return r;
        if (settings[1] != SETTINGS_SIZE || settings[S_PROFILE] != index)
            return ROCKCAT_ERR_PROTOCOL;
        if (!checksum_ok(settings, sizeof settings))
            return ROCKCAT_ERR_CHECKSUM;
        // the buttons only get carried along (backups, profile copies), nothing here changes them
        r = select(dev, index, SELECT_BUTTONS);
        if (r != ROCKCAT_OK)
            return r;
        std::memset(buttons, 0, sizeof buttons);
        buttons[0] = REPORT_BUTTONS;
        r = get_raw(dev, buttons, sizeof buttons);
        if (r != ROCKCAT_OK)
            return r;
        if (buttons[1] != BUTTONS_SIZE || buttons[2] != index)
            return ROCKCAT_ERR_PROTOCOL;
        return checksum_ok(buttons, sizeof buttons) ? ROCKCAT_OK : ROCKCAT_ERR_CHECKSUM;
    }

    // only the settings: a profile switch or a dpi change is all the engine has to look at again
    int read_light(rockcat_device *dev) override
    {
        int r = select(dev, index, SELECT_SETTINGS);
        if (r != ROCKCAT_OK)
            return r;
        uint8_t fresh[SETTINGS_SIZE] = {REPORT_SETTINGS};
        r = get_raw(dev, fresh, sizeof fresh);
        if (r != ROCKCAT_OK)
            return r;
        if (fresh[1] != SETTINGS_SIZE || fresh[S_PROFILE] != index)
            return ROCKCAT_ERR_PROTOCOL;
        if (!checksum_ok(fresh, sizeof fresh))
            return ROCKCAT_ERR_CHECKSUM;
        std::memcpy(settings, fresh, sizeof settings);
        settings_dirty = false;
        return ROCKCAT_OK;
    }

    // the whole report with its checksum, the way the monitor sends it (FUN_0058fc30)
    int write(rockcat_device *dev) override
    {
        if (settings_dirty) {
            put_checksum(settings, sizeof settings);
            int r = set_raw(dev, settings, sizeof settings, true);
            if (r != ROCKCAT_OK)
                return r;
            settings_dirty = false;
        }
        if (buttons_dirty) {
            put_checksum(buttons, sizeof buttons);
            int r = set_raw(dev, buttons, sizeof buttons, true);
            if (r != ROCKCAT_OK)
                return r;
            buttons_dirty = false;
        }
        return ROCKCAT_OK;
    }

    int set_index(int i) override
    {
        if (i < 0 || i >= caps().profile_count)
            return ROCKCAT_ERR_ARGUMENT;
        index = i;
        settings[S_PROFILE] = buttons[2] = static_cast<uint8_t>(i);
        settings_dirty = buttons_dirty = true;
        return ROCKCAT_OK;
    }

    void export_payload(std::vector<uint8_t> &out) const override
    {
        out.insert(out.end(), settings, settings + sizeof settings);
        out.insert(out.end(), buttons, buttons + sizeof buttons);
    }

    int import_payload(const uint8_t *buf, size_t len) override
    {
        if (len != SETTINGS_SIZE + BUTTONS_SIZE || buf[0] != REPORT_SETTINGS || buf[1] != SETTINGS_SIZE ||
            buf[SETTINGS_SIZE] != REPORT_BUTTONS || buf[SETTINGS_SIZE + 1] != BUTTONS_SIZE)
            return ROCKCAT_ERR_ARGUMENT;
        std::memcpy(settings, buf, sizeof settings);
        std::memcpy(buttons, buf + SETTINGS_SIZE, sizeof buttons);
        return set_index(index);
    }

    bool table() const { return desc->pid == PID_KAIN_100; }

    // the stored number as dpi: the Kain 100 looks it up (the entry at or right below it), the 120 counts in 50s
    int to_dpi(uint16_t raw) const
    {
        if (!table())
            return raw * caps().dpi_step;
        int i = 0;
        while (i + 1 < static_cast<int>(sizeof KAIN_100_DPI) && KAIN_100_DPI[i + 1] <= raw)
            ++i;
        return caps().dpi_min + i * caps().dpi_step;
    }

    uint16_t from_dpi(int dpi) const
    {
        if (!table())
            return static_cast<uint16_t>(dpi / caps().dpi_step);
        return KAIN_100_DPI[(dpi - caps().dpi_min) / caps().dpi_step];
    }

    int get_dpi(int level, int *x, int *y, int *enabled) const override
    {
        if (level < 0 || level >= caps().dpi_levels)
            return ROCKCAT_ERR_ARGUMENT;
        if (x)
            *x = to_dpi(get16(settings + S_DPI_X + 2 * level));
        if (y)
            *y = to_dpi(get16(settings + S_DPI_Y + 2 * level));
        if (enabled)
            *enabled = (settings[S_DPI_ENABLED] >> level) & 1;
        return ROCKCAT_OK;
    }

    int set_dpi(int level, int x, int y, int enabled) override
    {
        const rockcat_caps &c = caps();
        if (level < 0 || level >= c.dpi_levels || x < c.dpi_min || x > c.dpi_max || y < c.dpi_min || y > c.dpi_max)
            return ROCKCAT_ERR_ARGUMENT;
        put16(settings + S_DPI_X + 2 * level, from_dpi(x));
        put16(settings + S_DPI_Y + 2 * level, from_dpi(y));
        settings[S_DPI_ENABLED] = static_cast<uint8_t>(enabled ? settings[S_DPI_ENABLED] | (1 << level) : settings[S_DPI_ENABLED] & ~(1 << level));
        settings_dirty = true;
        return ROCKCAT_OK;
    }

    int get_int(rockcat_setting which, int *value) const override
    {
        if (!value)
            return ROCKCAT_ERR_ARGUMENT;
        switch (which) {
        case ROCKCAT_SET_DPI_ACTIVE:   *value = settings[S_DPI_ACTIVE]; break;
        case ROCKCAT_SET_POLLING_HZ:   *value = rockcat_polling_rate_hz(settings[S_POLLING]); break;
        case ROCKCAT_SET_EFFECT:       *value = settings[S_EFFECT]; break;
        case ROCKCAT_SET_EFFECT_SPEED: *value = settings[S_SPEED]; break;
        case ROCKCAT_SET_BRIGHTNESS:   *value = settings[S_BRIGHTNESS]; break;
        case ROCKCAT_SET_COLOR_THEME:  *value = settings[S_THEME] & 0x7f; break;
        default:                       return ROCKCAT_ERR_UNSUPPORTED;
        }
        return ROCKCAT_OK;
    }

    int set_int(rockcat_setting which, int value) override
    {
        const rockcat_caps &c = caps();
        switch (which) {
        case ROCKCAT_SET_DPI_ACTIVE:
            if (value < 0 || value >= c.dpi_levels)
                return ROCKCAT_ERR_ARGUMENT;
            settings[S_DPI_ACTIVE] = static_cast<uint8_t>(value);
            break;
        case ROCKCAT_SET_POLLING_HZ: {
            int rate = -1;
            for (int i = 0; i < 4; ++i)
                if (rockcat_polling_rate_hz(static_cast<uint8_t>(i)) == value)
                    rate = i;
            if (rate < 0)
                return ROCKCAT_ERR_ARGUMENT;
            settings[S_POLLING] = static_cast<uint8_t>(rate);
            break;
        }
        case ROCKCAT_SET_EFFECT:
            if (value < 0 || value >= ROCKCAT_EFFECT_COUNT || !(c.effects & (1ull << value)))
                return ROCKCAT_ERR_ARGUMENT;
            // the ones the pc draws have no number of their own here, whoever asked stores the carrier instead
            if (c.software_effects & (1ull << value))
                return ROCKCAT_ERR_UNSUPPORTED;
            settings[S_EFFECT] = static_cast<uint8_t>(value);
            break;
        case ROCKCAT_SET_EFFECT_SPEED:
            if (value < c.effect_speed_min || value > c.effect_speed_max)
                return ROCKCAT_ERR_ARGUMENT;
            settings[S_SPEED] = static_cast<uint8_t>(value);
            break;
        case ROCKCAT_SET_BRIGHTNESS:
            if (value < 0 || value > 255)
                return ROCKCAT_ERR_ARGUMENT;
            settings[S_BRIGHTNESS] = static_cast<uint8_t>(value);
            break;
        case ROCKCAT_SET_COLOR_THEME:
            if (value < 0 || value > 0x7f)
                return ROCKCAT_ERR_ARGUMENT;
            settings[S_THEME] = static_cast<uint8_t>((settings[S_THEME] & 0x80) | value);
            break;
        default:
            return ROCKCAT_ERR_UNSUPPORTED;
        }
        settings_dirty = true;
        return ROCKCAT_OK;
    }

    int get_led(int led, rockcat_color *c, int *enabled) const override
    {
        if (led < 0 || led >= LEDS)
            return ROCKCAT_ERR_ARGUMENT;
        const uint8_t *l = settings + S_LIGHT + LIGHT_STRIDE * led;
        if (c)
            *c = rockcat_color{l[1], l[2], l[3], l[4]};
        // no switch per light, a dark one is a brightness of 0
        if (enabled)
            *enabled = l[1] != 0;
        return ROCKCAT_OK;
    }

    int set_led(int led, rockcat_color c, int enabled) override
    {
        if (led < 0 || led >= LEDS)
            return ROCKCAT_ERR_ARGUMENT;
        uint8_t *l = settings + S_LIGHT + LIGHT_STRIDE * led;
        l[0] = OWN_COLOUR;
        l[1] = enabled ? c.a : 0;
        l[2] = c.r;
        l[3] = c.g;
        l[4] = c.b;
        settings_dirty = true;
        return ROCKCAT_OK;
    }

    uint8_t *slot(int layer, int input)
    {
        return layer < 0 || layer >= LAYERS || input < 0 || input >= INPUTS ? nullptr : buttons + 3 + 4 * (layer * INPUTS + input);
    }
    const uint8_t *slot(int layer, int input) const { return const_cast<kain_profile *>(this)->slot(layer, input); }

    int get_input(int layer, int input, rockcat_assignment *a) const override
    {
        const uint8_t *s = slot(layer, input);
        if (!s || !a)
            return ROCKCAT_ERR_ARGUMENT;
        *a = slot_decode(s, layer);
        return ROCKCAT_OK;
    }

    int set_input(int layer, int input, const rockcat_assignment *a) override
    {
        uint8_t *s = slot(layer, input);
        if (!s || !a)
            return ROCKCAT_ERR_ARGUMENT;
        // what it already is stays byte for byte the same: a slot nobody here knows, or Insert in its own group and
        // not as a shortcut
        const rockcat_assignment now = slot_decode(s, layer);
        if (now.type == a->type && now.param1 == a->param1 && now.param2 == a->param2)
            return ROCKCAT_OK;
        uint8_t fresh[4];
        if (!slot_encode(*a, fresh))
            return ROCKCAT_ERR_UNSUPPORTED;
        std::memcpy(s, fresh, 4);
        buttons_dirty = true;
        return ROCKCAT_OK;
    }

    int factory_input(int layer, int input, rockcat_assignment *a) const override
    {
        if (!a || layer < 0 || layer >= LAYERS || input < 0 || input >= INPUTS)
            return ROCKCAT_ERR_ARGUMENT;
        uint8_t s[4] = {0, 0, layer ? uint8_t(0) : FACTORY[input][1], layer ? uint8_t(0) : FACTORY[input][0]};
        *a = slot_decode(s, layer);
        return ROCKCAT_OK;
    }

    int reset_inputs() override
    {
        std::memset(buttons + 3, 0, 4 * SLOTS);
        for (int i = 0; i < INPUTS; ++i) {
            buttons[3 + 4 * i + 2] = FACTORY[i][1];
            buttons[3 + 4 * i + 3] = FACTORY[i][0];
        }
        buttons_dirty = true;
        return ROCKCAT_OK;
    }

    // no macros (yet): a slot takes a type and, for a shortcut, the key and its modifiers
    int input_room(int layer, int input) const override
    {
        return slot(layer, input) ? ROCKCAT_ROOM_KEY | ROCKCAT_ROOM_PARAMS : 0;
    }
};

rockcat_profile *new_profile(const device_desc *desc, int index)
{
    return new kain_profile(desc, index);
}

// info report [09 09 firmware ...], 0x73 = 115 = what the module calls V1.15
int firmware(rockcat_device *dev, char *buf, size_t len)
{
    uint8_t info[9] = {REPORT_INFO};
    int r = get_raw(dev, info, sizeof info);
    if (r != ROCKCAT_OK)
        return r;
    std::snprintf(buf, len, "%d.%02d", info[2] / 100, info[2] % 100);
    return ROCKCAT_OK;
}

// the pc takes the lights with [0e 06 01 01 00 ff] and gives them back with [0e 06 01 00 00 ff] (monitor FUN_0058e8a0).
// a frame is [0d 0b] and three rgb, the monitor sends one every 30 ms or more and does not wait for the status. the
// third rgb is a light the Kain 120 does not have, it gets the wheel colour. all of it seen working on a real one
int host(rockcat_device *dev, bool on, bool wait)
{
    const uint8_t rep[6] = {REPORT_HOST, 0x06, 0x01, static_cast<uint8_t>(on ? 1 : 0), 0x00, 0xff};
    int r = set_raw(dev, rep, sizeof rep, false);
    return r == ROCKCAT_OK && wait ? wait_ready_after(dev, 0) : r;
}

int direct_begin(rockcat_device *dev)
{
    return host(dev, true, true);
}

int direct_frame(rockcat_device *dev, const rockcat_color *colors, int count)
{
    if (!colors || count != LEDS)
        return ROCKCAT_ERR_ARGUMENT;
    uint8_t rep[11] = {REPORT_FRAME, sizeof rep};
    for (int i = 0; i < 3; ++i) {
        // no brightness in a frame, alpha goes into the colour
        const rockcat_color &c = colors[std::min(i, LEDS - 1)];
        rep[2 + 3 * i] = static_cast<uint8_t>((c.r * c.a + 127) / 255);
        rep[3 + 3 * i] = static_cast<uint8_t>((c.g * c.a + 127) / 255);
        rep[4 + 3 * i] = static_cast<uint8_t>((c.b * c.a + 127) / 255);
    }
    return set_raw(dev, rep, sizeof rep, false);
}

int direct_end(rockcat_device *dev)
{
    return host(dev, false, true);
}

int direct_switch(rockcat_device *dev, bool on)
{
    return host(dev, on, false);
}

// nobody has seen it take the lights back by itself yet
int direct_active(rockcat_device *)
{
    return 1;
}

// what the mouse says on interface 2 (device_desc::event_interface), report 03, all watched on a real 120:
//   [03 00 b0 level]        the dpi level went to 1-5 (a button or Easy-Wheel)
//   [03 00 20 profile]      the profile went to 1-5
//   [03 00 ee 00 c7/e7]     Easy-Shift down / up
//   [03 00 ef c7/e7]        a button down / up, comes with every press
//   [03 00 f0 code 06 1/0]  a group 03 button only the pc can do (media 02 03 04 and the unknown 01 05 06), down / up
//   [03 00 f1 code 06 1/0]  the same for group 0b
//   [03 00 10 ff/01]        tilt left / right
// c7 is down: a dpi button press comes as c7, the new level, e7, every time
bool decode_event(const uint8_t *in, int n, rockcat_event *ev)
{
    if (n < 4 || in[0] != 0x03)
        return false;
    switch (in[2]) {
    case 0xb0:
    case 0x20:
        *ev = rockcat_event{ROCKCAT_EVENT_CHANGED, in[3], 0};
        return true;
    case 0xee:
        if (n < 5)
            return false;
        *ev = rockcat_event{ROCKCAT_EVENT_EASYSHIFT, 0, in[4] == 0xc7};
        return true;
    case 0xef:
        *ev = rockcat_event{ROCKCAT_EVENT_ACTIVITY, in[3] == 0xc7 ? 1 : 0, in[3] == 0xc7};
        return true;
    case 0xf0:
    case 0xf1:
        if (n < 6)
            return false;
        *ev = rockcat_event{ROCKCAT_EVENT_HOST_ACTION, (in[2] == 0xf1 ? 0x100 : 0) | in[3], in[5] != 0};
        return true;
    default:
        return false;
    }
}

const char *type_label(uint8_t type)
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
bool type_settable(uint8_t type)
{
    uint8_t s[4];
    return slot_encode(rockcat_assignment{type, 0, 0x04}, s);
}

const char *input_label(int input)
{
    // the order of kain_default_btn_presets.ini
    static const char *names[8] = {"Left button", "Right button", "Wheel click", "Wheel up",
                                   "Wheel down",  "Top thumb",    "Bottom thumb", "DPI button"};
    return input >= 0 && input < 8 ? names[input] : "?";
}

const char *led_label(int led)
{
    return led == 0 ? "Logo" : led == 1 ? "Wheel" : "?";
}

const char *layer_label(int layer)
{
    return layer == 0 ? "Normal" : layer == 1 ? "Easy-Shift" : "?";
}

const family_ops KAIN_FAMILY = {firmware,     kone_get_active_profile, kone_set_active_profile, new_profile,   direct_begin,
                                direct_frame, direct_end,              direct_switch,           direct_active, decode_event,
                                input_label,  led_label,               layer_label,             type_label,    nullptr,
                                nullptr,      nullptr,                 nullptr,                 nullptr,       nullptr,
                                type_settable};

constexpr uint64_t bit(int n) { return 1ull << n; }

// 5 profiles, 8 buttons on two layers, 2 lights, 5 dpi levels with x and y apart. off, fully lit, blinking, breathing,
// heartbeat and colour wave the mouse draws, AIMO and the rest the engine (the mouse has fully lit stored meanwhile, so
// without the engine it shows its colours). the 100 is the same class in the monitor with its own sensor, nobody here has one
#define KAIN_CAPS(tested, firmware, dpi_min, dpi_max, dpi_step)                                                                   \
    {ROCKCAT_KIND_MOUSE, "kain", tested, firmware,                                                                               \
     ROCKCAT_HAS_DPI | ROCKCAT_HAS_DPI_XY | ROCKCAT_HAS_EASYSHIFT | ROCKCAT_HAS_RGB | ROCKCAT_HAS_LED_BRIGHTNESS | ROCKCAT_HAS_DIRECT_LIGHT, \
     5, INPUTS, LAYERS, LEDS, 5, dpi_min, dpi_max, dpi_step, {125, 250, 500, 1000, 0},                                             \
     bit(ROCKCAT_EFFECT_OFF) | bit(ROCKCAT_EFFECT_FULLY_LIT) | bit(ROCKCAT_EFFECT_BLINKING) | bit(ROCKCAT_EFFECT_BREATHING) |      \
         bit(ROCKCAT_EFFECT_HEARTBEAT) | bit(ROCKCAT_EFFECT_COLORWAVE) | bit(ROCKCAT_EFFECT_AIMO) | bit(ROCKCAT_EFFECT_COLOR_FLOW) | \
         MOUSE_MORE_EFFECTS,                                                                                                      \
     bit(ROCKCAT_EFFECT_AIMO) | bit(ROCKCAT_EFFECT_COLOR_FLOW) | MOUSE_MORE_EFFECTS, 1, 11, ROCKCAT_EFFECT_FULLY_LIT}

// keyboard, select delay, interface, dims frames, engine over any, no key events, door, then the events on interface 2
const device_desc DEVICES[] = {
    {0x2d5c, "ROCCAT Kain 120 AIMO", &KAIN_FAMILY, nullptr, 0x04, KAIN_CAPS(ROCKCAT_TESTED_HARDWARE, "1.15", 50, 16000, 50), nullptr,
     150, -1, false, false, false, nullptr, 2},
    {PID_KAIN_100, "ROCCAT Kain 100 AIMO", &KAIN_FAMILY, nullptr, 0x04, KAIN_CAPS(ROCKCAT_TESTED_NO, "", 200, 8500, 100), nullptr,
     150, -1, false, false, false, nullptr, 2},
};

const device_registration reg(DEVICES, sizeof DEVICES / sizeof DEVICES[0]);

} // namespace
