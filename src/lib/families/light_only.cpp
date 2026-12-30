// devices where only the light is known and nothing can be read back: Elo 7.1 USB, Burst Pro Air, Kone Pro Air, the Turtle Beach KP7
// keypad and the Torch microphone. so what they are set to is kept on the pc, in the config file: one profile with an effect, its speed, a brightness and a
// colour per light. a profile write sends all of it, the engine draws the rest. the bytes are from the controllers OpenRGB has
// for them and nobody here has one, except for the Torch: that one is on the desk and its bytes are Swarms. docs/protocol/light-only.md

#include "../internal.h"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>

namespace {

constexpr int MAX_LEDS = 33;

struct light_state {
    int effect = ROCKCAT_EFFECT_FULLY_LIT, speed = 6, brightness = 255;
    rockcat_color led[MAX_LEDS];
};

uint8_t scaled(uint8_t v, int by) { return static_cast<uint8_t>((v * by + 127) / 255); }

// what a model has to bring along. everything gets called with the device locked
struct model {
    uint16_t pid;
    int (*show)(rockcat_device *dev, const light_state &s); // the kept profile onto the device
    int (*begin)(rockcat_device *dev);
    int (*frame)(rockcat_device *dev, const rockcat_color *colors, int count);
    void (*stop)(rockcat_device *dev); // before the kept profile goes back on, may be nullptr
    int fallback; // the effect while nothing was ever picked
    bool forgets = false; // loses its light without power, so it gets the kept profile again when it shows up
};
const model &model_of(uint16_t pid);

struct light_profile final : rockcat_profile {
    light_state s;

    light_profile(const device_desc *d, int i) : rockcat_profile(d, i)
    {
        s.effect = model_of(d->pid).fallback;
        for (rockcat_color &c : s.led)
            c = rockcat_color{255, 0x00, 0x48, 0xff};
    }

    const rockcat_caps &caps() const { return desc->caps; }
    rockcat_profile *clone() const override { return new light_profile(*this); }
    bool effect_ok(int v) const { return v == caps().carrier_effect || (v >= 0 && v < ROCKCAT_EFFECT_COUNT && ((caps().effects & ~caps().software_effects) >> v & 1)); }

    int read(rockcat_device *) override
    {
        auto number = [&](const char *key, int low, int high, int *out) {
            const std::string v = config_get(desc->pid, 0, key);
            if (!v.empty())
                *out = std::min(std::max(std::atoi(v.c_str()), low), high);
        };
        int e = s.effect;
        number("light_effect", 0, ROCKCAT_EFFECT_COUNT - 1, &e);
        if (effect_ok(e))
            s.effect = e;
        number("light_speed", caps().effect_speed_min, caps().effect_speed_max, &s.speed);
        number("light_brightness", 0, 255, &s.brightness);
        // aarrggbb after aarrggbb
        const std::string v = config_get(desc->pid, 0, "light_colours");
        for (int i = 0; i < caps().led_count && v.size() >= static_cast<size_t>(8 * i + 8); ++i) {
            const unsigned long n = std::strtoul(v.substr(static_cast<size_t>(8 * i), 8).c_str(), nullptr, 16);
            s.led[i] = rockcat_color{static_cast<uint8_t>(n >> 24), static_cast<uint8_t>(n >> 16), static_cast<uint8_t>(n >> 8), static_cast<uint8_t>(n)};
        }
        return ROCKCAT_OK;
    }

    int write(rockcat_device *dev) override
    {
        std::string v;
        for (int i = 0; i < caps().led_count; ++i) {
            char hex[9];
            std::snprintf(hex, sizeof hex, "%02x%02x%02x%02x", s.led[i].a, s.led[i].r, s.led[i].g, s.led[i].b);
            v += hex;
        }
        const struct {
            const char *key;
            std::string value;
        } all[] = {{"light_effect", std::to_string(s.effect)}, {"light_speed", std::to_string(s.speed)},
                   {"light_brightness", std::to_string(s.brightness)}, {"light_colours", v}};
        for (const auto &a : all)
            if (config_get(desc->pid, 0, a.key) != a.value && !config_set(desc->pid, 0, a.key, a.value))
                return ROCKCAT_ERR_IO;
        // always sent, also when nothing changed: the device may have been unplugged since and forgotten it
        const int r = model_of(desc->pid).show(dev, s);
        dev->light_shown = dev->light_shown || r == ROCKCAT_OK;
        return r;
    }

