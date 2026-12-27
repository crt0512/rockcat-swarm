// Burst Core, Burst Pro, Kone Pro and Kone XP: the lights and nothing else. they talk like the Kain (kain.cpp), same select on 04, same
// settings report on 06 with the lights further back, same switch and frame for lights from the pc. what sits where in the light part is
// from the RoccatBurst, RoccatKonePro and RoccatKoneXP controllers of OpenRGB, the select and the waiting from the Swarm monitor.
// nobody here has one of them. dpi, polling and whatever else is in the settings report gets carried along the way the mouse had it.
// docs/protocol/kone-pro.md

#include "../internal.h"

#include <algorithm>
#include <cstring>
#include <mutex>

namespace {

constexpr uint8_t REPORT_SETTINGS = 0x06, REPORT_INFO = 0x09, REPORT_FRAME = 0x0d, REPORT_HOST = 0x0e;
constexpr uint8_t SELECT_SETTINGS = 0x80;
constexpr int PROFILES = 5;
constexpr size_t MAX_SETTINGS = 0xae, MAX_FRAME = 0x7a;

// the same on all of them, and on the Kain
enum : size_t { S_PROFILE = 2, S_EFFECT = 0x1e, S_SPEED = 0x1f, S_BRIGHTNESS = 0x20, S_LIGHT = 0x24 };

struct model {
    uint16_t pid;
    uint8_t settings;     // size of report 06
    uint8_t light_stride; // from one light to the next in there, each starts with [14 brightness r g b]
    uint8_t frame;        // size of report 0d
    uint8_t frame_stride; // 3 = rgb, 6 = rgb ff ff ff
};
constexpr model MODELS[] = {
    {0x2de6, 0x3f, 10, 0x0b, 3}, // Burst Core
    {0x2de1, 0x3f, 10, 0x0b, 3}, // Burst Pro: the first and the third of three places, but the first two of a frame
    {0x2c88, 0x45, 5, 0x0b, 3},  // Kone Pro
    {0x2c8b, 0xae, 6, 0x7a, 6},  // Kone XP
};

const model &model_of(uint16_t pid)
{
    for (const model &m : MODELS)
        if (m.pid == pid)
            return m;
    return MODELS[0];
}

struct pro_profile final : rockcat_profile {
    uint8_t settings[MAX_SETTINGS] = {};
    bool dirty = false;

    using rockcat_profile::rockcat_profile;

    const rockcat_caps &caps() const { return desc->caps; }
    const model &m() const { return model_of(desc->pid); }
    rockcat_profile *clone() const override { return new pro_profile(*this); }

    int read(rockcat_device *dev) override
    {
        const uint8_t sel[4] = {REPORT_CONTROL, static_cast<uint8_t>(index), SELECT_SETTINGS, 0};
        int r = set_raw(dev, sel, sizeof sel, false);
        if (r == ROCKCAT_OK)
            r = wait_ready_after(dev, dev->wait.select_delay_ms);
        if (r != ROCKCAT_OK)
            return r;
        uint8_t fresh[MAX_SETTINGS] = {REPORT_SETTINGS};
        r = get_raw(dev, fresh, m().settings);
        if (r != ROCKCAT_OK)
            return r;
        if (fresh[1] != m().settings || fresh[S_PROFILE] != index)
            return ROCKCAT_ERR_PROTOCOL;
        if (!checksum_ok(fresh, m().settings))
            return ROCKCAT_ERR_CHECKSUM;
        std::memcpy(settings, fresh, sizeof settings);
        dirty = false;
        return ROCKCAT_OK;
    }

    int write(rockcat_device *dev) override
    {
        if (!dirty)
            return ROCKCAT_OK;
        put_checksum(settings, m().settings);
        const int r = set_raw(dev, settings, m().settings, true);
        if (r == ROCKCAT_OK)
            dirty = false;
        return r;
    }

    int set_index(int i) override
    {
        if (i < 0 || i >= PROFILES)
            return ROCKCAT_ERR_ARGUMENT;
        index = i;
        settings[S_PROFILE] = static_cast<uint8_t>(i);
        dirty = true;
        return ROCKCAT_OK;
    }

