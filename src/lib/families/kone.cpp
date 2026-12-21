// the very first Kone (1e7d:2ced), the one from before there was a plus in the name. docs/protocol/kone.md has what it speaks
// it wants control requests that hidraw cant send (what a lovely design), the kernels hid-roccat-kone can. so the kernel does the talking and we read and write its sysfs files
// the library gets to see those files as made up reports, that way recordings, the raw cli and the pretend mouse work like for everybody else

#include "../internal.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <mutex>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

namespace {

constexpr uint16_t PID = 0x2ced;
constexpr int PROFILES = 5, BUTTONS = 8, LIGHTS = 5, DPI_LEVELS = 6, MACRO_EVENTS = 20;
// the levels are what they are, a profile only says which of them are switched on
constexpr int DPI[DPI_LEVELS] = {800, 1200, 1600, 2000, 2400, 3200};
// eleven notches like the other mice have, the Kone counts 100 to 1000 in 50s. 500 is the middle and what it ships with
constexpr int SENSITIVITY[11] = {100, 150, 200, 300, 400, 500, 600, 700, 800, 900, 1000};

// the made up reports: the id, then what the file has. the two big ones byte for byte, the text ones as a little endian number
constexpr uint8_t R_PROFILE = 0x10; // + the profile, 1 to 5
constexpr uint8_t R_SETTINGS = 0x20, R_FIRMWARE = 0x21, R_WEIGHT = 0x22, R_TCU = 0x23, R_STARTUP = 0x24, R_ACTIVE = 0x25, R_DPI = 0x26;
constexpr size_t P_SIZE = 975, S_SIZE = 36;

struct attr {
    uint8_t id;
    const char *file;
    size_t size;
    bool text, writable;
};
const attr ATTRS[] = {
    {R_PROFILE + 1, "profile1", P_SIZE, false, true}, {R_PROFILE + 2, "profile2", P_SIZE, false, true},
    {R_PROFILE + 3, "profile3", P_SIZE, false, true}, {R_PROFILE + 4, "profile4", P_SIZE, false, true},
    {R_PROFILE + 5, "profile5", P_SIZE, false, true}, {R_SETTINGS, "settings", S_SIZE, false, true},
    {R_FIRMWARE, "firmware_version", 2, true, false}, {R_WEIGHT, "weight", 1, true, false},
    {R_TCU, "tcu", 1, true, true},                    {R_STARTUP, "startup_profile", 1, true, true},
    {R_ACTIVE, "actual_profile", 1, true, false},     {R_DPI, "actual_dpi", 1, true, false},
};

const attr *attr_of(uint8_t id)
{
    for (const attr &a : ATTRS)
        if (a.id == id)
            return &a;
    return nullptr;
}

// hidraw for what the mouse says by itself, the kernel drivers files for everything else
// the kernel is picky: a profile or the settings have to come as one write of exactly the right size, and it only sends them on when they differ from what it remembers
struct kone_door final : transport {
    std::unique_ptr<transport> hid;
    std::string dir;

    static int failed() { return errno == EACCES || errno == EPERM ? ROCKCAT_ERR_ACCESS : ROCKCAT_ERR_IO; }

    int get_feature(uint8_t *buf, size_t len) override
    {
        const attr *a = attr_of(buf[0]);
        if (!a)
            return hid->get_feature(buf, len);
        if (len != a->size + 1)
            return ROCKCAT_ERR_ARGUMENT;
        int fd = ::open((dir + a->file).c_str(), O_RDONLY | O_CLOEXEC);
        if (fd < 0)
            return failed();
        uint8_t data[P_SIZE + 1] = {};
        size_t got = 0;
        while (got < P_SIZE) {
            ssize_t n = ::read(fd, data + got, P_SIZE - got);
            if (n <= 0)
                break;
            got += static_cast<size_t>(n);
        }
        ::close(fd);
        if (a->text) {
            if (got == 0)
                return ROCKCAT_ERR_IO;
            const unsigned long v = std::strtoul(reinterpret_cast<const char *>(data), nullptr, 10);
            for (size_t i = 0; i < a->size; ++i)
                buf[1 + i] = static_cast<uint8_t>(v >> (8 * i));
        } else {
            if (got != a->size)
                return ROCKCAT_ERR_IO;
            std::memcpy(buf + 1, data, a->size);
        }
        return static_cast<int>(len);
    }

    int set_feature(const uint8_t *buf, size_t len) override
    {
        const attr *a = attr_of(buf[0]);
        if (!a)
            return hid->set_feature(buf, len);
        if (!a->writable)
            return ROCKCAT_ERR_UNSUPPORTED;
        if (len != a->size + 1)
            return ROCKCAT_ERR_ARGUMENT;
        char text[8];
        const void *data = buf + 1;
        size_t size = a->size;
        if (a->text) {
            size = static_cast<size_t>(std::snprintf(text, sizeof text, "%u", buf[1]));
            data = text;
        }
        int fd = ::open((dir + a->file).c_str(), O_WRONLY | O_CLOEXEC);
        if (fd < 0)
            return failed();
        // the kernel sits in this until the mouse said its done saving (or, for the tcu, for the six seconds calibrating takes)
        const ssize_t n = ::write(fd, data, size);
        const int r = n == static_cast<ssize_t>(size) ? ROCKCAT_OK : failed();
        ::close(fd);
        return r;
    }