    int set_index(int i) override { return i == 0 ? ROCKCAT_OK : ROCKCAT_ERR_ARGUMENT; }

    // [effect speed brightness], then a r g b per light
    void export_payload(std::vector<uint8_t> &out) const override
    {
        out.insert(out.end(), {static_cast<uint8_t>(s.effect), static_cast<uint8_t>(s.speed), static_cast<uint8_t>(s.brightness)});
        for (int i = 0; i < caps().led_count; ++i)
            out.insert(out.end(), {s.led[i].a, s.led[i].r, s.led[i].g, s.led[i].b});
    }

    int import_payload(const uint8_t *buf, size_t len) override
    {
        if (len != 3 + 4 * static_cast<size_t>(caps().led_count) || !effect_ok(buf[0]) || buf[1] < caps().effect_speed_min || buf[1] > caps().effect_speed_max)
            return ROCKCAT_ERR_ARGUMENT;
        s.effect = buf[0];
        s.speed = buf[1];
        s.brightness = buf[2];
        for (int i = 0; i < caps().led_count; ++i)
            s.led[i] = rockcat_color{buf[3 + 4 * i], buf[4 + 4 * i], buf[5 + 4 * i], buf[6 + 4 * i]};
        return ROCKCAT_OK;
    }

    int get_int(rockcat_setting which, int *value) const override
    {
        if (!value)
            return ROCKCAT_ERR_ARGUMENT;
        switch (which) {
        case ROCKCAT_SET_EFFECT:       *value = s.effect; break;
        case ROCKCAT_SET_EFFECT_SPEED: *value = s.speed; break;
        case ROCKCAT_SET_BRIGHTNESS:   *value = s.brightness; break;
        default:                       return ROCKCAT_ERR_UNSUPPORTED;
        }
        return ROCKCAT_OK;
    }

    int set_int(rockcat_setting which, int value) override
    {
        switch (which) {
        case ROCKCAT_SET_EFFECT:
            if (!effect_ok(value))
                return value >= 0 && value < ROCKCAT_EFFECT_COUNT && ((caps().software_effects >> value) & 1) ? ROCKCAT_ERR_UNSUPPORTED : ROCKCAT_ERR_ARGUMENT;
            s.effect = value;
            return ROCKCAT_OK;
        case ROCKCAT_SET_EFFECT_SPEED:
            if (value < caps().effect_speed_min || value > caps().effect_speed_max)
                return ROCKCAT_ERR_ARGUMENT;
            s.speed = value;
            return ROCKCAT_OK;
        case ROCKCAT_SET_BRIGHTNESS:
            if (value < 0 || value > 255)
                return ROCKCAT_ERR_ARGUMENT;
            s.brightness = value;
            return ROCKCAT_OK;
        default:
            return ROCKCAT_ERR_UNSUPPORTED;
        }
    }

    int get_led(int led, rockcat_color *c, int *enabled) const override
    {
        if (led < 0 || led >= caps().led_count)
            return ROCKCAT_ERR_ARGUMENT;
        if (c)
            *c = s.led[led];
        if (enabled)
            *enabled = s.led[led].a != 0;
        return ROCKCAT_OK;
    }