    void export_payload(std::vector<uint8_t> &out) const override { out.insert(out.end(), settings, settings + m().settings); }

    int import_payload(const uint8_t *buf, size_t len) override
    {
        if (len != m().settings || buf[0] != REPORT_SETTINGS || buf[1] != m().settings)
            return ROCKCAT_ERR_ARGUMENT;
        std::memcpy(settings, buf, len);
        return set_index(index);
    }

    int get_int(rockcat_setting which, int *value) const override
    {
        if (!value)
            return ROCKCAT_ERR_ARGUMENT;
        switch (which) {
        case ROCKCAT_SET_EFFECT:       *value = settings[S_EFFECT]; break;
        // OpenRGB leaves ff in there for an effect without a speed
        case ROCKCAT_SET_EFFECT_SPEED: *value = std::min(std::max<int>(settings[S_SPEED], caps().effect_speed_min), int(caps().effect_speed_max)); break;
        case ROCKCAT_SET_BRIGHTNESS:   *value = settings[S_BRIGHTNESS]; break;
        default:                       return ROCKCAT_ERR_UNSUPPORTED;
        }
        return ROCKCAT_OK;
    }

    int set_int(rockcat_setting which, int value) override
    {
        const rockcat_caps &c = caps();
        switch (which) {
        case ROCKCAT_SET_EFFECT:
            if (value < 0 || value >= ROCKCAT_EFFECT_COUNT || !(c.effects & (1ull << value)))
                return ROCKCAT_ERR_ARGUMENT;
            // drawn by the pc: no number on the mouse, whoever asked stores the carrier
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
        default:
            return ROCKCAT_ERR_UNSUPPORTED;
        }
        dirty = true;
        return ROCKCAT_OK;
    }

    int get_led(int led, rockcat_color *c, int *enabled) const override
    {
        if (led < 0 || led >= caps().led_count)
            return ROCKCAT_ERR_ARGUMENT;
        const uint8_t *l = settings + S_LIGHT + m().light_stride * led;
        if (c)
            *c = rockcat_color{l[1], l[2], l[3], l[4]};
        if (enabled)
            *enabled = l[1] != 0;
        return ROCKCAT_OK;
    }