    int read(uint8_t *buf, size_t len, int timeout_ms) override { return hid->read(buf, len, timeout_ms); }
    int write(const uint8_t *buf, size_t len) override { return hid->write(buf, len); }
};

// /sys/class/hidraw/hidrawN/device is the hid device, the kernel driver hangs its files below that in kone/roccatkoneM
std::unique_ptr<transport> open_door(std::unique_ptr<transport> hid, const char *path)
{
    const char *slash = std::strrchr(path, '/');
    const std::string base = std::string("/sys/class/hidraw/") + (slash ? slash + 1 : path) + "/device/kone/";
    std::string dir;
    if (DIR *d = opendir(base.c_str())) {
        while (dirent *e = readdir(d))
            if (std::strncmp(e->d_name, "roccatkone", 10) == 0)
                dir = base + e->d_name + "/";
        closedir(d);
    }
    if (dir.empty()) {
        std::fprintf(stderr, "rockcat: thats a Kone on %s but the kernel has no hid-roccat-kone files for it. try 'modprobe hid-roccat-kone' and plug it in again\n", path);
        return nullptr;
    }
    auto *door = new kone_door;
    door->hid = std::move(hid);
    door->dir = dir;
    return std::unique_ptr<transport>(door);
}

// the profile, 975 bytes. byte 15 says whether this profile goes by the TCU calibration (1) or the factory laser power (2), the
// kernel calls it dcu_flag and thinks it never changes. it belongs to the calibration further down, not to whoever edits a profile
enum : size_t { P_PROFILE = 4, P_SENS = 5, P_XY = 7, P_SENS_X = 8, P_SENS_Y = 10, P_DPI_MASK = 12, P_DPI_START = 13, P_POLLING = 14,
                P_TCU = 15, P_COLOURS = 16, P_MOVEMENT = 17, P_EFFECT = 18, P_SPEED = 19, P_LIGHTS = 20, P_BUTTONS = 45 };
// the settings, 36 bytes: the TCU switch the pc keeps and what the calibration measured
enum : size_t { S_TCU = 4, S_CALIBRATION = 28, S_LASER = 32 };
// one button, 116 bytes of it. a macro lives right in here, 20 events and thats that
enum : size_t { B_SIZE = 116, B_TYPE = 1, B_LONG = 2, B_SET_NAME = 3, B_NAME = 19, B_COUNT = 35, B_EVENTS = 36, B_NAME_LEN = 16 };
static_assert(P_BUTTONS + BUTTONS * B_SIZE + 2 == P_SIZE, "profile adds up");
static_assert(B_EVENTS + 4 * MACRO_EVENTS == B_SIZE, "button adds up");

// button types the way the Kone numbers them, nothing like the table every later ROCCAT shares
constexpr uint8_t T_KEY = 0x05, T_MACRO = 0x06, T_KEY_MOD = 0x19;
constexpr uint8_t KEY_LEFT_WIN = 0xe3;
// types that have no number in rockcat_button_type show up as e0 + their own number, so they survive a round through the gui
constexpr uint8_t FOREIGN = 0xe0;
constexpr uint8_t SHOW_DPI = FOREIGN | 0x09, SHOW_PROFILE = FOREIGN | 0x0a, SHOW_TCU = FOREIGN | 0x13;

struct type_pair {
    uint8_t kone, api;
};
// next and previous track are the other way around on this one
constexpr type_pair TYPES[] = {
    {0x01, ROCKCAT_BT_CLICK},           {0x02, ROCKCAT_BT_MENU},             {0x03, ROCKCAT_BT_UNIVERSAL_SCROLL},
    {0x04, ROCKCAT_BT_DOUBLE_CLICK},    {T_MACRO, ROCKCAT_BT_MACRO},         {0x07, ROCKCAT_BT_DISABLED},
    {0x0b, ROCKCAT_BT_BROWSER_FORWARD}, {0x0c, ROCKCAT_BT_BROWSER_BACKWARD}, {0x0d, ROCKCAT_BT_DPI_UP},
    {0x0e, ROCKCAT_BT_DPI_DOWN},        {0x0f, ROCKCAT_BT_TILT_LEFT},        {0x10, ROCKCAT_BT_TILT_RIGHT},
    {0x11, ROCKCAT_BT_PROFILE_UP},      {0x12, ROCKCAT_BT_PROFILE_DOWN},     {0x20, ROCKCAT_BT_OPEN_PLAYER},
    {0x21, ROCKCAT_BT_NEXT_TRACK},      {0x22, ROCKCAT_BT_PREV_TRACK},       {0x23, ROCKCAT_BT_PLAY_PAUSE},
    {0x24, ROCKCAT_BT_STOP},            {0x25, ROCKCAT_BT_MUTE},             {0x26, ROCKCAT_BT_VOLUME_UP},
    {0x27, ROCKCAT_BT_VOLUME_DOWN},
};

uint8_t api_type(uint8_t kone)
{
    for (const type_pair &t : TYPES)
        if (t.kone == kone)
            return t.api;
    return kone < 0x20 ? static_cast<uint8_t>(FOREIGN | kone) : static_cast<uint8_t>(ROCKCAT_BT_UNUSED);
}

// 0 = the Kone has no such thing
uint8_t kone_type(uint8_t api)
{
    for (const type_pair &t : TYPES)
        if (t.api == api)
            return t.kone;
    return 0;
}

// top, tilt left, tilt right, forward, back, wheel, plus, minus. left and right click cant be changed, they arent in the profile at all
constexpr rockcat_assignment FACTORY[BUTTONS] = {
    {ROCKCAT_BT_WINDOWS_KEY, 0, 0},      {ROCKCAT_BT_TILT_LEFT, 0, 0},        {ROCKCAT_BT_TILT_RIGHT, 0, 0}, {ROCKCAT_BT_BROWSER_FORWARD, 0, 0},
    {ROCKCAT_BT_BROWSER_BACKWARD, 0, 0}, {ROCKCAT_BT_UNIVERSAL_SCROLL, 0, 0}, {ROCKCAT_BT_DPI_UP, 0, 0},     {ROCKCAT_BT_DPI_DOWN, 0, 0},
};

uint8_t scale(uint8_t c, uint8_t a) { return static_cast<uint8_t>((c * a + 127) / 255); }

int number(rockcat_device *dev, uint8_t id, size_t size, int *out);

struct kone_profile final : rockcat_profile {
    std::vector<uint8_t> raw;
    bool dirty = false;
    // a macro that got set since the read, so that making the button a macro afterwards doesnt throw it out again
    bool fresh_macro[BUTTONS] = {};
    // the dpi level the mouse is on right now, if this is the profile it runs. the profile itself only has the one it starts with
    int live_dpi = -1;

    kone_profile(const device_desc *d, int i) : rockcat_profile(d, i), raw(P_SIZE, 0) {}

    rockcat_profile *clone() const override { return new kone_profile(*this); }