    int set_led(int led, rockcat_color c, int enabled) override
    {
        if (led < 0 || led >= caps().led_count)
            return ROCKCAT_ERR_ARGUMENT;
        if (!enabled)
            c.a = 0;
        s.led[led] = c;
        return ROCKCAT_OK;
    }
};

// ---- Elo 7.1 USB: output reports of 16 bytes with id ff on interface 3. one colour, nothing else

int elo_send(rockcat_device *dev, std::initializer_list<uint8_t> bytes)
{
    uint8_t rep[16] = {};
    std::copy(bytes.begin(), bytes.end(), rep);
    return dev->io->write(rep, sizeof rep);
}

// said once per open, the way OpenRGB does it: 1, 2, 3, black, 1. what they mean is anybodys guess
int elo_begin(rockcat_device *dev)
{
    if (dev->cal[0])
        return ROCKCAT_OK;
    const std::initializer_list<uint8_t> hello[] = {{0xff, 0x01}, {0xff, 0x02}, {0xff, 0x03, 0x00, 0x01}, {0xff, 0x04}, {0xff, 0x01}};
    for (const auto &h : hello) {
        const int r = elo_send(dev, h);
        if (r < 0)
            return r;
    }
    dev->cal[0] = 1;
    return ROCKCAT_OK;
}

int elo_colour(rockcat_device *dev, const rockcat_color &c, int brightness)
{
    const int by = c.a * brightness / 255;
    const int r = elo_send(dev, {0xff, 0x04, 0x00, 0x00, scaled(c.r, by), scaled(c.g, by), scaled(c.b, by)});
    return r < 0 ? r : ROCKCAT_OK;
}

int elo_frame(rockcat_device *dev, const rockcat_color *colors, int) { return elo_colour(dev, colors[0], 255); }

int elo_show(rockcat_device *dev, const light_state &s)
{
    const int r = elo_begin(dev);
    return r == ROCKCAT_OK ? elo_colour(dev, s.led[0], s.brightness) : r;
}

// ---- Burst Pro Air: feature report 06 of 30 bytes on interface 0, one kind for the mode and one for the colours

int air_mode(rockcat_device *dev, uint8_t mode, int speed, int brightness)
{
    const uint8_t rep[30] = {0x06, 0x01, 0x4c, 0x06, 0x06, mode, static_cast<uint8_t>(speed), static_cast<uint8_t>(brightness), 0x0f};
    return set_raw(dev, rep, sizeof rep, false);
}

int air_frame(rockcat_device *dev, const rockcat_color *colors, int count)
{
    uint8_t rep[30] = {0x06, 0x01, 0x4c, 0x06, 0x14};
    for (int i = 0; i < count; ++i) {
        uint8_t *at = rep + 5 + 5 * i;
        at[0] = static_cast<uint8_t>(i + 1);
        at[1] = 0xff;
        at[2] = scaled(colors[i].r, colors[i].a);
        at[3] = scaled(colors[i].g, colors[i].a);
        at[4] = scaled(colors[i].b, colors[i].a);
    }
    return set_raw(dev, rep, sizeof rep, false);
}

// frames are the colours of the fully lit mode, there is no mode for the pc
int air_begin(rockcat_device *dev) { return air_mode(dev, 1, 6, 255); }

int air_show(rockcat_device *dev, const light_state &s)
{
    const uint8_t mode = s.effect == ROCKCAT_EFFECT_BLINKING ? 2 : s.effect == ROCKCAT_EFFECT_BREATHING ? 3 : s.effect == ROCKCAT_EFFECT_COLORWAVE ? 4 : 1;
    const int r = air_mode(dev, mode, s.speed, s.brightness);
    return r == ROCKCAT_OK ? air_frame(dev, s.led, 4) : r;
}

// ---- Kone Pro Air: output reports without an id, over the dongle (interface 2) or the cable (interface 1)

constexpr uint8_t KPA_PERCENT = 100;

int kpa_light(rockcat_device *dev, bool store, uint8_t mode, int brightness, int speed, const rockcat_color *c)
{
    uint8_t rep[16] = {0x00, 0x10, static_cast<uint8_t>(store ? 0x50 : 0x10), 0x0b, static_cast<uint8_t>(store ? 1 : 0), mode, KPA_PERCENT, KPA_PERCENT,
                       static_cast<uint8_t>(brightness), static_cast<uint8_t>(speed)};
    for (int i = 0; i < 2; ++i) {
        rep[10 + 3 * i] = scaled(c[i].r, c[i].a);
        rep[11 + 3 * i] = scaled(c[i].g, c[i].a);
        rep[12 + 3 * i] = scaled(c[i].b, c[i].a);
    }
    const int r = dev->io->write(rep, sizeof rep);
    return r < 0 ? r : ROCKCAT_OK;
}

int kpa_begin(rockcat_device *) { return ROCKCAT_OK; }
int kpa_frame(rockcat_device *dev, const rockcat_color *colors, int) { return kpa_light(dev, false, 9, KPA_PERCENT, 11, colors); }

// to store something the settings have to be read and sent back first, whatever is in them. a mouse that sleeps doesnt answer,
// then nothing gets written at all
int kpa_show(rockcat_device *dev, const light_state &s)
{
    const uint8_t ask[9] = {0x00, 0x90, 0x00, 0x04, 0x00, 0x18, 0x25, 0x51, 0x32};
    int r = dev->io->write(ask, sizeof ask);
    if (r < 0)
        return r;
    uint8_t in[64] = {};
    bool found = false;
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(1);
    while (!found && std::chrono::steady_clock::now() < until) {
        r = dev->io->read(in, sizeof in, 100);
        if (r < 0)
            return r;
        found = r >= 42 && in[0] == 0x90 && in[2] == 0x26;
    }
    if (!found)
        return ROCKCAT_ERR_BUSY;
    uint8_t back[25] = {0x00, 0x10, 0x50, 0x14, 0x00};
    std::memcpy(back + 5, in + 10, 19);
    back[24] = in[41];
    r = dev->io->write(back, sizeof back);
    if (r < 0)
        return r;
    uint8_t mode = 1;
    switch (s.effect) {
    case ROCKCAT_EFFECT_OFF:       mode = 0; break;
    case ROCKCAT_EFFECT_BREATHING: mode = 2; break;
    case ROCKCAT_EFFECT_HEARTBEAT: mode = 5; break;
    case ROCKCAT_EFFECT_COLORWAVE: mode = 6; break;
    case ROCKCAT_EFFECT_BLINKING:  mode = 8; break;
    default:                       break;
    }
    return kpa_light(dev, true, mode, s.brightness * KPA_PERCENT / 255, s.speed, s.led);
}

// ---- Turtle Beach Command Series KP7: a feature report hands the lights to the pc, then frames as two output reports with id ef on
// interface 4. it goes back to its own colour show when nothing comes for a moment, so the last frame gets repeated

struct kp7_keeper final : rockcat_device::family_extra {
    static constexpr int EVERY_MS = 50;
    rockcat_device *dev;
    std::mutex lock;
    std::condition_variable wake;
    bool stop = false;
    std::vector<uint8_t> last;
    std::thread worker;