    int set_led(int led, rockcat_color c, int enabled) override
    {
        if (led < 0 || led >= caps().led_count)
            return ROCKCAT_ERR_ARGUMENT;
        uint8_t *l = settings + S_LIGHT + m().light_stride * led;
        // the palette index OpenRGB sends with every colour. (the Kain gets ff here, thats what Swarm left on one of those)
        l[0] = 0x14;
        l[1] = enabled ? c.a : 0;
        l[2] = c.r;
        l[3] = c.g;
        l[4] = c.b;
        dirty = true;
        return ROCKCAT_OK;
    }
};

rockcat_profile *new_profile(const device_desc *desc, int index) { return new pro_profile(desc, index); }
int firmware(rockcat_device *dev, char *buf, size_t len) { return info_firmware(dev, REPORT_INFO, 9, buf, len); }

int host(rockcat_device *dev, bool on, bool wait)
{
    const uint8_t rep[6] = {REPORT_HOST, 0x06, 0x01, static_cast<uint8_t>(on ? 1 : 0), 0x00, 0xff};
    const int r = set_raw(dev, rep, sizeof rep, false);
    return r == ROCKCAT_OK && wait ? wait_ready_after(dev, 0) : r;
}

int direct_begin(rockcat_device *dev) { return host(dev, true, true); }
int direct_end(rockcat_device *dev) { return host(dev, false, true); }
int direct_switch(rockcat_device *dev, bool on) { return host(dev, on, false); }
int direct_active(rockcat_device *) { return 1; }

int direct_frame(rockcat_device *dev, const rockcat_color *colors, int count)
{
    if (!colors || count != dev->desc->caps.led_count)
        return ROCKCAT_ERR_ARGUMENT;
    const model &m = model_of(dev->desc->pid);
    uint8_t rep[MAX_FRAME] = {REPORT_FRAME, m.frame};
    for (int i = 0; i < count; ++i) {
        const rockcat_color &c = colors[i];
        uint8_t *at = rep + 2 + m.frame_stride * i;
        at[0] = static_cast<uint8_t>((c.r * c.a + 127) / 255);
        at[1] = static_cast<uint8_t>((c.g * c.a + 127) / 255);
        at[2] = static_cast<uint8_t>((c.b * c.a + 127) / 255);
        for (int k = 3; k < m.frame_stride; ++k)
            at[k] = 0xff;
    }
    return set_raw(dev, rep, m.frame, false);
}

// what they say on their other interfaces is unknown, a profile switched on the mouse gets noticed by asking
bool decode_event(const uint8_t *, int, rockcat_event *) { return false; }
const char *no_label(int) { return "?"; }

const char *burst_led(int led) { return led == 0 ? "Wheel" : led == 1 ? "Logo" : "?"; }
const char *kone_pro_led(int led) { return led == 0 ? "Left button" : led == 1 ? "Right button" : "?"; }
const char *kone_xp_led(int led)
{
    static const char *names[20] = {"Left 1",  "Left 2",  "Left 3",  "Left 4",  "Left 5",  "Left 6",  "Left 7",
                                    "Left 8",  "Left 9",  "Right 1", "Right 2", "Right 3", "Right 4", "Right 5",
                                    "Right 6", "Right 7", "Right 8", "Right 9", "Wheel",   "DPI button"};
    return led >= 0 && led < 20 ? names[led] : "?";
}

#define PRO_OPS(leds)                                                                                                              \
    {firmware,   kone_get_active_profile, kone_set_active_profile, new_profile,  direct_begin, direct_frame, direct_end,           \
     direct_switch, direct_active,        decode_event,            no_label,     leds,         no_label}
const family_ops BURST = PRO_OPS(burst_led), KONE_PRO = PRO_OPS(kone_pro_led), KONE_XP = PRO_OPS(kone_xp_led);

constexpr uint64_t bit(int n) { return 1ull << n; }
constexpr uint64_t OWN = bit(ROCKCAT_EFFECT_FULLY_LIT) | bit(ROCKCAT_EFFECT_BLINKING) | bit(ROCKCAT_EFFECT_BREATHING) |
                         bit(ROCKCAT_EFFECT_HEARTBEAT) | bit(ROCKCAT_EFFECT_COLORWAVE);
constexpr uint64_t DRAWN = bit(ROCKCAT_EFFECT_AIMO) | bit(ROCKCAT_EFFECT_COLOR_FLOW) | MOUSE_MORE_EFFECTS;

#define PRO_CAPS(leds, own)                                                                                                        \
    {ROCKCAT_KIND_MOUSE, "kone-pro", ROCKCAT_TESTED_NO, "", ROCKCAT_HAS_RGB | ROCKCAT_HAS_LED_BRIGHTNESS | ROCKCAT_HAS_DIRECT_LIGHT, \
     PROFILES, 0, 0, leds, 0, 0, 0, 0, {0}, (own) | DRAWN, DRAWN, 1, 11, ROCKCAT_EFFECT_FULLY_LIT}

// all of them on interface 3
const device_desc DEVICES[] = {
    {0x2de6, "ROCCAT Burst Core", &BURST, nullptr, 0x04, PRO_CAPS(1, OWN), nullptr, 150, 3},
    {0x2de1, "ROCCAT Burst Pro", &BURST, nullptr, 0x04, PRO_CAPS(2, OWN), nullptr, 150, 3},
    {0x2c88, "ROCCAT Kone Pro", &KONE_PRO, nullptr, 0x04, PRO_CAPS(2, OWN), nullptr, 150, 3},
    {0x2c8b, "ROCCAT Kone XP", &KONE_XP, nullptr, 0x04, PRO_CAPS(20, OWN | bit(ROCKCAT_EFFECT_OFF)), nullptr, 150, 3},
};

const device_registration reg(DEVICES, sizeof DEVICES / sizeof DEVICES[0]);

// ---- pretend ones. made up from what is written above, so they only prove that the code agrees with itself

struct pro_sim {
    const model &m;
    std::vector<uint8_t> data[PROFILES];
    uint8_t active = 0, select_a = 0, select_b = 0, status = 1;
    std::mutex lock;