    int read(rockcat_device *dev) override
    {
        dirty = false;
        std::fill(fresh_macro, fresh_macro + BUTTONS, false);
        uint8_t rep[P_SIZE + 1] = {static_cast<uint8_t>(R_PROFILE + index + 1)};
        int r = dev->io->get_feature(rep, sizeof rep);
        if (r < 0)
            return r;
        if (r != static_cast<int>(sizeof rep) || get16(rep + 1) != P_SIZE || rep[1 + P_PROFILE] != index + 1)
            return ROCKCAT_ERR_PROTOCOL;
        if (!checksum_ok(rep + 1, P_SIZE))
            return ROCKCAT_ERR_CHECKSUM;
        std::memcpy(raw.data(), rep + 1, P_SIZE);
        live_dpi = -1;
        int active = 0, level = 0;
        if (number(dev, R_ACTIVE, 1, &active) == ROCKCAT_OK && active == index + 1 && number(dev, R_DPI, 1, &level) == ROCKCAT_OK &&
            level >= 1 && level <= DPI_LEVELS)
            live_dpi = level - 1;
        return ROCKCAT_OK;
    }

    int write(rockcat_device *dev) override
    {
        if (!dirty)
            return ROCKCAT_OK;
        // the kernel checks the number too, but a profile sent to slot 0, 6 or 7 lands in the firmware of the SENSOR. so we check twice, costs nothing
        if (index < 0 || index >= PROFILES || raw[P_PROFILE] != index + 1 || get16(raw.data()) != P_SIZE)
            return ROCKCAT_ERR_ARGUMENT;
        uint8_t rep[P_SIZE + 1] = {static_cast<uint8_t>(R_PROFILE + index + 1)};
        // a profile read before a calibration (or one out of a backup) must not switch the TCU back, so that byte stays what the mouse has
        if (dev->io->get_feature(rep, sizeof rep) == static_cast<int>(sizeof rep) && (rep[1 + P_TCU] == 1 || rep[1 + P_TCU] == 2))
            raw[P_TCU] = rep[1 + P_TCU];
        put_checksum(raw.data(), P_SIZE);
        std::memcpy(rep + 1, raw.data(), P_SIZE);
        int r = dev->io->set_feature(rep, sizeof rep);
        if (r == ROCKCAT_OK)
            dirty = false;
        return r;
    }

    int set_index(int i) override
    {
        if (i < 0 || i >= PROFILES)
            return ROCKCAT_ERR_ARGUMENT;
        index = i;
        raw[P_PROFILE] = static_cast<uint8_t>(i + 1);
        dirty = true;
        return ROCKCAT_OK;
    }

    void export_payload(std::vector<uint8_t> &out) const override { out.insert(out.end(), raw.begin(), raw.end()); }

    int import_payload(const uint8_t *buf, size_t len) override
    {
        if (len != P_SIZE || get16(buf) != P_SIZE)
            return ROCKCAT_ERR_ARGUMENT;
        std::memcpy(raw.data(), buf, P_SIZE);
        return set_index(index);
    }

    int get_dpi(int level, int *x, int *y, int *enabled) const override
    {
        if (level < 0 || level >= DPI_LEVELS)
            return ROCKCAT_ERR_ARGUMENT;
        if (x)
            *x = DPI[level];
        if (y)
            *y = DPI[level];
        if (enabled)
            *enabled = (raw[P_DPI_MASK] >> level) & 1;
        return ROCKCAT_OK;
    }

    int set_dpi(int level, int x, int y, int enabled) override
    {
        if (level < 0 || level >= DPI_LEVELS || x != y || x - x % 400 != DPI[level])
            return ROCKCAT_ERR_ARGUMENT;
        const uint8_t mask = static_cast<uint8_t>(enabled ? raw[P_DPI_MASK] | (1 << level) : raw[P_DPI_MASK] & ~(1 << level));
        if (mask != raw[P_DPI_MASK]) {
            raw[P_DPI_MASK] = mask;
            dirty = true;
        }
        return ROCKCAT_OK;
    }

    // with the switch off the mouse goes by the one value for both
    int sensitivity(bool want_y) const
    {
        const int v = raw[P_XY] == 1 ? get16(raw.data() + (want_y ? P_SENS_Y : P_SENS_X)) : get16(raw.data() + P_SENS);
        int best = 0;
        for (int i = 1; i < 11; ++i)
            if (std::abs(SENSITIVITY[i] - v) < std::abs(SENSITIVITY[best] - v))
                best = i;
        return best - 5;
    }

    int get_int(rockcat_setting which, int *value) const override
    {
        if (!value)
            return ROCKCAT_ERR_ARGUMENT;
        switch (which) {
        case ROCKCAT_SET_DPI_ACTIVE: *value = live_dpi >= 0 ? live_dpi : std::clamp<int>(raw[P_DPI_START], 1, DPI_LEVELS) - 1; break;
        case ROCKCAT_SET_POLLING_HZ: *value = raw[P_POLLING] == 1 ? 125 : raw[P_POLLING] == 2 ? 500 : 1000; break;
        case ROCKCAT_SET_EFFECT:
            // 1 full, 2 pulsing, 3 blinking, 4 heartbeat. there is no "off", every light has its own switch for that
            *value = raw[P_EFFECT] == 2 ? ROCKCAT_EFFECT_BREATHING : raw[P_EFFECT] == 3 ? ROCKCAT_EFFECT_BLINKING
                   : raw[P_EFFECT] == 4 ? ROCKCAT_EFFECT_HEARTBEAT : ROCKCAT_EFFECT_FULLY_LIT;
            break;
        // a byte, higher = faster, but the firmware only knows ten speeds about 25 apart
        case ROCKCAT_SET_EFFECT_SPEED: *value = std::clamp((raw[P_SPEED] + 12) / 25, 1, 10); break;
        // 1 = the colours of the profile, 2 and 3 = the mouse rolls dice
        case ROCKCAT_SET_RANDOM_COLORS: *value = raw[P_COLOURS] > 1; break;
        // 1 none, 2 clockwise, 3 counterclockwise, 4 vertical, 5 horizontal
        case ROCKCAT_SET_LIGHT_MOVEMENT: *value = std::clamp<int>(raw[P_MOVEMENT], 1, 5) - 1; break;
        case ROCKCAT_SET_SENSITIVITY_X: *value = sensitivity(false); break;
        case ROCKCAT_SET_SENSITIVITY_Y: *value = sensitivity(true); break;
        default: return ROCKCAT_ERR_UNSUPPORTED;
        }
        return ROCKCAT_OK;
    }