    explicit kp7_keeper(rockcat_device *d) : dev(d), worker([this] { run(); }) {}
    ~kp7_keeper() override
    {
        {
            std::lock_guard<std::mutex> g(lock);
            stop = true;
        }
        wake.notify_all();
        worker.join();
    }

    // both halves under the lock, or a repeated one could end up between them
    int send(const std::vector<uint8_t> &rgb)
    {
        constexpr size_t ROOM = 62;
        for (size_t page = 0; page < 2; ++page) {
            uint8_t rep[64] = {0xef, static_cast<uint8_t>(page)};
            const size_t from = page * ROOM;
            std::memcpy(rep + 2, rgb.data() + from, std::min(ROOM, rgb.size() - from));
            const int r = dev->io->write(rep, sizeof rep);
            if (r < 0)
                return r;
        }
        return ROCKCAT_OK;
    }

    int frame(std::vector<uint8_t> rgb)
    {
        std::lock_guard<std::mutex> g(lock);
        last = std::move(rgb);
        return send(last);
    }

    void run()
    {
        std::unique_lock<std::mutex> g(lock);
        while (!stop) {
            wake.wait_for(g, std::chrono::milliseconds(EVERY_MS));
            if (!stop && !last.empty())
                send(last);
        }
    }
};

// the order here is the one a person would read them in, the keypad has its own
constexpr uint8_t KP7_PLACE[MAX_LEDS] = {28, 29, 30, 21, 0,  7,  14, 8,  22, 15, 1,  11, 23, 2,  9,  4, 18,
                                         10, 24, 16, 25, 5,  17, 3,  13, 12, 19, 27, 6,  20, 26, 31, 32};

int kp7_begin(rockcat_device *dev)
{
    const uint8_t enter[5] = {0x0e, 0x00, 0x01, 0x00, 0x00};
    const int r = set_raw(dev, enter, sizeof enter, false);
    if (r == ROCKCAT_OK && !dev->extra)
        dev->extra.reset(new kp7_keeper(dev));
    return r;
}

int kp7_frame(rockcat_device *dev, const rockcat_color *colors, int count)
{
    if (!dev->extra) {
        const int r = kp7_begin(dev);
        if (r != ROCKCAT_OK)
            return r;
    }
    std::vector<uint8_t> rgb(3 * MAX_LEDS);
    for (int i = 0; i < count; ++i) {
        uint8_t *at = rgb.data() + 3 * KP7_PLACE[i];
        at[0] = scaled(colors[i].r, colors[i].a);
        at[1] = scaled(colors[i].g, colors[i].a);
        at[2] = scaled(colors[i].b, colors[i].a);
    }
    return static_cast<kp7_keeper *>(dev->extra.get())->frame(std::move(rgb));
}

void kp7_stop(rockcat_device *dev) { dev->extra.reset(); }
// nothing to put on it: either the engine draws, or it is left alone and does its own thing
int kp7_show(rockcat_device *, const light_state &) { return ROCKCAT_OK; }

// ---- Torch: a usb sound chip (SSS1630) with four registers behind an output report without an id on interface 3. 80 in the
// first one means the rest is for the little controller that does the light: 3 bits what to do, then 7 bits each of r, g and b.
// all zeros lets go of the registers again. Swarm puts an 08 in front, thats just where windows wants a report id

enum torch_mode : uint8_t { TORCH_STATIC = 0, TORCH_BREATHING = 1, TORCH_FRAME = 2, TORCH_ENTER = 4 }; // 3 gives the light back to the mic
constexpr int TORCH_GAP_MS = 100; // Swarm never sends faster than that. frames do, see torch_frame
enum { TORCH_WAIT, TORCH_HALF, TORCH_READ }; // in dev->cal: ms the last report still gets, half a frame in ms, the second that was read in

int torch_send(rockcat_device *dev, int gap, uint8_t a, uint8_t b, uint8_t c, uint8_t d)
{
    auto now = [] { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); };
    const long long wait = dev->side_last_ms + dev->cal[TORCH_WAIT] - now();
    if (dev->side_last_ms && wait > 0)
        dev->io->sleep_ms(static_cast<int>(wait));
    const uint8_t rep[5] = {0x00, a, b, c, d};
    dev->side_last_ms = now();
    dev->cal[TORCH_WAIT] = gap;
    const int r = dev->io->write(rep, sizeof rep);
    return r < 0 ? r : ROCKCAT_OK;
}