    explicit pro_sim(uint16_t pid) : m(model_of(pid))
    {
        const int leds = device_find(ROCKCAT_VID, pid)->caps.led_count;
        for (int p = 0; p < PROFILES; ++p) {
            std::vector<uint8_t> &d = data[p];
            d.assign(m.settings, 0);
            const uint8_t start[] = {REPORT_SETTINGS, m.settings, static_cast<uint8_t>(p), 0x06, 0x06, 0x1f, 0x01};
            std::memcpy(d.data(), start, sizeof start);
            d[0x1d] = 3;
            d[S_EFFECT] = ROCKCAT_EFFECT_COLORWAVE;
            d[S_SPEED] = 6;
            d[S_BRIGHTNESS] = 255;
            for (int i = 0; i < leds; ++i) {
                const uint8_t light[5] = {0x14, 0xff, 0x00, 0x48, 0xff};
                std::memcpy(d.data() + S_LIGHT + i * m.light_stride, light, sizeof light);
            }
            put_checksum(d.data(), d.size());
        }
    }

    int get_feature(uint8_t *buf, size_t len)
    {
        std::vector<uint8_t> out;
        switch (buf[0]) {
        case REPORT_CONTROL:  out = {REPORT_CONTROL, status, 0}; break;
        case 0x05:            out = {0x05, 0x04, active, PROFILES}; break;
        case REPORT_INFO:     out = {REPORT_INFO, 0x09, 104, 0, 0, 0, 0, 0, 0}; break;
        case REPORT_SETTINGS:
            if (select_a >= PROFILES || select_b != SELECT_SETTINGS)
                return ROCKCAT_ERR_IO;
            out = data[select_a];
            break;
        default:              return ROCKCAT_ERR_IO;
        }
        const size_t n = std::min(len, out.size());
        std::memcpy(buf, out.data(), n);
        return static_cast<int>(n);
    }

    int set_feature(const uint8_t *buf, size_t len)
    {
        status = 1;
        switch (buf[0]) {
        case REPORT_CONTROL:
            select_a = buf[1];
            select_b = buf[2];
            return len == 4 ? ROCKCAT_OK : ROCKCAT_ERR_IO;
        case 0x05:
            if (len != 4 || buf[2] >= PROFILES)
                return ROCKCAT_ERR_IO;
            active = buf[2];
            return ROCKCAT_OK;
        case REPORT_SETTINGS:
            if (len != m.settings || buf[S_PROFILE] >= PROFILES)
                return ROCKCAT_ERR_IO;
            if (!checksum_ok(buf, len))
                status = 2;
            else
                data[buf[S_PROFILE]].assign(buf, buf + len);
            return ROCKCAT_OK;
        case REPORT_HOST:  return len == 6 && buf[1] == 6 ? ROCKCAT_OK : ROCKCAT_ERR_IO;
        case REPORT_FRAME: return len == m.frame && buf[1] == m.frame ? ROCKCAT_OK : ROCKCAT_ERR_IO;
        default:           return ROCKCAT_ERR_IO;
        }
    }
};

template <uint16_t PID>
struct door final : transport {
    static pro_sim &shared()
    {
        static pro_sim s(PID);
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
    int read(uint8_t *, size_t, int timeout_ms) override
    {
        transport::sleep_ms(timeout_ms);
        return 0;
    }
    void sleep_ms(int) override {}
};

const sim_registration sim_burst_core({"burst-core", 0x2de6, "ROCCAT Burst Core", 3, [] { return std::unique_ptr<transport>(new door<0x2de6>); }});
const sim_registration sim_burst_pro({"burst-pro", 0x2de1, "ROCCAT Burst Pro", 3, [] { return std::unique_ptr<transport>(new door<0x2de1>); }});
const sim_registration sim_kone_pro({"kone-pro", 0x2c88, "ROCCAT Kone Pro", 3, [] { return std::unique_ptr<transport>(new door<0x2c88>); }});
const sim_registration sim_kone_xp({"kone-xp", 0x2c8b, "ROCCAT Kone XP", 3, [] { return std::unique_ptr<transport>(new door<0x2c8b>); }});

} // namespace