    int set_int(rockcat_setting which, int value) override
    {
        switch (which) {
        case ROCKCAT_SET_DPI_ACTIVE:
            if (value < 0 || value >= DPI_LEVELS)
                return ROCKCAT_ERR_ARGUMENT;
            // still the level somebody switched to on the mouse: nothing was picked, the one it starts with stays
            if (value == live_dpi)
                return ROCKCAT_OK;
            live_dpi = -1;
            raw[P_DPI_START] = static_cast<uint8_t>(value + 1);
            raw[P_DPI_MASK] = static_cast<uint8_t>(raw[P_DPI_MASK] | (1 << value));
            break;
        case ROCKCAT_SET_POLLING_HZ:
            if (value != 125 && value != 500 && value != 1000)
                return ROCKCAT_ERR_ARGUMENT;
            raw[P_POLLING] = value == 125 ? 1 : value == 500 ? 2 : 3;
            break;
        case ROCKCAT_SET_EFFECT:
            switch (value) {
            case ROCKCAT_EFFECT_FULLY_LIT: raw[P_EFFECT] = 1; break;
            case ROCKCAT_EFFECT_BREATHING: raw[P_EFFECT] = 2; break;
            case ROCKCAT_EFFECT_BLINKING:  raw[P_EFFECT] = 3; break;
            case ROCKCAT_EFFECT_HEARTBEAT: raw[P_EFFECT] = 4; break;
            default: return ROCKCAT_ERR_ARGUMENT;
            }
            break;
        case ROCKCAT_SET_EFFECT_SPEED:
            if (value < 1 || value > 10)
                return ROCKCAT_ERR_ARGUMENT;
            raw[P_SPEED] = static_cast<uint8_t>(value * 25);
            break;
        case ROCKCAT_SET_RANDOM_COLORS:
            // keeps which kind of random it had
            raw[P_COLOURS] = value ? (raw[P_COLOURS] > 1 ? raw[P_COLOURS] : 2) : 1;
            break;
        case ROCKCAT_SET_LIGHT_MOVEMENT:
            if (value < ROCKCAT_MOVEMENT_NONE || value > ROCKCAT_MOVEMENT_HORIZONTAL)
                return ROCKCAT_ERR_ARGUMENT;
            raw[P_MOVEMENT] = static_cast<uint8_t>(value + 1);
            break;
        case ROCKCAT_SET_SENSITIVITY_X:
        case ROCKCAT_SET_SENSITIVITY_Y: {
            if (value < -5 || value > 5)
                return ROCKCAT_ERR_ARGUMENT;
            // the mouse had one value for both while the switch was off, so the other axis keeps what it showed
            uint16_t x = get16(raw.data() + P_SENS_X), y = get16(raw.data() + P_SENS_Y);
            if (raw[P_XY] != 1)
                x = y = get16(raw.data() + P_SENS);
            (which == ROCKCAT_SET_SENSITIVITY_X ? x : y) = static_cast<uint16_t>(SENSITIVITY[value + 5]);
            put16(raw.data() + P_SENS_X, x);
            put16(raw.data() + P_SENS_Y, y);
            raw[P_XY] = x != y ? 1 : 2;
            if (x == y)
                put16(raw.data() + P_SENS, x);
            break;
        }
        default:
            return ROCKCAT_ERR_UNSUPPORTED;
        }
        dirty = true;
        return ROCKCAT_OK;
    }

    // [number, 1 on / 2 off, r, g, b]
    int get_led(int led, rockcat_color *c, int *enabled) const override
    {
        if (led < 0 || led >= LIGHTS)
            return ROCKCAT_ERR_ARGUMENT;
        const uint8_t *l = raw.data() + P_LIGHTS + 5 * led;
        if (c)
            *c = rockcat_color{255, l[2], l[3], l[4]};
        if (enabled)
            *enabled = l[1] == 1;
        return ROCKCAT_OK;
    }

    int set_led(int led, rockcat_color c, int enabled) override
    {
        if (led < 0 || led >= LIGHTS)
            return ROCKCAT_ERR_ARGUMENT;
        uint8_t *l = raw.data() + P_LIGHTS + 5 * led;
        l[0] = static_cast<uint8_t>(led + 1);
        l[1] = enabled ? 1 : 2;
        l[2] = scale(c.r, c.a);
        l[3] = scale(c.g, c.a);
        l[4] = scale(c.b, c.a);
        dirty = true;
        return ROCKCAT_OK;
    }

    uint8_t *button(int input) { return raw.data() + P_BUTTONS + B_SIZE * static_cast<size_t>(input); }
    const uint8_t *button(int input) const { return raw.data() + P_BUTTONS + B_SIZE * static_cast<size_t>(input); }

    // a key is "macro" of one event: the key where the key goes, and for type 19 its one modifier where down / up would go
    // (4 shift, 5 ctrl, 6 alt, 7 win, which happens to be the bits of ROCKCAT_MOD_* counted from 3)
    int get_input(int layer, int input, rockcat_assignment *a) const override
    {
        if (layer != 0 || input < 0 || input >= BUTTONS || !a)
            return ROCKCAT_ERR_ARGUMENT;
        const uint8_t *b = button(input), *e = b + B_EVENTS;
        if (b[B_TYPE] == T_KEY)
            *a = e[0] == KEY_LEFT_WIN ? rockcat_assignment{ROCKCAT_BT_WINDOWS_KEY, 0, 0} : rockcat_assignment{ROCKCAT_BT_SHORTCUT, 0, e[0]};
        else if (b[B_TYPE] == T_KEY_MOD && e[1] >= 4 && e[1] <= 7)
            *a = rockcat_assignment{ROCKCAT_BT_SHORTCUT, static_cast<uint8_t>(1 << (e[1] - 3)), e[0]};
        else
            *a = rockcat_assignment{api_type(b[B_TYPE]), 0, 0};
        return ROCKCAT_OK;
    }