int torch_light(rockcat_device *dev, torch_mode mode, const rockcat_color &c, int brightness, int gap = TORCH_GAP_MS)
{
    const int by = c.a * brightness / 255;
    // the last register is also the eeprom control of the chip, its top bit starts an access and the one below makes that a write.
    // the top bit is where the lowest bit of green ends up, so green goes without it. Swarm doesnt care and yolos it
    const int r = scaled(c.r, by) >> 1, g = scaled(c.g, by) >> 1 & 0x7e, b = scaled(c.b, by) >> 1;
    return torch_send(dev, gap, 0x80, static_cast<uint8_t>(mode << 5 | r >> 2), static_cast<uint8_t>(r << 6 | g >> 1), static_cast<uint8_t>(b));
}

int torch_release(rockcat_device *dev, int gap = TORCH_GAP_MS) { return torch_send(dev, gap, 0, 0, 0, 0); }
int torch_begin(rockcat_device *dev) { return torch_light(dev, TORCH_ENTER, rockcat_color{}, 0); }

// the mute button does nothing until the registers are let go of, and nobody knows if theres a next frame. so every frame lets go,
// half the time is for the colour and half for the button. tried on the mic: at 25 a second mute is instant, at 50 it gets slow
int torch_frame(rockcat_device *dev, const rockcat_color *colors, int)
{
    const int second = static_cast<int>(std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
    if (!dev->cal[TORCH_HALF] || dev->cal[TORCH_READ] != second) {
        int fps = 25;
        rockcat_tuning_get(dev->desc->pid, ROCKCAT_TUNING_FPS, &fps, nullptr, nullptr, nullptr);
        dev->cal[TORCH_HALF] = 500 / std::max(fps, 1);
        dev->cal[TORCH_READ] = second;
    }
    const int r = torch_light(dev, TORCH_FRAME, colors[0], 255, dev->cal[TORCH_HALF]);
    return r == ROCKCAT_OK ? torch_release(dev, dev->cal[TORCH_HALF]) : r;
}

int torch_show(rockcat_device *dev, const light_state &s)
{
    int r = torch_begin(dev);
    if (r == ROCKCAT_OK)
        r = torch_light(dev, s.effect == ROCKCAT_EFFECT_BREATHING ? TORCH_BREATHING : TORCH_STATIC, s.led[0], s.effect == ROCKCAT_EFFECT_OFF ? 0 : s.brightness);
    if (r != ROCKCAT_OK)
        return r;
    dev->io->sleep_ms(TORCH_GAP_MS); // a colour that stays gets twice the time
    return torch_release(dev);
}

// theres no room for a speed in there
int torch_takes(int effect, rockcat_setting which) { return which != ROCKCAT_SET_EFFECT_SPEED || effect != ROCKCAT_EFFECT_BREATHING; }

// ----

const model MODELS[] = {
    {0x3a34, elo_show, elo_begin, elo_frame, nullptr, ROCKCAT_EFFECT_FULLY_LIT},
    {0x2ca6, air_show, air_begin, air_frame, nullptr, ROCKCAT_EFFECT_FULLY_LIT},
    {0x2c8e, kpa_show, kpa_begin, kpa_frame, nullptr, ROCKCAT_EFFECT_FULLY_LIT},
    {0x2c92, kpa_show, kpa_begin, kpa_frame, nullptr, ROCKCAT_EFFECT_FULLY_LIT},
    {0x503a, kp7_show, kp7_begin, kp7_frame, kp7_stop, ROCKCAT_EFFECT_COLORWAVE},
    {0x3a56, torch_show, torch_begin, torch_frame, nullptr, ROCKCAT_EFFECT_FULLY_LIT, true},
};

const model &model_of(uint16_t pid)
{
    for (const model &m : MODELS)
        if (m.pid == pid)
            return m;
    return MODELS[0];
}

rockcat_profile *new_profile(const device_desc *desc, int index) { return new light_profile(desc, index); }

// none of them is known to say its version
int firmware(rockcat_device *dev, char *buf, size_t len)
{
    std::snprintf(buf, len, "%x.%02x", dev->info.release >> 8, dev->info.release & 0xff);
    return ROCKCAT_OK;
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

// remembered while the pc draws, in the config file: "direct off" on the command line is another program than the "direct" before it, and an
// engine that got killed left its last frame behind. giving back something nobody took would put the kept profile over whatever the
// device shows, and the engine gives back every time it finds out that it has nothing to draw
int direct_begin(rockcat_device *dev)
{
    const uint16_t pid = dev->desc->pid;
    const int r = model_of(pid).begin(dev);
    if (r == ROCKCAT_OK && config_get(pid, 0, "light_taken").empty())
        config_set(pid, 0, "light_taken", "1");
    return r;
}

int direct_frame(rockcat_device *dev, const rockcat_color *colors, int count)
{
    if (!colors || count != dev->desc->caps.led_count)
        return ROCKCAT_ERR_ARGUMENT;
    return model_of(dev->desc->pid).frame(dev, colors, count);
}

int direct_end(rockcat_device *dev)
{
    const model &m = model_of(dev->desc->pid);
    if (m.stop)
        m.stop(dev);
    // the engine comes by here right after it opened a device it has nothing to draw on. once per opening is enough for one that
    // forgets, and only if somebody ever picked something
    const bool again = m.forgets && !dev->light_shown && !config_get(m.pid, 0, "light_colours").empty();
    if (config_get(m.pid, 0, "light_taken").empty() && !again)
        return ROCKCAT_OK;
    light_profile p(dev->desc, 0);
    p.read(dev);
    const int r = m.show(dev, p.s);
    if (r == ROCKCAT_OK) {
        dev->light_shown = true;
        if (!config_get(m.pid, 0, "light_taken").empty())
            config_set(m.pid, 0, "light_taken", "");
    }
    return r;
}

int direct_switch(rockcat_device *dev, bool on) { return on ? direct_begin(dev) : direct_end(dev); }
int direct_active(rockcat_device *) { return 1; }
bool decode_event(const uint8_t *, int, rockcat_event *) { return false; }
const char *no_label(int) { return "?"; }

const char *elo_led(int led) { return led == 0 ? "Headset" : "?"; }
const char *torch_led(int led) { return led == 0 ? "Logo" : "?"; }
const char *air_led(int led)
{
    static const char *names[4] = {"Wheel", "Logo", "Left button", "Right button"};
    return led >= 0 && led < 4 ? names[led] : "?";
}
const char *kpa_led(int led) { return led == 0 ? "Left button" : led == 1 ? "Right button" : "?"; }
const char *kp7_led(int led)
{
    static const char *names[MAX_LEDS] = {
        "Num Lock light", "Shift mode light", "Shift mode", "F13",    "F14",    "F15",    "Profile", "Num Lock", "Num /",  "Num *",          "Num -",
        "Mode 1",         "Num 7",            "Num 8",      "Num 9",  "Num +",  "Mode 2", "Num 4",   "Num 5",    "Num 6",  "Num + (bottom)", "Mode 3",
        "Num 1",          "Num 2",            "Num 3",      "Num Enter", "Mode 4", "Num 0", "Num .",  "Num Enter (bottom)", "Space", "Wrist rest 1", "Wrist rest 2"};
    return led >= 0 && led < MAX_LEDS ? names[led] : "?";
}

#define LIGHT_OPS(leds)                                                                                                            \
    {firmware, get_active, set_active, new_profile, direct_begin, direct_frame, direct_end, direct_switch, direct_active, decode_event, \
     no_label, leds, no_label}
const family_ops ELO = LIGHT_OPS(elo_led), AIR = LIGHT_OPS(air_led), KPA = LIGHT_OPS(kpa_led), KP7 = LIGHT_OPS(kp7_led);
const family_ops TORCH = [] {
    family_ops f{firmware,      get_active,   set_active, new_profile, direct_begin, direct_frame, direct_end, direct_switch,
                 direct_active, decode_event, no_label,   torch_led,   no_label,     nullptr,      nullptr,    nullptr,
                 nullptr,       nullptr,      torch_takes};
    f.fps_min = 5;
    f.fps_max = 100;
    f.fps = 25;
    return f;
}();

constexpr uint64_t bit(int n) { return 1ull << n; }
constexpr uint64_t DRAWN = bit(ROCKCAT_EFFECT_AIMO) | bit(ROCKCAT_EFFECT_COLOR_FLOW) | MOUSE_MORE_EFFECTS;
constexpr uint64_t LIT = bit(ROCKCAT_EFFECT_FULLY_LIT), BLINK = bit(ROCKCAT_EFFECT_BLINKING), BREATHE = bit(ROCKCAT_EFFECT_BREATHING),
                   HEART = bit(ROCKCAT_EFFECT_HEARTBEAT), CWAVE = bit(ROCKCAT_EFFECT_COLORWAVE), OFF = bit(ROCKCAT_EFFECT_OFF);

#define LIGHT_CAPS(tested, firmware, kind, leds, own, drawn)                                                                                        \
    {kind, "light-only", tested, firmware, ROCKCAT_HAS_RGB | ROCKCAT_HAS_LED_BRIGHTNESS | ROCKCAT_HAS_DIRECT_LIGHT, 1, 0, 0, leds, \
     0, 0, 0, 0, {0}, (own) | (drawn), drawn, 1, 11, ROCKCAT_EFFECT_FULLY_LIT}

const device_desc DEVICES[] = {
    {0x3a34, "ROCCAT Elo 7.1 USB", &ELO, nullptr, 0xff, LIGHT_CAPS(ROCKCAT_TESTED_NO, "", ROCKCAT_KIND_HEADSET, 1, LIT, DRAWN | BLINK | BREATHE | HEART), nullptr, 150, 3},
    {0x2ca6, "ROCCAT Burst Pro Air", &AIR, nullptr, 0x06, LIGHT_CAPS(ROCKCAT_TESTED_NO, "", ROCKCAT_KIND_MOUSE, 4, LIT | BLINK | BREATHE | CWAVE, DRAWN | HEART), nullptr, 150, 0},
    {0x2c8e, "ROCCAT Kone Pro Air", &KPA, nullptr, 0, LIGHT_CAPS(ROCKCAT_TESTED_NO, "", ROCKCAT_KIND_MOUSE, 2, OFF | LIT | BLINK | BREATHE | HEART | CWAVE, DRAWN), nullptr, 150, 2},
    {0x2c92, "ROCCAT Kone Pro Air", &KPA, nullptr, 0, LIGHT_CAPS(ROCKCAT_TESTED_NO, "", ROCKCAT_KIND_MOUSE, 2, OFF | LIT | BLINK | BREATHE | HEART | CWAVE, DRAWN), nullptr, 150, 1},
    // a keypad really. colour wave is what it does when nobody tells it anything, everything else has to come from the pc
    {0x503a, "Turtle Beach Command Series KP7", &KP7, nullptr, 0xef, LIGHT_CAPS(ROCKCAT_TESTED_NO, "", ROCKCAT_KIND_PAD, MAX_LEDS, CWAVE, DRAWN | LIT | BLINK | BREATHE | HEART),
     nullptr, 150, 4, false, false, false, nullptr, -1, ROCKCAT_VID_TURTLE_BEACH},
    // a microphone, the closest kind there is. no strobe, it gets a new colour ten times a second at best. no AIMO, the engine only draws
    // that for the Kones and everybody else gets black
    {0x3a56, "ROCCAT Torch", &TORCH, nullptr, 0,
     LIGHT_CAPS(ROCKCAT_TESTED_HARDWARE, "1.00", ROCKCAT_KIND_HEADSET, 1, OFF | LIT | BREATHE, (DRAWN & ~(bit(ROCKCAT_EFFECT_STROBE) | bit(ROCKCAT_EFFECT_AIMO))) | BLINK | HEART), nullptr, 150, 3},
};
const device_registration reg(DEVICES, sizeof DEVICES / sizeof DEVICES[0]);

// pretend ones: they take what has the right shape and answer nothing, only the Kone Pro Air has something to say
template <uint16_t PID>
struct light_sim final : transport {
    bool asked = false;
    int get_feature(uint8_t *, size_t) override { return ROCKCAT_ERR_IO; }
    int set_feature(const uint8_t *buf, size_t len) override
    {
        const bool ok = PID == 0x2ca6 ? buf[0] == 0x06 && len == 30 && (buf[4] == 0x06 || buf[4] == 0x14) : PID == 0x503a && buf[0] == 0x0e && len == 5;
        return ok ? ROCKCAT_OK : ROCKCAT_ERR_IO;
    }
    int write(const uint8_t *buf, size_t len) override
    {
        if (PID == 0x3a34)
            return buf[0] == 0xff && len == 16 ? ROCKCAT_OK : ROCKCAT_ERR_IO;
        if (PID == 0x503a)
            return buf[0] == 0xef && buf[1] < 2 && len == 64 ? ROCKCAT_OK : ROCKCAT_ERR_IO;
        if (PID == 0x3a56) // the top bit of the last one is the eeprom, nothing may ever set that
            return buf[0] == 0 && len == 5 && (buf[1] == 0x80 || buf[1] == 0) && !(buf[4] & 0x80) ? ROCKCAT_OK : ROCKCAT_ERR_IO;
        if (PID != 0x2c8e || buf[0] != 0)
            return ROCKCAT_ERR_IO;
        asked = asked || (buf[1] == 0x90 && len == 9);
        return buf[1] == 0x90 || (buf[1] == 0x10 && (len == 16 || len == 25)) ? ROCKCAT_OK : ROCKCAT_ERR_IO;
    }
    int read(uint8_t *buf, size_t len, int timeout_ms) override
    {
        if (asked && len >= 42) {
            asked = false;
            for (int i = 0; i < 42; ++i)
                buf[i] = static_cast<uint8_t>(i);
            buf[0] = 0x90;
            buf[2] = 0x26;
            return 42;
        }
        transport::sleep_ms(timeout_ms);
        return 0;
    }
    void sleep_ms(int) override {}
};
const sim_registration sim_elo({"elo-usb", 0x3a34, "ROCCAT Elo 7.1 USB", 3, [] { return std::unique_ptr<transport>(new light_sim<0x3a34>); }});
const sim_registration sim_air({"burst-pro-air", 0x2ca6, "ROCCAT Burst Pro Air", 0, [] { return std::unique_ptr<transport>(new light_sim<0x2ca6>); }});
const sim_registration sim_kpa({"kone-pro-air", 0x2c8e, "ROCCAT Kone Pro Air", 2, [] { return std::unique_ptr<transport>(new light_sim<0x2c8e>); }});
const sim_registration sim_kp7({"kp7", 0x503a, "Turtle Beach Command Series KP7", 4, [] { return std::unique_ptr<transport>(new light_sim<0x503a>); }});
const sim_registration sim_torch({"torch", 0x3a56, "ROCCAT Torch", 3, [] { return std::unique_ptr<transport>(new light_sim<0x3a56>); }});

} // namespace