    int set_input(int layer, int input, const rockcat_assignment *a) override
    {
        rockcat_assignment now;
        if (!a || get_input(layer, input, &now) != ROCKCAT_OK)
            return ROCKCAT_ERR_ARGUMENT;
        // the gui sends every button on every apply. what didnt change stays byte for byte what the mouse had, also the
        // types we only pass through
        if (now.type == a->type && now.param1 == a->param1 && now.param2 == a->param2)
            return ROCKCAT_OK;
        uint8_t type = 0, key = 0, modifier = 0;
        switch (a->type) {
        case ROCKCAT_BT_SHORTCUT:
            key = a->param2;
            if (!key)
                return ROCKCAT_ERR_ARGUMENT;
            type = T_KEY;
            if (a->param1) {
                // one modifier is all it has room for
                for (int code = 4; code <= 7; ++code)
                    if (a->param1 == 1 << (code - 3))
                        modifier = static_cast<uint8_t>(code);
                if (!modifier)
                    return ROCKCAT_ERR_ARGUMENT;
                type = T_KEY_MOD;
            }
            break;
        case ROCKCAT_BT_WINDOWS_KEY:
            type = T_KEY;
            key = KEY_LEFT_WIN;
            break;
        case SHOW_DPI:
        case SHOW_PROFILE:
        case SHOW_TCU:
            type = a->type & 0x1f;
            break;
        default:
            type = kone_type(a->type);
            // 20 to 27, the media buttons: the mouse only tells the pc that one got pressed and nobody here presses the
            // real key for it. a button that does nothing is worse than a "cant do that"
            if (!type || type >= 0x20)
                return ROCKCAT_ERR_ARGUMENT;
            break;
        }
        uint8_t *b = button(input), *e = b + B_EVENTS;
        const bool was_key = b[B_TYPE] == T_KEY || b[B_TYPE] == T_KEY_MOD;
        if (type == T_KEY || type == T_KEY_MOD) {
            std::memset(b + B_LONG, 0, B_SIZE - B_LONG);
            b[B_COUNT] = 1;
            e[0] = key;
            e[1] = modifier;
            fresh_macro[input] = false;
        } else if (type == T_MACRO && was_key && !fresh_macro[input]) {
            // or the key that was on it becomes a macro that presses it and never lets go, no bueno
            std::memset(b + B_LONG, 0, B_SIZE - B_LONG);
        }
        b[B_TYPE] = type;
        dirty = true;
        return ROCKCAT_OK;
    }

    int reset_inputs() override
    {
        for (int i = 0; i < BUTTONS; ++i) {
            set_input(0, i, &FACTORY[i]);
            // out of the box only the top button has anything in its events
            if (i > 0)
                std::memset(button(i) + B_LONG, 0, B_SIZE - B_LONG);
        }
        dirty = true;
        return ROCKCAT_OK;
    }

    int factory_input(int layer, int input, rockcat_assignment *a) const override
    {
        if (layer != 0 || input < 0 || input >= BUTTONS)
            return ROCKCAT_ERR_ARGUMENT;
        *a = FACTORY[input];
        return ROCKCAT_OK;
    }

    // came along with the profile already, nothing to ask the mouse for
    int get_macro(rockcat_device *, int layer, int input, rockcat_macro *m) const override
    {
        if (layer != 0 || input < 0 || input >= BUTTONS || !m)
            return ROCKCAT_ERR_ARGUMENT;
        std::memset(m, 0, sizeof *m);
        m->profile = static_cast<uint8_t>(index);
        m->button = static_cast<uint8_t>(input);
        const uint8_t *b = button(input);
        // the one event of a key is not a macro anybody recorded
        if (b[B_TYPE] == T_KEY || b[B_TYPE] == T_KEY_MOD)
            return ROCKCAT_OK;
        std::memcpy(m->set_name, b + B_SET_NAME, B_NAME_LEN);
        std::memcpy(m->name, b + B_NAME, B_NAME_LEN);
        m->count = std::min<uint8_t>(b[B_COUNT], MACRO_EVENTS);
        for (int k = 0; k < m->count; ++k) {
            const uint8_t *e = b + B_EVENTS + 4 * k;
            m->keys[k] = rockcat_keystroke{e[0], static_cast<uint8_t>(e[1] ? ROCKCAT_KEY_RELEASE : ROCKCAT_KEY_PRESS), get16(e + 2)};
        }
        return ROCKCAT_OK;
    }

    // the vendor driver had "long" macros that the pc typed itself when the mouse said so, rockcat has nobody listening for that. 20 events or bust
    int set_macro(int layer, int input, const rockcat_macro *m) override
    {
        if (layer != 0 || input < 0 || input >= BUTTONS || !m || m->count > MACRO_EVENTS)
            return ROCKCAT_ERR_ARGUMENT;
        uint8_t *b = button(input);
        std::memset(b + B_LONG, 0, B_SIZE - B_LONG);
        std::memcpy(b + B_SET_NAME, m->set_name, strnlen(m->set_name, B_NAME_LEN - 1));
        std::memcpy(b + B_NAME, m->name, strnlen(m->name, B_NAME_LEN - 1));
        b[B_COUNT] = static_cast<uint8_t>(m->count);
        for (int k = 0; k < m->count; ++k) {
            uint8_t *e = b + B_EVENTS + 4 * k;
            e[0] = m->keys[k].key;
            e[1] = m->keys[k].action == ROCKCAT_KEY_RELEASE;
            put16(e + 2, m->keys[k].delay_ms);
        }
        fresh_macro[input] = true;
        dirty = true;
        return ROCKCAT_OK;
    }
};

rockcat_profile *new_profile(const device_desc *desc, int index) { return new kone_profile(desc, index); }

// one small made up report: [id value...]
int number(rockcat_device *dev, uint8_t id, size_t size, int *out)
{
    uint8_t rep[3] = {id};
    int r = dev->io->get_feature(rep, size + 1);
    if (r < 0)
        return r;
    *out = size == 2 ? get16(rep + 1) : rep[1];
    return ROCKCAT_OK;
}

// 141 = "1.41"
int firmware(rockcat_device *dev, char *buf, size_t len)
{
    int v = 0;
    int r = number(dev, R_FIRMWARE, 2, &v);
    if (r != ROCKCAT_OK)
        return r;
    std::snprintf(buf, len, "%d.%02d", v / 100, v % 100);
    return ROCKCAT_OK;
}

// the mouse cant be asked, it only says so when it switches. the kernel listens since it got plugged in and keeps count
int get_active(rockcat_device *dev, uint8_t *profile, uint8_t *count)
{
    int v = 0;
    int r = number(dev, R_ACTIVE, 1, &v);
    if (r != ROCKCAT_OK)
        return r;
    if (v < 1 || v > PROFILES)
        return ROCKCAT_ERR_PROTOCOL;
    if (profile)
        *profile = static_cast<uint8_t>(v - 1);
    if (count)
        *count = PROFILES;
    return ROCKCAT_OK;
}

// there is no "switch to profile n". what there is: the startup profile, and the mouse loads it the moment it gets told a new one
// so switching from the pc also changes what it wakes up with, and its a write to its flash every time
int set_active(rockcat_device *dev, uint8_t profile)
{
    if (profile >= PROFILES)
        return ROCKCAT_ERR_ARGUMENT;
    const uint8_t rep[2] = {R_STARTUP, static_cast<uint8_t>(profile + 1)};
    return dev->io->set_feature(rep, sizeof rep);
}

// 0 nothing in the bottom, 1 to 4 = 5, 10, 15, 20 g
int weight(rockcat_device *dev, int *grams)
{
    int v = 0;
    int r = number(dev, R_WEIGHT, 1, &v);
    if (r != ROCKCAT_OK)
        return r;
    if (v > 4)
        return ROCKCAT_ERR_PROTOCOL;
    *grams = 5 * v;
    return ROCKCAT_OK;
}

// the TCU: the mouse measures the mousepad and picks a laser power that fits. the kernel does the whole dance in one write to
// its tcu file (start, 5 seconds of holding still, save), so there is no "discard" that brings the old one back: the new
// calibration is in the mouse the moment it finished. and it skips the "now lift the mouse a few times" step the vendor driver had
// two things say "on": the switch in the settings (only the pc reads it) and byte 15 of every profile (what the firmware goes by)
struct calibration final : rockcat_device::family_extra {
    std::thread worker;
    std::atomic<bool> done{false};
    std::atomic<int> result{ROCKCAT_OK};
    ~calibration() override
    {
        if (worker.joinable())
            worker.join();
    }
};

int tcu_switch(rockcat_device *dev, bool on)
{
    const uint8_t rep[2] = {R_TCU, static_cast<uint8_t>(on)};
    return dev->io->set_feature(rep, sizeof rep);
}

// byte 15 of all five profiles. up to five writes to the flash, only the ones that have it wrong get one
int tcu_profiles(rockcat_device *dev, bool on)
{
    const uint8_t want = on ? 1 : 2;
    for (int p = 1; p <= PROFILES; ++p) {
        uint8_t rep[P_SIZE + 1] = {static_cast<uint8_t>(R_PROFILE + p)};
        int r = dev->io->get_feature(rep, sizeof rep);
        if (r < 0)
            return r;
        if (get16(rep + 1) != P_SIZE || rep[1 + P_PROFILE] != p)
            return ROCKCAT_ERR_PROTOCOL;
        if (rep[1 + P_TCU] == want)
            continue;
        rep[1 + P_TCU] = want;
        put_checksum(rep + 1, P_SIZE);
        r = dev->io->set_feature(rep, sizeof rep);
        if (r != ROCKCAT_OK)
            return r;
    }
    return ROCKCAT_OK;
}

// "calibrated" = the switch is on and the profile the mouse is on goes by it
int tcu_read(rockcat_device *dev, rockcat_tdcu *out)
{
    uint8_t settings[S_SIZE + 1] = {R_SETTINGS};
    int r = dev->io->get_feature(settings, sizeof settings);
    if (r < 0)
        return r;
    int active = 1;
    number(dev, R_ACTIVE, 1, &active);
    uint8_t rep[P_SIZE + 1] = {static_cast<uint8_t>(R_PROFILE + std::clamp(active, 1, PROFILES))};
    r = dev->io->get_feature(rep, sizeof rep);
    if (r < 0)
        return r;
    const bool on = settings[1 + S_TCU] == 1 && rep[1 + P_TCU] == 1;
    out->mode = on ? 2 : 0;
    out->state = settings[1 + S_TCU];
    out->value = on ? get16(settings + 1 + S_CALIBRATION) : 0;
    return ROCKCAT_OK;
}

// what the firmware does to the stored laser power while the TCU is on (0x080065c4): the further the two bytes of the
// calibration are apart the further down it goes, and a little up when they are nearly the same
int tcu_laser_shift(int apart)
{
    if (apart >= 0x30)
        return -40;
    if (apart >= 0x10)
        return -(8 + (apart - 0x10) / 2 * 2);
    if (apart >= 0x0a)
        return -2;
    if (apart >= 8 || apart == 0)
        return 0;
    return apart >= 6 ? 1 : apart >= 4 ? 2 : apart >= 2 ? 3 : 4;
}

// read only. the mouse cant be asked what the sensor has right now, so in_use is what the firmware makes of the settings
int laser_power(rockcat_device *dev, int *stored, int *in_use)
{
    uint8_t settings[S_SIZE + 1] = {R_SETTINGS};
    int r = dev->io->get_feature(settings, sizeof settings);
    if (r < 0)
        return r;
    const uint8_t *s = settings + 1;
    // the second byte is the inverse of the first, anything else isnt a laser power
    if (static_cast<uint8_t>(~s[S_LASER]) != s[S_LASER + 1])
        return ROCKCAT_ERR_PROTOCOL;
    rockcat_tdcu t{};
    r = tcu_read(dev, &t);
    if (r != ROCKCAT_OK)
        return r;
    *stored = s[S_LASER];
    *in_use = t.mode == 2 ? static_cast<uint8_t>(s[S_LASER] + tcu_laser_shift(static_cast<uint8_t>(s[S_CALIBRATION] - s[S_CALIBRATION + 1]))) : s[S_LASER];
    return ROCKCAT_OK;
}

int tcu_start(rockcat_device *dev)
{
    dev->extra.reset();
    auto *c = new calibration;
    dev->extra.reset(c);
    transport *io = dev->io.get();
    // the write sits in the kernel for six seconds, nobody wants to wait for that in one call
    c->worker = std::thread([c, io] {
        const uint8_t rep[2] = {R_TCU, 1};
        c->result = io->set_feature(rep, sizeof rep);
        c->done = true;
    });
    return ROCKCAT_OK;
}

int tcu_poll(rockcat_device *dev, int *finished)
{
    auto *c = static_cast<calibration *>(dev->extra.get());
    if (!c)
        return ROCKCAT_ERR_ARGUMENT;
    *finished = c->done;
    return c->done ? c->result.load() : ROCKCAT_OK;
}

int tcu_off(rockcat_device *dev)
{
    int r = tcu_switch(dev, false);
    return r == ROCKCAT_OK ? tcu_profiles(dev, false) : r;
}

// discarding cant bring the old calibration back, the closest thing is the factory laser power
int tcu_finish(rockcat_device *dev, int save)
{
    auto *c = static_cast<calibration *>(dev->extra.get());
    if (!c)
        return ROCKCAT_ERR_ARGUMENT;
    if (c->worker.joinable())
        c->worker.join();
    const int result = c->result;
    dev->extra.reset();
    if (!save)
        return tcu_off(dev);
    return result == ROCKCAT_OK ? tcu_profiles(dev, true) : result;
}

const calibration_ops KONE_CALIBRATION = {tcu_read, tcu_start, tcu_poll, tcu_finish, tcu_off, nullptr, nullptr};

// every change of a light is a write to the flash, so nothing gets drawn from the pc on this one
int direct_begin(rockcat_device *) { return ROCKCAT_ERR_UNSUPPORTED; }
int direct_frame(rockcat_device *, const rockcat_color *, int) { return ROCKCAT_ERR_UNSUPPORTED; }
int direct_end(rockcat_device *) { return ROCKCAT_ERR_UNSUPPORTED; }
int direct_switch(rockcat_device *, bool) { return ROCKCAT_ERR_UNSUPPORTED; }
int direct_active(rockcat_device *) { return 0; }

// the plain mouse report, 12 bytes with the id: [01 buttons x x y y wheel tilt ? event value key]
// f0 = dpi and f1 = profile switched on the mouse, e1 = a media button (20 to 27) went down or up and wants the pc to do it
// the kernel driver blanks the event bytes when they repeat, so one switch is one event
bool decode_event(const uint8_t *in, int n, rockcat_event *ev)
{
    if (in[0] != 0x01 || n < 12)
        return false;
    switch (in[9]) {
    case 0xf0:
    case 0xf1:
        *ev = rockcat_event{ROCKCAT_EVENT_CHANGED, in[10], 0};
        break;
    case 0xe1:
        *ev = rockcat_event{ROCKCAT_EVENT_HOST_ACTION, in[11], in[10] == 0};
        break;
    default:
        *ev = rockcat_event{ROCKCAT_EVENT_ACTIVITY, in[1], 0};
        break;
    }
    return true;
}

const char *input_label(int input)
{
    static const char *names[BUTTONS] = {"Top button",     "Wheel tilt left", "Wheel tilt right", "Thumb forward",
                                         "Thumb backward", "Middle button",   "Plus button",      "Minus button"};
    return input >= 0 && input < BUTTONS ? names[input] : "?";
}

const char *led_label(int led)
{
    static const char *names[LIGHTS] = {"Top left", "Bottom left", "Top right", "Bottom right", "Logo"};
    return led >= 0 && led < LIGHTS ? names[led] : "?";
}

const char *layer_label(int layer) { return layer == 0 ? "Normal" : "?"; }

const char *type_label(uint8_t type)
{
    switch (type) {
    case SHOW_DPI:     return "Show DPI";
    case SHOW_PROFILE: return "Show profile";
    case SHOW_TCU:     return "Show TCU";
    default:           break;
    }
    const char *name = rockcat_button_type_name(type);
    return name ? name : "?";
}

// what a button can be set to. the media buttons arent in here: the mouse only tells the pc that one got pressed and nobody
// here presses the real key for it
bool type_settable(uint8_t type)
{
    switch (type) {
    case ROCKCAT_BT_SHORTCUT:
    case ROCKCAT_BT_WINDOWS_KEY:
    case SHOW_DPI:
    case SHOW_PROFILE:
    case SHOW_TCU:
        return true;
    default: {
        uint8_t k = kone_type(type);
        return k && k < 0x20;
    }
    }
}

const family_ops KONE_FAMILY = {firmware,      get_active,    set_active,   new_profile, direct_begin, direct_frame, direct_end,
                                direct_switch, direct_active, decode_event, input_label, led_label,    layer_label,  type_label,
                                nullptr,       &KONE_CALIBRATION, nullptr,  nullptr,     nullptr,      weight,       type_settable, laser_power};

constexpr uint32_t bit(int n) { return 1u << n; }

// 5 profiles, 8 buttons on one layer (Easy-Shift came with the Kone[+]), 5 lights, six fixed dpi levels, 20 event macros
// one was here (firmware 1.41): read out, a light changed and seen changing, profile switched, backup put back
const device_desc KONE_DEVICES[] = {
    {PID, "ROCCAT Kone", &KONE_FAMILY, nullptr, 0x00,
     {ROCKCAT_KIND_MOUSE, "kone", ROCKCAT_TESTED_HARDWARE, "1.41", ROCKCAT_HAS_DPI | ROCKCAT_DPI_FIXED | ROCKCAT_HAS_MACROS | ROCKCAT_HAS_RGB | ROCKCAT_HAS_SENSITIVITY | ROCKCAT_HAS_CALIBRATION |
          ROCKCAT_HAS_CALIBRATION_OFF,
      PROFILES, BUTTONS, 1, LIGHTS, DPI_LEVELS, 800, 3200, 400, {125, 500, 1000, 0},
      bit(ROCKCAT_EFFECT_FULLY_LIT) | bit(ROCKCAT_EFFECT_BLINKING) | bit(ROCKCAT_EFFECT_BREATHING) | bit(ROCKCAT_EFFECT_HEARTBEAT), 0, 1, 10, -1},
     // the mouse itself is interface 0, 1 is the keyboard it pretends to be for macros
     nullptr, 150, 0, false, false, false, open_door},
};

const device_registration reg(KONE_DEVICES, sizeof KONE_DEVICES / sizeof KONE_DEVICES[0]);

// a pretend one that answers the made up reports the way the kernel files do: wrong size, wrong checksum or a profile in the
// wrong slot and the write fails, a new startup profile is the active one right away. starts out as the real one on the desk came
struct kone_sim {
    std::mutex lock;
    std::vector<uint8_t> profiles[PROFILES], settings;
    int active = 1;

    kone_sim()
    {
        for (int p = 0; p < PROFILES; ++p) {
            std::vector<uint8_t> &r = profiles[p];
            r.assign(P_SIZE, 0);
            put16(r.data(), P_SIZE);
            r[P_PROFILE] = static_cast<uint8_t>(p + 1);
            put16(r.data() + P_SENS, 500);
            r[P_XY] = 2;
            put16(r.data() + P_SENS_X, 500);
            put16(r.data() + P_SENS_Y, 500);
            r[P_DPI_MASK] = 0x3f;
            r[P_DPI_START] = 1;
            r[P_POLLING] = 3;
            r[P_TCU] = 2;
            r[P_COLOURS] = r[P_MOVEMENT] = r[P_EFFECT] = 1;
            r[P_SPEED] = 0x80;
            const uint8_t colours[LIGHTS][3] = {{0x00, 0xb2, 0xf0}, {0x00, 0x48, 0xe8}, {0x00, 0xb2, 0xf0}, {0x00, 0x48, 0xe8}, {0x49, 0x9e, 0xd7}};
            for (int l = 0; l < LIGHTS; ++l) {
                uint8_t *c = r.data() + P_LIGHTS + 5 * l;
                c[0] = static_cast<uint8_t>(l + 1);
                c[1] = 1;
                std::memcpy(c + 2, colours[l], 3);
            }
            const uint8_t types[BUTTONS] = {T_KEY, 0x0f, 0x10, 0x0b, 0x0c, 0x03, 0x0d, 0x0e};
            for (int b = 0; b < BUTTONS; ++b) {
                uint8_t *u = r.data() + P_BUTTONS + B_SIZE * static_cast<size_t>(b);
                u[0] = static_cast<uint8_t>(b + 1);
                u[B_TYPE] = types[b];
            }
            r[P_BUTTONS + B_COUNT] = 1;
            r[P_BUTTONS + B_EVENTS] = KEY_LEFT_WIN;
            put_checksum(r.data(), P_SIZE);
        }
        settings.assign(S_SIZE, 0);
        put16(settings.data(), S_SIZE);
        settings[2] = 1;
        settings[3] = 0x14;
        settings[32] = 0x3d;
        settings[33] = 0xc2;
        put_checksum(settings.data(), S_SIZE);
    }

    int get_feature(uint8_t *buf, size_t len)
    {
        const attr *a = attr_of(buf[0]);
        if (!a)
            return ROCKCAT_ERR_IO;
        if (len != a->size + 1)
            return ROCKCAT_ERR_ARGUMENT;
        if (buf[0] > R_PROFILE && buf[0] <= R_PROFILE + PROFILES) {
            std::memcpy(buf + 1, profiles[buf[0] - R_PROFILE - 1].data(), P_SIZE);
            return static_cast<int>(len);
        }
        buf[1] = 0;
        switch (buf[0]) {
        case R_SETTINGS: std::memcpy(buf + 1, settings.data(), S_SIZE); break;
        case R_FIRMWARE: put16(buf + 1, 141); break;
        case R_WEIGHT:   buf[1] = 1; break;
        case R_TCU:      buf[1] = settings[S_TCU]; break;
        case R_STARTUP:  buf[1] = settings[2]; break;
        case R_ACTIVE:   buf[1] = static_cast<uint8_t>(active); break;
        case R_DPI:      buf[1] = profiles[active - 1][P_DPI_START]; break;
        default:         return ROCKCAT_ERR_IO;
        }
        return static_cast<int>(len);
    }

    int set_feature(const uint8_t *buf, size_t len)
    {
        const attr *a = attr_of(buf[0]);
        if (!a)
            return ROCKCAT_ERR_IO;
        if (!a->writable)
            return ROCKCAT_ERR_UNSUPPORTED;
        if (len != a->size + 1)
            return ROCKCAT_ERR_ARGUMENT;
        const uint8_t *d = buf + 1;
        if (buf[0] > R_PROFILE && buf[0] <= R_PROFILE + PROFILES) {
            const int p = buf[0] - R_PROFILE;
            if (get16(d) != P_SIZE || d[P_PROFILE] != p || !checksum_ok(d, P_SIZE))
                return ROCKCAT_ERR_IO;
            profiles[p - 1].assign(d, d + P_SIZE);
            return ROCKCAT_OK;
        }
        switch (buf[0]) {
        case R_SETTINGS:
            if (get16(d) != S_SIZE || d[2] < 1 || d[2] > PROFILES || !checksum_ok(d, S_SIZE))
                return ROCKCAT_ERR_IO;
            settings.assign(d, d + S_SIZE);
            active = settings[2];
            break;
        case R_STARTUP:
            if (d[0] < 1 || d[0] > PROFILES)
                return ROCKCAT_ERR_IO;
            settings[2] = d[0];
            put_checksum(settings.data(), S_SIZE);
            active = d[0];
            break;
        case R_TCU:
            if (d[0] > 1)
                return ROCKCAT_ERR_IO;
            settings[S_TCU] = d[0];
            // what a calibration leaves behind, any four bytes will do
            if (d[0])
                std::memcpy(settings.data() + S_CALIBRATION, "\x3c\x1a\x53\x6f", 4);
            put_checksum(settings.data(), S_SIZE);
            break;
        default:
            return ROCKCAT_ERR_IO;
        }
        return ROCKCAT_OK;
    }
};

kone_sim &sim_shared()
{
    static kone_sim sim;
    return sim;
}

// one shared mouse, so the gui and whatever else is open in the same program see the same thing
struct sim_door final : transport {
    int get_feature(uint8_t *buf, size_t len) override
    {
        std::lock_guard<std::mutex> g(sim_shared().lock);
        return sim_shared().get_feature(buf, len);
    }
    int set_feature(const uint8_t *buf, size_t len) override
    {
        std::lock_guard<std::mutex> g(sim_shared().lock);
        return sim_shared().set_feature(buf, len);
    }
    int read(uint8_t *, size_t, int timeout_ms) override
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(timeout_ms));
        return 0;
    }
    void sleep_ms(int) override {}
};

const sim_registration sim({"kone", PID, "ROCCAT Kone", 0, [] { return std::unique_ptr<transport>(new sim_door); }});

} // namespace
