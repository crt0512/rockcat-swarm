// runs one fixed session against the pretend mouse and against a recording of that same session
// if the library ever sends a different byte than it did when the recording was made, this goes red
// the session exists twice, once through the old struct api and once through the profile api, and both have to
// produce the exact same traffic. thats the proof that moving to the new api changed nothing on the wire
//   rockcat-test-replay check FILE    the test
//   rockcat-test-replay parse FILE    only checks that the file is a readable recording
//   rockcat-test-replay diverge FILE  makes sure a replay actually notices when the code goes off script
//   rockcat-test-replay profile       the profile api against the pretend mouse, no recording involved
//   rockcat-test-replay events        input reports turned into events
//   rockcat-test-replay render [FILE] every effect rendered, compared with FILE or printed if there is none
//   rockcat-test-replay ryos-mk       the older Ryos boards against their pretend selves
//   rockcat-test-replay regen FILE    rewrites the recording. only do that when the traffic was MEANT to change

#include "internal.h"
#include "host_keys.h"
#include "lcd.h"
#include "kb_effects.h"
#include "kb_font.h"
#include "kb_gif.h"
#include "kb_lua.h"
#include "keyboards.h"
#include "sim_kone.h"
#include "sim_ryos.h"

#include <array>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <map>
#include <vector>

#include <sys/stat.h>
#include <unistd.h>

static std::string g_log;

static void note(const char *what, int r)
{
    g_log += what;
    g_log += '=';
    g_log += std::to_string(r);
    g_log += '\n';
}

static void note_bytes(const char *what, const void *data, size_t len)
{
    char tmp[4];
    g_log += what;
    g_log += ':';
    for (size_t i = 0; i < len; ++i) {
        std::snprintf(tmp, sizeof tmp, "%02x", static_cast<const uint8_t *>(data)[i]);
        g_log += tmp;
    }
    g_log += '\n';
}

static rockcat_macro test_macro()
{
    rockcat_macro m;
    std::memset(&m, 0, sizeof m);
    m.profile = 1;
    m.button = 8;
    m.loop = 1;
    m.mode = ROCKCAT_MACRO_ON_PRESS;
    std::snprintf(m.set_name, sizeof m.set_name, "test set");
    std::snprintf(m.name, sizeof m.name, "gg");
    m.count = 4;
    m.keys[0] = rockcat_keystroke{0x0a, ROCKCAT_KEY_PRESS, 20};
    m.keys[1] = rockcat_keystroke{0x0a, ROCKCAT_KEY_RELEASE, 20};
    m.keys[2] = rockcat_keystroke{0x0a, ROCKCAT_KEY_PRESS, 20};
    m.keys[3] = rockcat_keystroke{0x0a, ROCKCAT_KEY_RELEASE, 0};
    return m;
}

static void test_colors(rockcat_color colors[ROCKCAT_LED_COUNT])
{
    for (int i = 0; i < ROCKCAT_LED_COUNT; ++i)
        colors[i] = rockcat_color{200, static_cast<uint8_t>(i * 23), 255, static_cast<uint8_t>(255 - i * 23)};
}

// touches every kind of transfer the library knows: plain reads, select + read, writes with a status wait, chunked macros
static std::string session_old(rockcat_device *dev)
{
    g_log.clear();
    char fw[16] = "";
    note("firmware", rockcat_get_firmware_version(dev, fw, sizeof fw));
    g_log += fw;
    g_log += '\n';

    uint8_t active = 0xff, count = 0;
    note("active", rockcat_get_active_profile(dev, &active, &count));
    note_bytes("active", &active, 1);

    rockcat_settings s[ROCKCAT_PROFILE_COUNT];
    rockcat_buttons b[ROCKCAT_PROFILE_COUNT];
    for (uint8_t p = 0; p < ROCKCAT_PROFILE_COUNT; ++p) {
        note("settings", rockcat_read_settings(dev, p, &s[p]));
        note_bytes("settings", s[p].raw, sizeof s[p].raw);
        note("buttons", rockcat_read_buttons(dev, p, &b[p]));
        note_bytes("buttons", &b[p], sizeof b[p]);
    }

    s[1].dpi_x[0] = s[1].dpi_y[0] = 1200;
    s[1].dpi_active = 0;
    s[1].leds[ROCKCAT_LED_WHEEL] = rockcat_color{255, 255, 0, 0};
    s[1].effect = ROCKCAT_EFFECT_BREATHING;
    note("write settings", rockcat_write_settings(dev, &s[1]));
    note("settings again", rockcat_read_settings(dev, 1, &s[1]));
    note_bytes("settings again", s[1].raw, sizeof s[1].raw);
    note("buttons again", rockcat_read_buttons(dev, 1, &b[1]));

    note("activate", rockcat_set_active_profile(dev, 1));
    note("active", rockcat_get_active_profile(dev, &active, &count));
    note_bytes("active", &active, 1);

    b[1].buttons[8] = rockcat_button{0x40, 0x04, 0x01};
    note("write buttons", rockcat_write_buttons(dev, &b[1]));
    note("settings once more", rockcat_read_settings(dev, 1, &s[1]));
    note("buttons once more", rockcat_read_buttons(dev, 1, &b[1]));
    note_bytes("buttons once more", &b[1], sizeof b[1]);

    static rockcat_macro m, mback;
    m = test_macro();
    note("write macro", rockcat_write_macro(dev, &m));
    note("macro again", rockcat_read_macro(dev, 1, 8, &mback));
    note_bytes("macro again", &mback, offsetof(rockcat_macro, keys) + 4 * sizeof(rockcat_keystroke));

    rockcat_tdcu t;
    note("tdcu", rockcat_read_tdcu(dev, &t));
    note_bytes("tdcu", &t, sizeof t);

    rockcat_color colors[ROCKCAT_LED_COUNT];
    test_colors(colors);
    note("direct on", rockcat_set_direct_lighting(dev, 1));
    note("direct colors", rockcat_set_direct_colors(dev, colors));
    note("direct off", rockcat_set_direct_lighting(dev, 0));
    return g_log;
}

// the same session, step for step, through the profile api
static std::string session_new(rockcat_device *dev)
{
    g_log.clear();
    char fw[16] = "";
    note("firmware", rockcat_get_firmware_version(dev, fw, sizeof fw));
    g_log += fw;
    g_log += '\n';

    uint8_t active = 0xff, count = 0;
    note("active", rockcat_get_active_profile(dev, &active, &count));
    note_bytes("active", &active, 1);

    rockcat_profile *p[ROCKCAT_PROFILE_COUNT] = {};
    for (int i = 0; i < ROCKCAT_PROFILE_COUNT; ++i) {
        note("read", rockcat_profile_read(dev, i, &p[i]));
        int x = 0, y = 0, on = 0;
        note("dpi", p[i] ? rockcat_profile_get_dpi(p[i], 0, &x, &y, &on) : -1);
        note("dpi x", x);
    }
    if (!p[1])
        return g_log;

    note("set dpi", rockcat_profile_set_dpi(p[1], 0, 1200, 1200, 1));
    note("set active level", rockcat_profile_set_int(p[1], ROCKCAT_SET_DPI_ACTIVE, 0));
    note("set led", rockcat_profile_set_led(p[1], ROCKCAT_LED_WHEEL, rockcat_color{255, 255, 0, 0}, 1));
    note("set effect", rockcat_profile_set_int(p[1], ROCKCAT_SET_EFFECT, ROCKCAT_EFFECT_BREATHING));
    note("write settings", rockcat_profile_write(dev, p[1]));
    rockcat_profile *again = nullptr;
    note("read again", rockcat_profile_read(dev, 1, &again));
    int x = 0, effect = 0;
    rockcat_color wheel{};
    note("dpi", again ? rockcat_profile_get_dpi(again, 0, &x, nullptr, nullptr) : -1);
    note("dpi x", x);
    note("effect", again ? rockcat_profile_get_int(again, ROCKCAT_SET_EFFECT, &effect) : -1);
    note("effect is", effect);
    note("led", again ? rockcat_profile_get_led(again, ROCKCAT_LED_WHEEL, &wheel, nullptr) : -1);
    note_bytes("led", &wheel, sizeof wheel);

    note("activate", rockcat_set_active_profile(dev, 1));
    note("active", rockcat_get_active_profile(dev, &active, &count));
    note_bytes("active", &active, 1);

    rockcat_assignment a{0x40, 0x04, 0x01};
    note("set input", again ? rockcat_profile_set_input(again, 0, 8, &a) : -1);
    note("write buttons", again ? rockcat_profile_write(dev, again) : -1);
    rockcat_profile *once_more = nullptr;
    note("read once more", rockcat_profile_read(dev, 1, &once_more));
    rockcat_assignment aback{};
    note("input", once_more ? rockcat_profile_get_input(once_more, 0, 8, &aback) : -1);
    note_bytes("input", &aback, sizeof aback);

    static rockcat_macro m, mback;
    m = test_macro();
    note("set macro", once_more ? rockcat_profile_set_macro(once_more, 0, 8, &m) : -1);
    note("write macro", once_more ? rockcat_profile_write(dev, once_more) : -1);
    note("macro again", once_more ? rockcat_profile_get_macro(dev, once_more, 0, 8, &mback) : -1);
    note_bytes("macro again", &mback, offsetof(rockcat_macro, keys) + 4 * sizeof(rockcat_keystroke));

    rockcat_tdcu t;
    note("tdcu", rockcat_read_tdcu(dev, &t));
    note_bytes("tdcu", &t, sizeof t);

    rockcat_color colors[ROCKCAT_LED_COUNT];
    test_colors(colors);
    note("direct on", rockcat_direct_begin(dev));
    note("direct colors", rockcat_direct_frame(dev, colors, ROCKCAT_LED_COUNT));
    note("direct off", rockcat_direct_end(dev));

    for (rockcat_profile *q : p)
        rockcat_profile_free(q);
    rockcat_profile_free(again);
    rockcat_profile_free(once_more);
    return g_log;
}

static rockcat_device_info sim_info()
{
    rockcat_device_info info;
    std::memset(&info, 0, sizeof info);
    info.vendor_id = ROCKCAT_VID;
    info.product_id = ROCKCAT_PID_KONE_AIMO_REMASTERED;
    info.release = 0x0105;
    std::snprintf(info.name, sizeof info.name, "ROCCAT Kone AIMO Remastered (simulated)");
    return info;
}

static int fail(const char *what)
{
    std::fprintf(stderr, "test_replay: %s\n", what);
    return 1;
}

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                          \
        }                                                                        \
    } while (0)

// things about the profile api that a recording cant show: what does NOT get sent, what gets refused, what survives
static int profile_checks()
{
    int failures = 0;
    kone_sim *sim = new kone_sim;
    rockcat_device *dev = device_from_transport(std::unique_ptr<transport>(sim), sim_info());
    const rockcat_caps *caps = rockcat_get_caps(dev);
    CHECK(caps && caps->kind == ROCKCAT_KIND_MOUSE && caps->profile_count == 5 && caps->led_count == 11);
    CHECK(caps && caps->input_count == 12 && caps->layer_count == 2);
    CHECK(std::strcmp(rockcat_input_label(caps, 0), "Left button") == 0 && std::strcmp(rockcat_input_label(caps, 12), "?") == 0);

    rockcat_profile *p = nullptr;
    CHECK(rockcat_profile_read(dev, 5, &p) == ROCKCAT_ERR_ARGUMENT && !p);
    CHECK(rockcat_profile_read(dev, 2, &p) == ROCKCAT_OK && p && rockcat_profile_index(p) == 2);
    if (!p)
        return 1;

    // writing a profile nobody touched sends nothing at all
    std::memset(sim->sets, 0, sizeof sim->sets);
    CHECK(rockcat_profile_write(dev, p) == ROCKCAT_OK);
    CHECK(sim->sets[0x06] == 0 && sim->sets[0x07] == 0 && sim->sets[0x08] == 0);

    // out of range gets refused and doesnt count as a change
    CHECK(rockcat_profile_set_dpi(p, 5, 800, 800, 1) == ROCKCAT_ERR_ARGUMENT);
    CHECK(rockcat_profile_set_dpi(p, 0, 50, 800, 1) == ROCKCAT_ERR_ARGUMENT);
    CHECK(rockcat_profile_set_dpi(p, 0, 800, 16050, 1) == ROCKCAT_ERR_ARGUMENT);
    CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_POLLING_HZ, 333) == ROCKCAT_ERR_ARGUMENT);
    CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_EFFECT, 11) == ROCKCAT_ERR_ARGUMENT);
    CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_COLOR_THEME, 10) == ROCKCAT_ERR_ARGUMENT);
    CHECK(rockcat_profile_set_led(p, 11, rockcat_color{255, 1, 2, 3}, 1) == ROCKCAT_ERR_ARGUMENT);
    rockcat_assignment a{ROCKCAT_BT_MUTE, 0, 0};
    CHECK(rockcat_profile_set_input(p, 2, 0, &a) == ROCKCAT_ERR_ARGUMENT);
    CHECK(rockcat_profile_set_input(p, 0, 12, &a) == ROCKCAT_ERR_ARGUMENT);
    CHECK(rockcat_profile_write(dev, p) == ROCKCAT_OK);
    CHECK(sim->sets[0x06] == 0 && sim->sets[0x07] == 0);

    // a settings change sends the settings report and leaves the buttons alone, and the other way around
    CHECK(rockcat_profile_set_dpi(p, 3, 3275, 1649, 0) == ROCKCAT_OK);
    CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_POLLING_HZ, 500) == ROCKCAT_OK);
    CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_COLOR_THEME, 4) == ROCKCAT_OK);
    CHECK(rockcat_profile_write(dev, p) == ROCKCAT_OK);
    CHECK(sim->sets[0x06] == 1 && sim->sets[0x07] == 0);
    CHECK(rockcat_profile_set_input(p, 1, 3, &a) == ROCKCAT_OK);
    CHECK(rockcat_profile_write(dev, p) == ROCKCAT_OK);
    CHECK(sim->sets[0x06] == 1 && sim->sets[0x07] == 1);
    // a clone is its own thing: changing it changes nothing on the original and nothing on the mouse
    rockcat_profile *copy = rockcat_profile_clone(p);
    CHECK(copy && rockcat_profile_set_int(copy, ROCKCAT_SET_BRIGHTNESS, 7) == ROCKCAT_OK);
    int bright = 0;
    CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_BRIGHTNESS, &bright) == ROCKCAT_OK && bright == 255);
    CHECK(rockcat_profile_write(dev, p) == ROCKCAT_OK && sim->sets[0x06] == 1);
    rockcat_profile_free(copy);
    rockcat_profile_free(p);

    // what the mouse has now: our changes in, the bytes we have no name for exactly as they were
    const uint8_t *raw = sim->settings[2];
    CHECK(raw[0x1c] == 0x5a && raw[0x78] == 0xa2);
    CHECK(raw[0x1a] == ROCKCAT_POLLING_500HZ && raw[0x74] == 0x84);
    CHECK(sim->buttons[2][3 + 3 * 15] == ROCKCAT_BT_MUTE);
    CHECK(rockcat_profile_read(dev, 2, &p) == ROCKCAT_OK);
    int x = 0, y = 0, on = 1, hz = 0, theme = 0;
    CHECK(rockcat_profile_get_dpi(p, 3, &x, &y, &on) == ROCKCAT_OK && x == 3250 && y == 1600 && on == 0);
    CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_POLLING_HZ, &hz) == ROCKCAT_OK && hz == 500);
    CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_COLOR_THEME, &theme) == ROCKCAT_OK && theme == 4);

    // backup of profile 3, restored into slot 5: everything gets sent, to the new slot, unknown bytes included
    uint8_t blob[512];
    int n = rockcat_profile_export(p, nullptr, 0);
    CHECK(n > 0 && n <= static_cast<int>(sizeof blob) && rockcat_profile_export(p, blob, sizeof blob) == n);
    rockcat_profile *q = nullptr;
    CHECK(rockcat_profile_import(dev, blob, static_cast<size_t>(n), &q) == ROCKCAT_OK && q);
    CHECK(q && rockcat_profile_set_index(q, 4) == ROCKCAT_OK);
    std::memset(sim->sets, 0, sizeof sim->sets);
    CHECK(q && rockcat_profile_write(dev, q) == ROCKCAT_OK);
    CHECK(sim->sets[0x06] == 1 && sim->sets[0x07] == 1);
    CHECK(sim->settings[4][0x02] == 4 && sim->settings[4][0x1c] == 0x5a && sim->settings[4][0x78] == 0xa2 && sim->settings[4][0x74] == 0x84);
    CHECK(sim->buttons[4][2] == 4 && sim->buttons[4][3 + 3 * 15] == ROCKCAT_BT_MUTE);
    blob[5] ^= 0xff; // now it claims to be from some other model
    rockcat_profile *wrong = nullptr;
    CHECK(rockcat_profile_import(dev, blob, static_cast<size_t>(n), &wrong) == ROCKCAT_ERR_ARGUMENT && !wrong);
    rockcat_profile_free(p);
    rockcat_profile_free(q);

    // a device thats not in the table (opened raw) has no caps and no profiles, but doesnt crash either
    rockcat_device_info unknown = sim_info();
    unknown.product_id = 0x1234;
    rockcat_device *raw_dev = device_from_transport(std::unique_ptr<transport>(new kone_sim), unknown);
    CHECK(rockcat_get_caps(raw_dev) == nullptr);
    CHECK(rockcat_profile_read(raw_dev, 0, &p) == ROCKCAT_ERR_UNSUPPORTED);
    CHECK(rockcat_direct_begin(raw_dev) == ROCKCAT_ERR_UNSUPPORTED);
    rockcat_close(raw_dev);
    rockcat_close(dev);
    return failures ? 1 : 0;
}

// every effect at a handful of moments, as text. compared against tests/render_golden.txt so the effects keep looking
// the way they did (the numbers in there came out of the renderer as upstream wrote it, before it learned about other devices)
static int render_check(const char *golden)
{
    std::string got;
    rockcat_device *dev = device_from_transport(std::unique_ptr<transport>(new kone_sim), sim_info());
    for (int profile : {0, 3}) {
        rockcat_profile *p = nullptr;
        if (rockcat_profile_read(dev, profile, &p) != ROCKCAT_OK)
            return fail("cant read a profile from the simulated mouse");
        unsigned mask = profile ? 0x5b7 : 0x7ff;
        for (int led = 0; led < ROCKCAT_LED_COUNT; ++led) {
            rockcat_color c{};
            rockcat_profile_get_led(p, led, &c, nullptr);
            rockcat_profile_set_led(p, led, c, (mask >> led) & 1);
        }
        rockcat_profile_set_int(p, ROCKCAT_SET_EFFECT_SPEED, profile ? 9 : 6);
        rockcat_profile_set_int(p, ROCKCAT_SET_BRIGHTNESS, profile ? 140 : 255);
        rockcat_profile_set_int(p, ROCKCAT_SET_COLOR_THEME, profile ? 7 : 0);
        for (int effect = 0; effect <= ROCKCAT_EFFECT_COLORWAVE; ++effect)
            for (double t : {0.0, 0.37, 1.9, 12.25})
                for (double activity : {0.0, 0.6}) {
                    rockcat_color out[ROCKCAT_LED_COUNT];
                    if (rockcat_profile_render(p, effect, t, activity, out, ROCKCAT_LED_COUNT) != ROCKCAT_LED_COUNT)
                        return fail("render didnt return 11 leds");
                    char line[160];
                    std::snprintf(line, sizeof line, "p%d e%02d t%.2f a%.1f:", profile, effect, t, activity);
                    got += line;
                    for (const rockcat_color &c : out) {
                        std::snprintf(line, sizeof line, " %02x%02x%02x%02x", c.a, c.r, c.g, c.b);
                        got += line;
                    }
                    got += '\n';
                }
        rockcat_profile_free(p);
    }
    rockcat_close(dev);
    if (!golden) {
        std::fputs(got.c_str(), stdout);
        return 0;
    }
    std::string want;
    if (FILE *f = std::fopen(golden, "rb")) {
        char buf[4096];
        size_t n;
        while ((n = std::fread(buf, 1, sizeof buf, f)) > 0)
            want.append(buf, n);
        std::fclose(f);
    }
    return want == got ? 0 : fail("the effects render differently than they used to. if that was the plan: rockcat-test-replay render > tests/render_golden.txt");
}

// input reports as the engine comments document them, fed through the simulated mouse
static int event_checks()
{
    int failures = 0;
    kone_sim *sim = new kone_sim;
    rockcat_device *dev = device_from_transport(std::unique_ptr<transport>(sim), sim_info());
    sim->inputs = {{0x01, 0x03, 0x10, 0x00},       // mouse report, left + right down
                   {0x03, 0x00, 0xee, 0x02, 0x00}, // Easy-Shift pressed
                   {0x03, 0x00, 0xee, 0x00, 0x00}, // and released
                   {0x03, 0x00, 0xf2, 0x02, 0x00}, // host action 2 (brightness down) pressed
                   {0x03, 0x00, 0xf2, 0x02, 0x01}, // released
                   {0x03, 0x00, 0xb0, 0x01, 0x00}, // something changed on the device
                   {0x03, 0x00, 0xef, 0x00, 0x00}, // the one 0x03 report that means nothing
                   {0x07, 0x00}};                  // not an event at all
    rockcat_event ev;
    CHECK(rockcat_poll_event(dev, &ev, 10) == 1 && ev.type == ROCKCAT_EVENT_ACTIVITY && ev.value == 0x03);
    CHECK(rockcat_poll_event(dev, &ev, 10) == 1 && ev.type == ROCKCAT_EVENT_EASYSHIFT && ev.pressed == 1);
    CHECK(rockcat_poll_event(dev, &ev, 10) == 1 && ev.type == ROCKCAT_EVENT_EASYSHIFT && ev.pressed == 0);
    CHECK(rockcat_poll_event(dev, &ev, 10) == 1 && ev.type == ROCKCAT_EVENT_HOST_ACTION && ev.value == 2 && ev.pressed == 1);
    CHECK(rockcat_poll_event(dev, &ev, 10) == 1 && ev.type == ROCKCAT_EVENT_HOST_ACTION && ev.value == 2 && ev.pressed == 0);
    CHECK(rockcat_poll_event(dev, &ev, 10) == 1 && ev.type == ROCKCAT_EVENT_CHANGED);
    CHECK(rockcat_poll_event(dev, &ev, 10) == 1 && ev.type == ROCKCAT_EVENT_NONE);
    CHECK(rockcat_poll_event(dev, &ev, 10) == 1 && ev.type == ROCKCAT_EVENT_NONE);
    CHECK(rockcat_poll_event(dev, &ev, 10) == 0 && ev.type == ROCKCAT_EVENT_NONE);
    rockcat_close(dev);
    return failures ? 1 : 0;
}

// what a real Ryos MK FX sent when its owner held Caps Lock (Easy-Shift) and then the middle thumb key (open driver)
static int ryos_event_checks()
{
    int failures = 0;
    kone_sim *sim = new kone_sim;
    rockcat_device_info info = sim_info();
    info.product_id = ROCKCAT_PID_RYOS_MK_FX;
    rockcat_device *dev = device_from_transport(std::unique_ptr<transport>(sim), info);
    sim->inputs = {{0x03, 0x00, 0x0a, 0xff, 0x00}, {0x03, 0x00, 0xfd, 0x01, 0x00}, {0x03, 0x00, 0x0a, 0xff, 0x01},
                   {0x03, 0x00, 0xfd, 0x00, 0x00}, {0x03, 0x00, 0x10, 0x01, 0x00}, {0x03, 0x00, 0x10, 0x00, 0x00}};
    rockcat_event ev;
    for (int pressed : {1, 1, 0, 0})
        CHECK(rockcat_poll_event(dev, &ev, 10) == 1 && ev.type == ROCKCAT_EVENT_EASYSHIFT && ev.pressed == pressed);
    for (int pressed : {1, 0})
        CHECK(rockcat_poll_event(dev, &ev, 10) == 1 && ev.type == ROCKCAT_EVENT_HOST_ACTION && ev.value == 0x10 && ev.pressed == pressed);
    rockcat_close(dev);
    return failures ? 1 : 0;
}

// the lighting engine on a (pretend) keyboard: it has to follow the active profile, take the leds for wave, ripple and
// heatmap and give them back for everything else, and turn the key presses the keyboard reports into light
static int keyboard_engine_checks()
{
    int failures = 0;
    setenv("ROCKCAT_SIM", "ryos-mk-fx", 1);
    std::string runtime = "/tmp/rockcat-test-" + std::to_string(getpid());
    mkdir(runtime.c_str(), 0700);
    setenv("XDG_RUNTIME_DIR", runtime.c_str(), 1);
    ryos_sim &sim = ryos_sim_shared();
    rockcat_device *dev = nullptr;
    CHECK(rockcat_open(nullptr, &dev) == ROCKCAT_OK && dev);
    if (!dev)
        return 1;
    rockcat_device_info info;
    rockcat_get_info(dev, &info);
    auto set_effect = [&](int effect) {
        rockcat_profile *p = nullptr;
        CHECK(rockcat_profile_read(dev, 0, &p) == ROCKCAT_OK && p);
        CHECK(rockcat_profile_select_effect(p, effect, 0) == ROCKCAT_OK);
        CHECK(rockcat_profile_write(dev, p) == ROCKCAT_OK);
        rockcat_profile_free(p);
    };
    // waits until the engine says what we are waiting for, a second at most
    auto until = [&](rockcat_engine *e, bool rendering, int effect) {
        for (int i = 0; i < 100; ++i) {
            rockcat_engine_status st;
            rockcat_engine_get_status(e, &st);
            if (st.rendering == rendering && st.effect == effect && st.profile == 0)
                return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return false;
    };
    rockcat_engine *engine = nullptr;
    CHECK(rockcat_engine_start(info.path, ROCKCAT_ENGINE_AUTO, &engine) == ROCKCAT_OK && engine);
    if (!engine)
        return 1;
    // 30 frames a second, up to 60 for who wants that. nothing in here has a dongle
    int fps = 0, every = 0;
    const uint16_t pid = info.product_id;
    CHECK(rockcat_tuning_get(pid, ROCKCAT_TUNING_FPS, &fps, nullptr, nullptr, nullptr) == ROCKCAT_OK && fps == 30);
    CHECK(rockcat_tuning_set(pid, ROCKCAT_TUNING_FPS, 61) == ROCKCAT_ERR_ARGUMENT && rockcat_tuning_set(pid, ROCKCAT_TUNING_FPS, 60) == ROCKCAT_OK);
    CHECK(rockcat_tuning_get(pid, ROCKCAT_TUNING_FPS, &fps, nullptr, nullptr, nullptr) == ROCKCAT_OK && fps == 60);
    CHECK(rockcat_tuning_get(pid, ROCKCAT_TUNING_PROFILE_CHECK, &every, nullptr, nullptr, nullptr) == ROCKCAT_OK && every == 2);
    CHECK(rockcat_tuning_get(pid, ROCKCAT_TUNING_FRAME_GAP, nullptr, nullptr, nullptr, nullptr) == ROCKCAT_ERR_UNSUPPORTED);
    CHECK(rockcat_tuning_get(0x2cb6, ROCKCAT_TUNING_FRAME_GAP, &every, nullptr, nullptr, nullptr) == ROCKCAT_OK && every == 10);
    CHECK(rockcat_tuning_get(0x2cb2, ROCKCAT_TUNING_FRAME_GAP, &every, nullptr, nullptr, nullptr) == ROCKCAT_ERR_UNSUPPORTED);
    CHECK(rockcat_tuning_set(pid, ROCKCAT_TUNING_FPS, 30) == ROCKCAT_OK);
    // the Torch has its own range, and one profile so theres nothing to check
    int low = 0, high = 0;
    CHECK(rockcat_tuning_get(0x3a56, ROCKCAT_TUNING_FPS, &fps, &low, &high, &every) == ROCKCAT_OK && fps == 25 && low == 5 && high == 100 && every == 25);
    CHECK(rockcat_tuning_get(0x3a56, ROCKCAT_TUNING_PROFILE_CHECK, &every, nullptr, nullptr, nullptr) == ROCKCAT_ERR_UNSUPPORTED);
    // one per keyboard, a second one gets turned away
    rockcat_engine *second = nullptr;
    CHECK(rockcat_engine_start(info.path, ROCKCAT_ENGINE_AUTO, &second) == ROCKCAT_ERR_BUSY && !second);
    // fully lit is the keyboards own business
    CHECK(until(engine, false, ROCKCAT_EFFECT_FULLY_LIT));
    {
        std::lock_guard<std::mutex> g(sim.lock);
        CHECK(sim.custom == 0 && sim.frames == 0);
    }

    // wave: the engine takes the leds and the board is not one colour
    set_effect(ROCKCAT_EFFECT_WAVE);
    rockcat_engine_reload(engine);
    CHECK(until(engine, true, ROCKCAT_EFFECT_WAVE));
    std::this_thread::sleep_for(std::chrono::milliseconds(60));
    rockcat_color frame[120];
    CHECK(rockcat_engine_get_frame(engine, frame, 120) == 120);
    CHECK(frame[1].r != frame[107].r || frame[1].g != frame[107].g || frame[1].b != frame[107].b); // Esc and Num . are far apart
    CHECK(frame[71].r == 0 && frame[71].g == 0 && frame[71].b == 0);                             // a slot without a key stays dark
    {
        std::lock_guard<std::mutex> g(sim.lock);
        CHECK(sim.custom == 1 && sim.frames > 0);
    }

    // strobe, all the way up: the engine has to leave its 30 frames a second behind
    CHECK(rockcat_effect_option_set(ROCKCAT_PID_RYOS_MK_FX, 0, ROCKCAT_EFFECT_STROBE, "rate", 50) == ROCKCAT_OK);
    set_effect(ROCKCAT_EFFECT_STROBE);
    rockcat_engine_reload(engine);
    CHECK(until(engine, true, ROCKCAT_EFFECT_STROBE));
    {
        auto count = [&] {
            std::lock_guard<std::mutex> g(sim.lock);
            return static_cast<int>(sim.frames);
        };
        const int before = count();
        std::this_thread::sleep_for(std::chrono::milliseconds(1000));
        const int sent = count() - before;
        std::fprintf(stderr, "strobe: %d frames in a second\n", sent);
        CHECK(sent > 40);
    }

    // ripple: quiet until a key gets pressed, then the key and what is around it lights up
    set_effect(ROCKCAT_EFFECT_RIPPLE);
    rockcat_engine_reload(engine);
    CHECK(until(engine, true, ROCKCAT_EFFECT_RIPPLE));
    std::this_thread::sleep_for(std::chrono::milliseconds(60));
    CHECK(rockcat_engine_get_frame(engine, frame, 120) == 120);
    int quiet = frame[61].r; // A, red on profile 1 of the pretend keyboard
    {
        std::lock_guard<std::mutex> g(sim.lock);
        sim.inputs.push_back({0x03, 0x00, 0xfb, 61 + 16, 0x01});
        sim.inputs.push_back({0x03, 0x00, 0xfb, 61 + 16, 0x00});
    }
    int loud = 0;
    for (int i = 0; i < 40; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        rockcat_engine_get_frame(engine, frame, 120);
        loud = std::max<int>(loud, frame[61].r);
    }
    CHECK(quiet > 0 && quiet < 80 && loud > 200);

    // heatmap: the key that got pressed is warmer than one that didnt
    set_effect(ROCKCAT_EFFECT_HEATMAP);
    rockcat_engine_reload(engine);
    CHECK(until(engine, true, ROCKCAT_EFFECT_HEATMAP));
    {
        std::lock_guard<std::mutex> g(sim.lock);
        for (int i = 0; i < 6; ++i) {
            sim.inputs.push_back({0x03, 0x00, 0xfb, 61 + 16, 0x01});
            sim.inputs.push_back({0x03, 0x00, 0xfb, 61 + 16, 0x00});
        }
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    CHECK(rockcat_engine_get_frame(engine, frame, 120) == 120);
    CHECK(frame[61].r > 200 && frame[62].r < 60 && frame[62].b > 20);

    // and back to something the keyboard does itself: hands off
    set_effect(ROCKCAT_EFFECT_BREATHING);
    rockcat_engine_reload(engine);
    CHECK(until(engine, false, ROCKCAT_EFFECT_BREATHING));
    {
        std::lock_guard<std::mutex> g(sim.lock);
        CHECK(sim.custom == 0);
    }

    // the Easy-Shift light layer: while Easy-Shift is held the pc shows its colours, also over an effect the
    // keyboard draws itself, and lets go again when it is released
    {
        rockcat_color layer[120];
        for (rockcat_color &c : layer)
            c = rockcat_color{0, 0, 0, 0};
        layer[61] = rockcat_color{255, 0, 255, 0};
        CHECK(rockcat_shift_layer_set(ROCKCAT_PID_RYOS_MK_FX, 0, 1, layer, 120) == ROCKCAT_OK);
        int on = 0;
        rockcat_color back[120];
        CHECK(rockcat_shift_layer_get(ROCKCAT_PID_RYOS_MK_FX, 0, &on, back, 120) == ROCKCAT_OK && on == 1);
        CHECK(back[61].g == 255 && back[61].a == 255 && back[60].a == 0);
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(300)); // the engine notices the config by itself
    {
        std::lock_guard<std::mutex> g(sim.lock);
        sim.inputs.push_back({0x03, 0x00, 0xfd, 0x01, 0x00});
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    {
        std::lock_guard<std::mutex> g(sim.lock);
        CHECK(sim.custom == 1);
    }
    CHECK(rockcat_engine_get_frame(engine, frame, 120) == 120);
    CHECK(frame[61].g == 255 && frame[61].r == 0 && frame[60].g == 0);
    {
        std::lock_guard<std::mutex> g(sim.lock);
        sim.inputs.push_back({0x03, 0x00, 0xfd, 0x00, 0x00});
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    {
        std::lock_guard<std::mutex> g(sim.lock);
        CHECK(sim.custom == 0);
    }
    rockcat_engine_stop(engine);
    rockcat_close(dev);
    unlink((runtime + "/rockcat-engine-2fda.lock").c_str());
    rmdir(runtime.c_str());
    return failures ? 1 : 0;
}

// a real Kova 2016 Gray was read out once (tools/capture/kova2016.sh). this reads that recording back through the family code,
// so every number checked here is something an actual mouse said and not something we made up
static int kova_checks(const char *file)
{
    int failures = 0;
    rockcat_device_info info;
    std::unique_ptr<transport> rep = transport_replay(file, &info);
    if (!rep)
        return fail("cant read the recording");
    rockcat_device *dev = device_from_transport(std::move(rep), info);
    const rockcat_caps *caps = rockcat_get_caps(dev);
    CHECK(caps && std::strcmp(caps->family, "kova") == 0 && caps->led_count == 2 && caps->profile_count == 5);
    if (!caps)
        return 1;

    char fw[16] = "";
    CHECK(rockcat_get_firmware_version(dev, fw, sizeof fw) == ROCKCAT_OK && std::strcmp(fw, "1.18") == 0);
    uint8_t active = 9, count = 0;
    CHECK(rockcat_get_active_profile(dev, &active, &count) == ROCKCAT_OK && active == 0 && count == 5);

    rockcat_profile *p[5] = {};
    for (int i = 0; i < 5; ++i)
        CHECK(rockcat_profile_read(dev, i, &p[i]) == ROCKCAT_OK && p[i]);
    // nothing but what the recording has was asked for, and all of it was used
    CHECK(rockcat_replay_verdict(dev, 1) == ROCKCAT_OK);
    if (!p[0] || !p[1] || !p[4])
        return 1;

    // profile 1 is the one its owner actually uses: two dpi levels enabled, own colour on both lights
    const int dpi0[5] = {400, 800, 1000, 1600, 2250};
    for (int i = 0; i < 5; ++i) {
        int x = 0, y = 0, on = -1;
        CHECK(rockcat_profile_get_dpi(p[0], i, &x, &y, &on) == ROCKCAT_OK && x == dpi0[i] && y == x && on == (i == 1 || i == 2));
    }
    int v = -1;
    CHECK(rockcat_profile_get_int(p[0], ROCKCAT_SET_DPI_ACTIVE, &v) == ROCKCAT_OK && v == 2);
    CHECK(rockcat_profile_get_int(p[0], ROCKCAT_SET_POLLING_HZ, &v) == ROCKCAT_OK && v == 1000);
    CHECK(rockcat_profile_get_int(p[0], ROCKCAT_SET_EFFECT, &v) == ROCKCAT_OK && v == ROCKCAT_EFFECT_FULLY_LIT);
    CHECK(rockcat_profile_get_int(p[0], ROCKCAT_SET_LEFT_HANDED, &v) == ROCKCAT_OK && v == 0);
    CHECK(rockcat_profile_get_int(p[0], ROCKCAT_SET_COLOR_FLOW, &v) == ROCKCAT_OK && v == 0);
    CHECK(rockcat_profile_get_int(p[0], ROCKCAT_SET_BRIGHTNESS, &v) == ROCKCAT_ERR_UNSUPPORTED);
    for (int led = 0; led < 2; ++led) {
        rockcat_color c{};
        int on = 0;
        CHECK(rockcat_profile_get_led(p[0], led, &c, &on) == ROCKCAT_OK && c.r == 0 && c.g == 0 && c.b == 0xff && on == 1);
    }
    CHECK(rockcat_profile_get_led(p[0], 2, nullptr, nullptr) == ROCKCAT_ERR_ARGUMENT);
    rockcat_assignment a{};
    CHECK(rockcat_profile_get_input(p[0], 0, 0, &a) == ROCKCAT_OK && a.type == ROCKCAT_BT_CLICK);
    CHECK(rockcat_profile_get_input(p[0], 0, 5, &a) == ROCKCAT_OK && a.type == ROCKCAT_BT_EASYSHIFT);
    // profile 2 has a shortcut on a side button: type 5 with modifier and key
    CHECK(rockcat_profile_get_input(p[1], 0, 7, &a) == ROCKCAT_OK && a.type == ROCKCAT_BT_SHORTCUT && a.param1 == 0x00 && a.param2 == 0x1c);
    // profile 5 looks untouched: factory dpi steps, all five enabled
    const int dpi4[5] = {400, 800, 1600, 3500, 7000};
    for (int i = 0; i < 5; ++i) {
        int x = 0, on = 0;
        CHECK(rockcat_profile_get_dpi(p[4], i, &x, nullptr, &on) == ROCKCAT_OK && x == dpi4[i] && on == 1);
    }

    // changes stay in the object and come out as the bytes roccat-tools documents
    CHECK(rockcat_profile_set_dpi(p[4], 0, 400, 800, 1) == ROCKCAT_ERR_ARGUMENT);
    CHECK(rockcat_profile_set_dpi(p[4], 0, 200, 200, 1) == ROCKCAT_ERR_ARGUMENT);
    CHECK(rockcat_profile_set_dpi(p[4], 0, 1200, 1200, 0) == ROCKCAT_OK);
    CHECK(rockcat_profile_set_int(p[4], ROCKCAT_SET_EFFECT, ROCKCAT_EFFECT_AIMO) == ROCKCAT_ERR_ARGUMENT);
    CHECK(rockcat_profile_set_int(p[4], ROCKCAT_SET_EFFECT, ROCKCAT_EFFECT_BREATHING) == ROCKCAT_OK);
    CHECK(rockcat_profile_set_led(p[4], 1, rockcat_color{255, 0x11, 0x22, 0x33}, 0) == ROCKCAT_OK);
    uint8_t blob[256];
    int n = rockcat_profile_export(p[4], blob, sizeof blob);
    CHECK(n == 8 + 28 + 75);
    const uint8_t *st = blob + 8;
    CHECK(st[6] == 0x1e && st[7] == 24 && st[16] == 3);
    CHECK(st[14] == (0x03 | 0x20) - 0x02 && st[22] == 0x02 && st[23] == 0x11 && st[24] == 0x22 && st[25] == 0x33);
    CHECK(st[4] == 0x06 && st[5] == 0xff && st[18] == 0x02);
    for (rockcat_profile *q : p)
        rockcat_profile_free(q);
    rockcat_close(dev);
    return failures ? 1 : 0;
}

// a real Ryos MK FX was read out once (tools/capture/ryos-mk-fx.sh), all five profiles. same idea as for the Kova: what gets
// checked here is what the keyboard said. profile 1 is in use, 2 to 4 look half set up, 5 has an empty key table
static int ryos_checks(const char *file)
{
    int failures = 0;
    rockcat_device_info info;
    std::unique_ptr<transport> rep = transport_replay(file, &info);
    if (!rep)
        return fail("cant read the recording");
    rockcat_device *dev = device_from_transport(std::move(rep), info);
    const rockcat_caps *caps = rockcat_get_caps(dev);
    CHECK(caps && caps->kind == ROCKCAT_KIND_KEYBOARD && std::strcmp(caps->family, "ryos") == 0 && caps->led_count == 120 && caps->input_count == 124);
    if (!caps)
        return 1;

    char fw[16] = "";
    CHECK(rockcat_get_firmware_version(dev, fw, sizeof fw) == ROCKCAT_OK && std::strcmp(fw, "1.31") == 0);
    uint8_t active = 9, count = 0;
    CHECK(rockcat_get_active_profile(dev, &active, &count) == ROCKCAT_OK && active == 0 && count == 5);
    rockcat_profile *p[5] = {};
    for (int i = 0; i < 5; ++i)
        CHECK(rockcat_profile_read(dev, i, &p[i]) == ROCKCAT_OK && p[i]);
    // nothing but what the recording has was asked for, and all of it was used
    CHECK(rockcat_replay_verdict(dev, 1) == ROCKCAT_OK);
    if (!p[0] || !p[1] || !p[4])
        return 1;

    // lights of profile 1: fully lit, every key the same red, 15 minutes until the starlit sky comes
    int v = -1;
    CHECK(rockcat_profile_get_int(p[0], ROCKCAT_SET_EFFECT, &v) == ROCKCAT_OK && v == ROCKCAT_EFFECT_FULLY_LIT);
    CHECK(rockcat_profile_get_int(p[0], ROCKCAT_SET_EFFECT_SPEED, &v) == ROCKCAT_OK && v == 3);
    CHECK(rockcat_profile_get_int(p[0], ROCKCAT_SET_BRIGHTNESS, &v) == ROCKCAT_OK && v == 255);
    CHECK(rockcat_profile_get_int(p[0], ROCKCAT_SET_IDLE_MINUTES, &v) == ROCKCAT_OK && v == 15);
    CHECK(rockcat_profile_get_int(p[0], ROCKCAT_SET_IDLE_STYLE, &v) == ROCKCAT_OK && v == ROCKCAT_IDLE_STARLIT_SKY);
    CHECK(rockcat_profile_get_int(p[0], ROCKCAT_SET_IDLE_BRIGHTNESS, &v) == ROCKCAT_OK && v == 0);
    CHECK(rockcat_profile_get_int(p[0], ROCKCAT_SET_POLLING_HZ, &v) == ROCKCAT_ERR_UNSUPPORTED);
    CHECK(rockcat_profile_get_dpi(p[0], 0, nullptr, nullptr, nullptr) == ROCKCAT_ERR_UNSUPPORTED);
    for (int led : {0, 61, 119}) {
        rockcat_color c{};
        int on = 0;
        CHECK(rockcat_profile_get_led(p[0], led, &c, &on) == ROCKCAT_OK && c.r == 0xff && c.g == 0 && c.b == 0 && on == 1);
    }
    CHECK(rockcat_profile_get_led(p[0], 120, nullptr, nullptr) == ROCKCAT_ERR_ARGUMENT);
    // profile 2 says "ripple", one of the effects Swarm drew from the pc. the engine draws that one, so it can be picked
    // and is stored under the keyboards own number for it (6), not parked as AIMO the way a Kone does it. the two
    // nobody draws yet (equalizer, game preset) can not
    int by_engine = 0;
    CHECK(rockcat_profile_get_effect(p[1], &v, &by_engine) == ROCKCAT_OK && v == ROCKCAT_EFFECT_RIPPLE && by_engine == 1);
    CHECK(rockcat_profile_get_int(p[1], ROCKCAT_SET_BRIGHTNESS, &v) == ROCKCAT_OK && v == 51);
    // (thats the old way of saying it, still understood: the keyboard has the number of an effect the pc draws)
    int on = 0, hw = -1;
    CHECK(rockcat_profile_get_engine(p[1], &on, &v) == ROCKCAT_OK && on == 1 && v == ROCKCAT_EFFECT_RIPPLE);
    // picking another one of those switches the engine on with it. this keyboard takes frames whatever it has stored,
    // so what goes into it is an effect of its own to fall back on: fully lit, nothing else was ever picked
    CHECK(rockcat_profile_select_effect(p[1], ROCKCAT_EFFECT_WAVE, 0) == ROCKCAT_OK);
    CHECK(rockcat_profile_get_int(p[1], ROCKCAT_SET_EFFECT, &v) == ROCKCAT_OK && v == ROCKCAT_EFFECT_FULLY_LIT);
    CHECK(rockcat_profile_get_effect(p[1], &v, &by_engine) == ROCKCAT_OK && v == ROCKCAT_EFFECT_WAVE && by_engine == 1);
    // fire is ours and the keyboard has no number for it at all
    CHECK(rockcat_profile_set_int(p[1], ROCKCAT_SET_EFFECT, ROCKCAT_EFFECT_FIRE) == ROCKCAT_ERR_UNSUPPORTED);
    CHECK(rockcat_profile_select_effect(p[1], ROCKCAT_EFFECT_FIRE, 0) == ROCKCAT_OK);
    CHECK(rockcat_profile_get_effect(p[1], &v, &by_engine) == ROCKCAT_OK && v == ROCKCAT_EFFECT_FIRE && by_engine == 1);
    // the two choices by themselves: the fallback changes under a running engine, the engine goes off and on again
    // with what it had, and none of that touches the other one
    CHECK(rockcat_profile_set_hardware_effect(p[1], ROCKCAT_EFFECT_BREATHING) == ROCKCAT_OK);
    CHECK(rockcat_profile_get_int(p[1], ROCKCAT_SET_EFFECT, &v) == ROCKCAT_OK && v == ROCKCAT_EFFECT_BREATHING);
    CHECK(rockcat_profile_get_effect(p[1], &v, &by_engine) == ROCKCAT_OK && v == ROCKCAT_EFFECT_FIRE && by_engine == 1);
    CHECK(rockcat_profile_set_hardware_effect(p[1], ROCKCAT_EFFECT_FIRE) == ROCKCAT_ERR_ARGUMENT);
    CHECK(rockcat_profile_set_engine(p[1], 0, -1) == ROCKCAT_OK);
    CHECK(rockcat_profile_get_effect(p[1], &v, &by_engine) == ROCKCAT_OK && v == ROCKCAT_EFFECT_BREATHING && by_engine == 0);
    CHECK(rockcat_profile_get_engine(p[1], &on, &v) == ROCKCAT_OK && on == 0 && v == ROCKCAT_EFFECT_FIRE);
    CHECK(rockcat_profile_set_engine(p[1], 1, ROCKCAT_EFFECT_LASER) == ROCKCAT_OK);
    CHECK(rockcat_profile_get_hardware_effect(p[1], &hw) == ROCKCAT_OK && hw == ROCKCAT_EFFECT_BREATHING);
    CHECK(rockcat_profile_get_effect(p[1], &v, &by_engine) == ROCKCAT_OK && v == ROCKCAT_EFFECT_LASER && by_engine == 1);
    // one of the keyboards own effects drawn by the engine (so the engines idle animation goes over it): the keyboard
    // keeps its hardware effect stored, something it does not have stays refused
    CHECK(rockcat_profile_set_engine(p[1], 1, ROCKCAT_EFFECT_BREATHING) == ROCKCAT_OK);
    CHECK(rockcat_profile_get_effect(p[1], &v, &by_engine) == ROCKCAT_OK && v == ROCKCAT_EFFECT_BREATHING && by_engine == 1);
    CHECK(rockcat_profile_get_int(p[1], ROCKCAT_SET_EFFECT, &v) == ROCKCAT_OK && v == ROCKCAT_EFFECT_BREATHING);
    CHECK(rockcat_profile_set_engine(p[1], 1, ROCKCAT_EFFECT_SNAKE) == ROCKCAT_ERR_ARGUMENT);
    CHECK((rockcat_engine_effects(rockcat_get_caps(dev)) & (1u << ROCKCAT_EFFECT_HEARTBEAT)) != 0);
    CHECK((rockcat_engine_effects(rockcat_get_caps(dev)) & (1u << ROCKCAT_EFFECT_OFF)) == 0);
    // 0 minutes until idle upsets the real one
    CHECK(rockcat_profile_set_int(p[1], ROCKCAT_SET_IDLE_MINUTES, 0) == ROCKCAT_ERR_ARGUMENT);
    CHECK(rockcat_profile_set_int(p[1], ROCKCAT_SET_IDLE_MINUTES, 1) == ROCKCAT_OK);
    // an effect of the keyboard picked the old way switches the engine off
    CHECK(rockcat_profile_select_effect(p[1], ROCKCAT_EFFECT_HEARTBEAT, 0) == ROCKCAT_OK);
    CHECK(rockcat_profile_get_engine(p[1], &on, nullptr) == ROCKCAT_OK && on == 0);
    CHECK(rockcat_profile_get_int(p[1], ROCKCAT_SET_EFFECT, &v) == ROCKCAT_OK && v == ROCKCAT_EFFECT_HEARTBEAT);
    CHECK(rockcat_profile_select_effect(p[1], ROCKCAT_EFFECT_FIRE, 0) == ROCKCAT_OK);
    CHECK(rockcat_profile_select_effect(p[1], ROCKCAT_EFFECT_SNAKE, 0) == ROCKCAT_ERR_ARGUMENT);

    // keys of profile 1, which is the factory layout: every kind of key sits in another report
    const struct {
        int layer, input, type;
    } keys[] = {
        {0, 1, 0x29},                   // Esc, plain key in the primary report
        {0, 61, 0x04},                  // A
        {1, 61, 0x04},                  // A with Easy-Shift: still A out of the box
        {0, 2, 0x3a},                   // F1, function report
        {2, 2, ROCKCAT_KF_MUTE},        // and with Fn held, the one printed on the key (mute)
        {0, 0, ROCKCAT_KF_SHIFT_1},     // M1 is shift+1 and ctrl+1
        {1, 0, ROCKCAT_KF_CTRL_1},
        {0, 96, ROCKCAT_KF_SHIFT_1 + 4}, // M5
        {0, 121, ROCKCAT_KF_PROFILE_DOWN}, // T1 to T3
        {0, 122, ROCKCAT_KF_OPEN_DRIVER},
        {0, 123, ROCKCAT_KF_PROFILE_UP},
        {1, 121, 0x39},
        {0, 60, ROCKCAT_KF_EASYSHIFT},  // Caps Lock is the Easy-Shift key
        {0, 115, ROCKCAT_KF_FN},
    };
    rockcat_assignment a{};
    for (const auto &k : keys)
        CHECK(rockcat_profile_get_input(p[0], k.layer, k.input, &a) == ROCKCAT_OK && a.type == k.type && a.param1 == 0 && a.param2 == 0);
    CHECK(rockcat_profile_get_input(p[0], 1, 1, &a) == ROCKCAT_ERR_UNSUPPORTED);   // Esc has no Easy-Shift side
    CHECK(rockcat_profile_get_input(p[0], 1, 60, &a) == ROCKCAT_ERR_UNSUPPORTED);
    CHECK(rockcat_profile_get_input(p[0], 0, 120, &a) == ROCKCAT_ERR_ARGUMENT);    // the gap in front of the thumb keys
    CHECK(rockcat_profile_get_input(p[0], 0, 71, &a) == ROCKCAT_ERR_ARGUMENT);     // a matrix slot without a key
    CHECK(rockcat_profile_get_input(p[0], 0, 124, &a) == ROCKCAT_ERR_ARGUMENT);
    // Fn is a layer only the function keys have, and they in turn have nothing of their own with Easy-Shift
    CHECK(rockcat_profile_get_input(p[0], 2, 1, &a) == ROCKCAT_ERR_UNSUPPORTED);
    CHECK(rockcat_profile_get_input(p[0], 1, 2, &a) == ROCKCAT_ERR_UNSUPPORTED);
    CHECK(rockcat_profile_get_input(p[0], 3, 2, &a) == ROCKCAT_ERR_ARGUMENT);
    CHECK(caps->layer_count == 3 && std::strcmp(rockcat_layer_label(caps, 2), "Fn") == 0);
    // profile 5: no key does anything, the reports are there and empty
    CHECK(rockcat_profile_get_input(p[4], 0, 61, &a) == ROCKCAT_OK && a.type == 0);
    CHECK(rockcat_profile_get_input(p[4], 0, 2, &a) == ROCKCAT_OK && a.type == 0);
    // names: keys come out of the key table, functions out of the family
    CHECK(std::strcmp(rockcat_input_label(caps, 1), "Esc") == 0 && std::strcmp(rockcat_input_label(caps, 121), "T1") == 0);
    CHECK(std::strcmp(rockcat_input_label(caps, 120), "?") == 0);
    CHECK(std::strcmp(rockcat_assignment_name(caps, ROCKCAT_KF_SHIFT_1), "shift-1") == 0);
    CHECK(std::strcmp(rockcat_assignment_name(caps, 0x04), "a") == 0 && std::strcmp(rockcat_assignment_name(caps, 0xff), "easyshift") == 0);

    // changes. a one byte key cant take parameters, the three byte ones can
    rockcat_assignment shortcut{ROCKCAT_KF_SHORTCUT, 0x01, 0x06};
    CHECK(rockcat_profile_set_input(p[4], 0, 61, &shortcut) == ROCKCAT_ERR_ARGUMENT);
    CHECK(rockcat_profile_set_input(p[4], 1, 61, &shortcut) == ROCKCAT_OK);
    CHECK(rockcat_profile_get_input(p[4], 1, 61, &a) == ROCKCAT_OK && a.type == ROCKCAT_KF_SHORTCUT && a.param1 == 1 && a.param2 == 6);
    rockcat_assignment b{0x05, 0, 0};
    CHECK(rockcat_profile_set_input(p[4], 0, 61, &b) == ROCKCAT_OK);
    CHECK(rockcat_profile_reset_inputs(p[4]) == ROCKCAT_OK);
    for (const auto &k : keys)
        CHECK(rockcat_profile_get_input(p[4], k.layer, k.input, &a) == ROCKCAT_OK && a.type == k.type);
    // heartbeat is something this keyboard does itself, so it must not get parked as "AIMO, drawn by the pc" like on the Kone
    by_engine = 1;
    CHECK(rockcat_profile_select_effect(p[4], ROCKCAT_EFFECT_HEARTBEAT, 0) == ROCKCAT_OK);
    CHECK(rockcat_profile_get_effect(p[4], &v, &by_engine) == ROCKCAT_OK && v == ROCKCAT_EFFECT_HEARTBEAT && by_engine == 0);
    // brightness: the keyboard has 5 steps, what falls between them goes into the colours. 100 is step 2 (102) with
    // every colour a little darker, and a colour comes back as nearly what it was
    CHECK(rockcat_profile_set_int(p[4], ROCKCAT_SET_BRIGHTNESS, 100) == ROCKCAT_OK);
    CHECK(rockcat_profile_get_int(p[4], ROCKCAT_SET_BRIGHTNESS, &v) == ROCKCAT_OK && v == 100);
    {
        static uint8_t dimmed[2048];
        CHECK(rockcat_profile_set_led(p[4], 1, rockcat_color{255, 200, 90, 255}, 1) == ROCKCAT_OK);
        int size = rockcat_profile_export(p[4], dimmed, sizeof dimmed);
        rockcat_profile *again = nullptr;
        CHECK(size > 0 && rockcat_profile_import(dev, dimmed, static_cast<size_t>(size), &again) == ROCKCAT_OK && again);
        rockcat_color c{};
        int on = 0;
        if (again) {
            CHECK(rockcat_profile_get_led(again, 1, &c, &on) == ROCKCAT_OK);
            CHECK(std::abs(c.r - 200) <= 3 && std::abs(c.g - 90) <= 3 && std::abs(c.b - 255) <= 3);
            rockcat_profile_free(again);
        }
    }
    // on a step nothing is dimmed and colours are exact
    CHECK(rockcat_profile_set_int(p[4], ROCKCAT_SET_BRIGHTNESS, 102) == ROCKCAT_OK);
    CHECK(rockcat_profile_get_int(p[4], ROCKCAT_SET_BRIGHTNESS, &v) == ROCKCAT_OK && v == 102); // 2 of 5 steps
    CHECK(rockcat_profile_set_int(p[4], ROCKCAT_SET_EFFECT_SPEED, 0) == ROCKCAT_ERR_ARGUMENT);

    // colours. seven different values per channel fit exactly, and they survive the trip through the reports
    const uint8_t seven[7] = {0, 40, 80, 120, 160, 200, 255};
    for (int led = 0; led < 120; ++led)
        CHECK(rockcat_profile_set_led(p[4], led, rockcat_color{255, seven[led % 7], seven[(led / 7) % 7], seven[(led / 49) % 7]}, led != 5) == ROCKCAT_OK);
    static uint8_t blob[2048];
    int n = rockcat_profile_export(p[4], blob, sizeof blob);
    CHECK(n == 8 + 857);
    rockcat_profile *back = nullptr;
    CHECK(n > 0 && rockcat_profile_import(dev, blob, static_cast<size_t>(n), &back) == ROCKCAT_OK && back);
    // (a slot without a key comes back black, thats checked further down. here its about the keys)
    auto real = [caps](int led) { return std::strcmp(rockcat_led_label(caps, led), "?") != 0; };
    for (int led = 0; back && led < 120; ++led) {
        rockcat_color c{};
        int on = -1;
        CHECK(rockcat_profile_get_led(back, led, &c, &on) == ROCKCAT_OK && (on == (led != 5) || !real(led)));
        if (led != 5 && real(led))
            CHECK(c.r == seven[led % 7] && c.g == seven[(led / 7) % 7] && c.b == seven[(led / 49) % 7]);
    }
    rockcat_profile_free(back);
    // a plain background with a soft spot of light on it (more values than fit): the background stays exactly what it is
    {
        for (int led = 0; led < 120; ++led)
            CHECK(rockcat_profile_set_led(p[4], led, rockcat_color{255, 30, 12, 50}, 1) == ROCKCAT_OK);
        for (int i = 0; i < 12; ++i)
            CHECK(rockcat_profile_set_led(p[4], 40 + i, rockcat_color{255, static_cast<uint8_t>(40 + i * 18), static_cast<uint8_t>(20 + i * 9),
                                                                       static_cast<uint8_t>(60 + i * 15)}, 1) == ROCKCAT_OK);
        int size = rockcat_profile_export(p[4], blob, sizeof blob);
        rockcat_profile *spot = nullptr;
        CHECK(size > 0 && rockcat_profile_import(dev, blob, static_cast<size_t>(size), &spot) == ROCKCAT_OK && spot);
        for (int led = 0; spot && led < 40; ++led) {
            rockcat_color c{};
            if (real(led))
                CHECK(rockcat_profile_get_led(spot, led, &c, nullptr) == ROCKCAT_OK && c.r == 30 && c.g == 12 && c.b == 50);
        }
        rockcat_profile_free(spot);
    }
    // more values than the keyboard has room for: every key ends up near what was asked, none way off
    for (int led = 0; led < 120; ++led)
        rockcat_profile_set_led(p[4], led, rockcat_color{255, static_cast<uint8_t>(led * 2), static_cast<uint8_t>(255 - led * 2), 7}, 1);
    n = rockcat_profile_export(p[4], blob, sizeof blob);
    back = nullptr;
    CHECK(rockcat_profile_import(dev, blob, static_cast<size_t>(n), &back) == ROCKCAT_OK && back);
    for (int led = 0; back && led < 120; ++led) {
        rockcat_color c{};
        CHECK(rockcat_profile_get_led(back, led, &c, nullptr) == ROCKCAT_OK);
        if (real(led))
            CHECK(std::abs(c.r - led * 2) <= 30 && std::abs(c.g - (255 - led * 2)) <= 30 && std::abs(c.b - 7) <= 7);
    }
    rockcat_profile_free(back);
    // the nine slots of the light matrix that have no key stay dark whatever gets asked for (lighting them makes other
    // keys glow on a real keyboard). every key was just set, so look at what would be sent: slot 71 and its neighbour 70
    {
        const uint8_t *stored = blob + 8 + 125 + 95 + 35 + 23 + 8 + 294 + 6 + 32, *layer = stored + 3;
        CHECK(stored[0] == 0x17);
        auto number = [layer](int channel, int key) { const uint8_t b = layer[15 + 60 * channel + key / 2]; return key & 1 ? b >> 4 : b & 0x0f; };
        auto pwm = [&](int channel, int key) { return layer[195 + 7 * channel + number(channel, key) - 1]; };
        for (int slot : {32, 71, 91, 100, 101, 102, 111, 113, 119})
            CHECK(number(0, slot) >= 1 && pwm(0, slot) == 0 && pwm(1, slot) == 0 && pwm(2, slot) == 0);
        CHECK(pwm(0, 70) != 0 || pwm(1, 70) != 0);
    }
    // all keys the same again: thats plain mode, one colour in the light settings (byte 6 of report 0d is the mode)
    const uint8_t *light = blob + 8 + 125 + 95 + 35 + 23 + 8 + 294 + 6;
    CHECK(light[0] == 0x0d && light[6] == 1);
    for (int led = 0; led < 120; ++led)
        rockcat_profile_set_led(p[4], led, rockcat_color{255, 0, 0x80, 0xff}, 1);
    n = rockcat_profile_export(p[4], blob, sizeof blob);
    CHECK(light[6] == 0 && light[14] == 0x00 && light[15] == 0x0f && light[18] == 0x3f && light[19] == 0x0f);
    // and whatever we write has its checksum right, the keyboard throws it away otherwise
    CHECK((light[30] | (light[31] << 8)) == rockcat_checksum(light, 30));

    for (rockcat_profile *q : p)
        rockcat_profile_free(q);
    rockcat_close(dev);
    return failures ? 1 : 0;
}

// the key tables come out of a generator, so check the result and not the generator: counts, the anchors we know, nothing off the picture
static int keyboard_checks()
{
    int failures = 0;
    const keyboard_layout &kb = RYOS_MK_FX_KEYBOARD;
    CHECK(kb.region_count == 5);
    for (int r = 0; r < kb.region_count; ++r) {
        const keyboard_region &reg = kb.regions[r];
        // ISO boards have one key more than ANSI, the one next to the left shift
        CHECK(reg.count == (reg.id == 0 ? 112 : 113));
        bool seen[256] = {};
        for (int i = 0; i < reg.count; ++i) {
            const rockcat_key &k = reg.keys[i];
            CHECK(k.name && *k.name && k.led >= 0 && k.led < 124 && !seen[k.led]);
            seen[k.led & 0xff] = true;
            CHECK(k.x >= 0 && k.y >= 0 && k.w > 0 && k.h > 0 && k.x + k.w <= kb.picture_width && k.y + k.h <= kb.picture_height);
        }
        CHECK(std::strcmp(reg.keys[0].name, "Esc") == 0 && reg.keys[0].led == 1);
    }
    // nothing in the device table is a keyboard yet, so the public calls have to say "not a keyboard" and not fall over
    const rockcat_caps *mouse = nullptr;
    rockcat_model_at(0, nullptr, nullptr, &mouse);
    CHECK(rockcat_keyboard_regions(mouse, nullptr, 0) == 0 && rockcat_keyboard_keys(mouse, 1, nullptr) == 0);
    return failures ? 1 : 0;
}

// the library keeps a few things in the users config folder (which effect the pc draws, its settings). a test has no
// business in there, it gets a folder of its own that is gone again when its done
struct own_config {
    std::string dir = "/tmp/rockcat-test-config-" + std::to_string(getpid());
    own_config()
    {
        mkdir(dir.c_str(), 0700);
        setenv("XDG_CONFIG_HOME", dir.c_str(), 1);
    }
    ~own_config()
    {
        std::string inner = dir + "/rockcat";
        for (const char *name : {"/2e2c.ini", "/2cee.ini", "/2fda.ini", "/2c2e.ini", "/2fc6.ini", "/2fc6.ini.tmp", "/2e2c.ini.tmp", "/2cee.ini.tmp", "/2fda.ini.tmp", "/2c2e.ini.tmp"})
            unlink((inner + name).c_str());
        rmdir(inner.c_str());
        rmdir(dir.c_str());
    }
};

// the older Ryos boards against their pretend selves: write, read back, and the bytes nobody knows (light byte 13, the blink
// bit on Esc) have to come out the way they went in. the TKL has no M keys, asking for one has to say so
static int ryos_mk_checks()
{
    int failures = 0;
    const char *names[] = {"ryos-mk", "ryos-mk-glow", "ryos-mk-pro", "ryos-tkl", "ryos-tkl-pro"};
    std::string runtime = "/tmp/rockcat-test-" + std::to_string(getpid());
    mkdir(runtime.c_str(), 0700);
    setenv("XDG_RUNTIME_DIR", runtime.c_str(), 1);
    for (const char *name : names) {
        setenv("ROCKCAT_SIM", name, 1);
        rockcat_device *dev = nullptr;
        CHECK(rockcat_open(nullptr, &dev) == ROCKCAT_OK && dev);
        if (!dev)
            return 1;
        const rockcat_caps *caps = rockcat_get_caps(dev);
        const bool lit = caps->led_count == 120, tkl = std::strstr(name, "tkl") != nullptr;
        const bool pro = std::strcmp(name, "ryos-mk-pro") == 0;
        std::fprintf(stderr, "%s\n", name);

        rockcat_profile *p = nullptr;
        CHECK(rockcat_profile_read(dev, 0, &p) == ROCKCAT_OK && p);
        if (!p)
            return 1;
        int v = 0;
        CHECK((rockcat_profile_get_int(p, ROCKCAT_SET_BRIGHTNESS, &v) == ROCKCAT_OK) == (std::strcmp(name, "ryos-mk-glow") == 0 || lit));
        CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_EFFECT_SPEED, &v) == ROCKCAT_ERR_UNSUPPORTED);
        if (lit) {
            // profile 1 of the sim shows the automatic set, fade on, everything lit but the first row
            CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_EFFECT, &v) == ROCKCAT_OK && v == ROCKCAT_EFFECT_FADE);
            int on = -1;
            CHECK(rockcat_profile_get_led(p, 0, nullptr, &on) == ROCKCAT_OK && on == 0);
            CHECK(rockcat_profile_get_led(p, 30, nullptr, &on) == ROCKCAT_OK && on == 1);
            CHECK(rockcat_profile_set_led(p, 30, rockcat_color{255, 10, 10, 10}, 1) == ROCKCAT_OK); // too dark to count
            CHECK(rockcat_profile_set_led(p, 0, rockcat_color{255, 0, 0, 255}, 1) == ROCKCAT_OK);
            CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_EFFECT, ROCKCAT_EFFECT_RIPPLE) == ROCKCAT_OK);
            // the engine ones go through the carrier: fully lit on the keyboard, the real pick kept on the pc
            CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_EFFECT, ROCKCAT_EFFECT_WAVE) == ROCKCAT_ERR_UNSUPPORTED);
            CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_EFFECT, ROCKCAT_EFFECT_SNAKE) == ROCKCAT_ERR_ARGUMENT);
            int by_engine = 0;
            CHECK(rockcat_profile_select_effect(p, ROCKCAT_EFFECT_FIRE, 0) == ROCKCAT_OK);
            CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_EFFECT, &v) == ROCKCAT_OK && v == ROCKCAT_EFFECT_FULLY_LIT);
            CHECK(rockcat_profile_get_effect(p, &v, &by_engine) == ROCKCAT_OK && v == ROCKCAT_EFFECT_FIRE && by_engine == 1);
            // and picking a firmware one again forgets the fire
            CHECK(rockcat_profile_select_effect(p, ROCKCAT_EFFECT_FADE, 0) == ROCKCAT_OK);
            CHECK(rockcat_profile_get_effect(p, &v, &by_engine) == ROCKCAT_OK && v == ROCKCAT_EFFECT_FADE && by_engine == 0);
            CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_BRIGHTNESS, 102) == ROCKCAT_OK);
        } else {
            CHECK(rockcat_profile_set_led(p, 0, rockcat_color{255, 255, 255, 255}, 1) == ROCKCAT_ERR_ARGUMENT);
        }
        // M1 is input 0, A is 61 with Easy-Shift on layer 1
        rockcat_assignment a{0xb0, 0, 0};
        CHECK((rockcat_profile_set_input(p, 0, 0, &a) == ROCKCAT_OK) == !tkl);
        rockcat_macro mac;
        std::memset(&mac, 0, sizeof mac);
        CHECK((rockcat_profile_set_macro(p, 0, 0, &mac) == ROCKCAT_OK) == !tkl);
        rockcat_assignment copy{0xb8, 0x06, 0x01};
        CHECK(rockcat_profile_set_input(p, 1, 61, &copy) == ROCKCAT_OK);
        CHECK(rockcat_profile_write(dev, p) == ROCKCAT_OK);
        rockcat_profile_free(p);

        p = nullptr;
        CHECK(rockcat_profile_read(dev, 0, &p) == ROCKCAT_OK && p);
        if (!p)
            return 1;
        rockcat_assignment got{};
        CHECK(rockcat_profile_get_input(p, 1, 61, &got) == ROCKCAT_OK && got.type == 0xb8 && got.param1 == 0x06 && got.param2 == 0x01);
        CHECK((rockcat_profile_get_input(p, 0, 0, &got) == ROCKCAT_OK && got.type == 0xb0) == !tkl);
        std::vector<uint8_t> raw;
        p->export_payload(raw);
        // light report is right behind the seven key reports, byte 13 is the unknown one
        size_t light = 125 + 95 + (tkl ? 0 : 35) + 23 + 8 + 294 + 6;
        CHECK(raw.size() > light + 13 && raw[light + 13] == 0x5a);
        if (lit) {
            CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_EFFECT, &v) == ROCKCAT_OK && v == ROCKCAT_EFFECT_FADE);
            CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_BRIGHTNESS, &v) == ROCKCAT_OK && v == 102);
            int on = -1;
            rockcat_color c{};
            CHECK(rockcat_profile_get_led(p, 30, nullptr, &on) == ROCKCAT_OK && on == 0);
            CHECK(rockcat_profile_get_led(p, 0, &c, &on) == ROCKCAT_OK && on == 1 && c.b == 0xff);
            // the automatic set (or layer) of profile 1 starts right after the 16 byte light report. Esc is key 1, dark in the sim but blinking
            size_t set = light + 16;
            if (pro)
                CHECK(raw[set + 4] == 1 && raw[set + 1382 + 4] == 0 && (raw[set + 1382 + 7 + 1] & 3) == 2);
            else
                CHECK(raw[set + 3] == 0 && raw[set + 4] == 0 && raw[set + 8 + 2] == 0x00 && raw[set + 8 + 3] == 0x04);
            // a frame from the pc gets taken
            CHECK(rockcat_direct_begin(dev) == ROCKCAT_OK);
            std::vector<rockcat_color> frame(120, rockcat_color{255, 0, 0, 255});
            CHECK(rockcat_direct_frame(dev, frame.data(), 120) == ROCKCAT_OK);
            CHECK(rockcat_direct_end(dev) == ROCKCAT_OK);
        }
        // the engine has to take the leds of a board that only knows on and off too, once fire is picked
        if (lit) {
            CHECK(rockcat_profile_select_effect(p, ROCKCAT_EFFECT_FIRE, 0) == ROCKCAT_OK && rockcat_profile_write(dev, p) == ROCKCAT_OK);
            rockcat_device_info info;
            rockcat_get_info(dev, &info);
            rockcat_engine *engine = nullptr;
            CHECK(rockcat_engine_start(info.path, ROCKCAT_ENGINE_AUTO, &engine) == ROCKCAT_OK && engine);
            bool drawing = false;
            for (int i = 0; i < 100 && engine && !drawing; ++i) {
                rockcat_engine_status st;
                rockcat_engine_get_status(engine, &st);
                drawing = st.rendering && st.effect == ROCKCAT_EFFECT_FIRE && st.last_error == ROCKCAT_OK;
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
            CHECK(drawing);
            // and what it draws there is lit blue or dark, nothing a one colour board cant show
            if (engine) {
                std::vector<rockcat_color> shown(120);
                CHECK(rockcat_engine_get_frame(engine, shown.data(), 120) == 120);
                bool only_two = true;
                for (const rockcat_color &c : shown)
                    only_two = only_two && ((c.r == 0x20 && c.g == 0x60 && c.b == 0xff) || (c.r == 0 && c.g == 0 && c.b == 0));
                CHECK(only_two);
            }
            if (engine)
                rockcat_engine_stop(engine);
            CHECK(rockcat_profile_select_effect(p, ROCKCAT_EFFECT_FADE, 0) == ROCKCAT_OK);
        }
        // the payload has to go back in and still be the same profile
        CHECK(p->import_payload(raw.data(), raw.size()) == ROCKCAT_OK);
        CHECK(rockcat_profile_set_index(p, 3) == ROCKCAT_OK && rockcat_profile_write(dev, p) == ROCKCAT_OK);
        rockcat_profile_free(p);
        p = nullptr;
        CHECK(rockcat_profile_read(dev, 3, &p) == ROCKCAT_OK && p);
        if (p) {
            CHECK(rockcat_profile_get_input(p, 1, 61, &got) == ROCKCAT_OK && got.type == 0xb8);
            rockcat_profile_free(p);
        }
        rockcat_close(dev);
    }
    return failures ? 1 : 0;
}

// a real Ryos MK Pro (firmware 1.26) read out once with 'backup'. its lights live in the two on/off sets and not in colours,
// and it says 0 where the profile count should be
static int ryos_mk_pro_checks(const char *file)
{
    int failures = 0;
    rockcat_device_info info;
    std::unique_ptr<transport> rep = transport_replay(file, &info);
    if (!rep)
        return fail("cant read the recording");
    rockcat_device *dev = device_from_transport(std::move(rep), info);
    const rockcat_caps *caps = rockcat_get_caps(dev);
    CHECK(caps && std::strcmp(caps->family, "ryos") == 0 && caps->led_count == 120 && !(caps->features & ROCKCAT_HAS_RGB));
    rockcat_profile *p[5] = {};
    for (int i = 0; i < 5; ++i)
        CHECK(rockcat_profile_read(dev, i, &p[i]) == ROCKCAT_OK && p[i]);
    CHECK(rockcat_replay_verdict(dev, 1) == ROCKCAT_OK);
    if (!p[0] || !p[1])
        return 1;
    int v = -1;
    CHECK(rockcat_profile_get_int(p[0], ROCKCAT_SET_EFFECT, &v) == ROCKCAT_OK && v == ROCKCAT_EFFECT_FULLY_LIT);
    CHECK(rockcat_profile_get_int(p[0], ROCKCAT_SET_BRIGHTNESS, &v) == ROCKCAT_OK && v == 255);
    CHECK(rockcat_profile_get_int(p[0], ROCKCAT_SET_IDLE_BRIGHTNESS, &v) == ROCKCAT_OK && v == 204);
    CHECK(rockcat_profile_get_int(p[0], ROCKCAT_SET_IDLE_MINUTES, &v) == ROCKCAT_OK && v == 15);
    CHECK(rockcat_profile_get_int(p[0], ROCKCAT_SET_MACRO_FEEDBACK, &v) == ROCKCAT_OK && v == 1);
    CHECK(rockcat_profile_get_int(p[1], ROCKCAT_SET_BRIGHTNESS, &v) == ROCKCAT_OK && v == 102);
    int lit = 0;
    for (int led = 0; led < 120; ++led) {
        int on = 0;
        rockcat_profile_get_led(p[0], led, nullptr, &on);
        lit += on;
    }
    // 111 keys of the ISO board plus 5 slots that only have a key on japanese / korean boards, the factory set lights those too
    CHECK(lit == 116);
    // the owner put the five profiles on M1 to M5
    rockcat_assignment a{};
    CHECK(rockcat_profile_get_input(p[0], 0, 0, &a) == ROCKCAT_OK && a.type == ROCKCAT_KF_PROFILE_1);
    CHECK(rockcat_profile_get_input(p[0], 2, 2, &a) == ROCKCAT_OK && a.type == ROCKCAT_KF_MUTE);
    // what goes out is what came in, the recording was made with the same code that writes
    std::vector<uint8_t> raw;
    p[0]->export_payload(raw);
    CHECK(raw.size() == 586 + 16 + 2 * 1382 && raw[586] == 0x0d && raw[602 + 4] == 1 && raw[602 + 1382 + 4] == 0);
    for (rockcat_profile *x : p)
        rockcat_profile_free(x);
    rockcat_close(dev);
    return failures ? 1 : 0;
}

// a real Sova membrane read out with 'backup' (firmware 1.27), then the pretend one: write, read back, macros in one report
static int sova_checks(const char *file)
{
    int failures = 0;
    rockcat_device_info info;
    std::unique_ptr<transport> rep = transport_replay(file, &info);
    if (!rep)
        return fail("cant read the recording");
    rockcat_device *dev = device_from_transport(std::move(rep), info);
    const rockcat_caps *caps = rockcat_get_caps(dev);
    CHECK(caps && std::strcmp(caps->family, "sova") == 0 && caps->led_count == 0);
    rockcat_profile *p[5] = {};
    for (int i = 0; i < 5; ++i)
        CHECK(rockcat_profile_read(dev, i, &p[i]) == ROCKCAT_OK && p[i]);
    CHECK(rockcat_replay_verdict(dev, 1) == ROCKCAT_OK);
    if (!p[0])
        return 1;
    int v = -1;
    CHECK(rockcat_profile_get_int(p[0], ROCKCAT_SET_EFFECT, &v) == ROCKCAT_OK && v == ROCKCAT_EFFECT_FULLY_LIT);
    CHECK(rockcat_profile_get_int(p[0], ROCKCAT_SET_BRIGHTNESS, &v) == ROCKCAT_OK && v == 255);
    CHECK(rockcat_profile_get_int(p[0], ROCKCAT_SET_IDLE_MINUTES, &v) == ROCKCAT_OK && v == 30);
    rockcat_assignment a{};
    // Q is slot 0, its Easy-Shift side is slot 10 of the Easy-Shift report. Caps Lock is Easy-Shift on this one. F1 with Fn mutes
    CHECK(rockcat_profile_get_input(p[0], 0, 0, &a) == ROCKCAT_OK && a.type == 0x14);
    CHECK(rockcat_profile_get_input(p[0], 1, 0, &a) == ROCKCAT_OK && a.type == 0x14);
    CHECK(rockcat_profile_get_input(p[0], 0, 225, &a) == ROCKCAT_OK && a.type == 0xff);
    CHECK(rockcat_profile_get_input(p[0], 2, 72, &a) == ROCKCAT_OK && a.type == ROCKCAT_KF_MUTE);
    CHECK(rockcat_profile_get_input(p[0], 0, 120, &a) == ROCKCAT_ERR_ARGUMENT); // Esc stays Esc
    for (rockcat_profile *x : p)
        rockcat_profile_free(x);
    rockcat_close(dev);

    setenv("ROCKCAT_SIM", "sova-membrane", 1);
    dev = nullptr;
    CHECK(rockcat_open(nullptr, &dev) == ROCKCAT_OK && dev);
    if (!dev)
        return 1;
    rockcat_profile *q = nullptr;
    CHECK(rockcat_profile_read(dev, 2, &q) == ROCKCAT_OK && q);
    if (!q)
        return 1;
    CHECK(rockcat_profile_set_int(q, ROCKCAT_SET_EFFECT, ROCKCAT_EFFECT_IMPULSE) == ROCKCAT_OK);
    CHECK(rockcat_profile_set_int(q, ROCKCAT_SET_EFFECT, ROCKCAT_EFFECT_WAVE) == ROCKCAT_ERR_ARGUMENT);
    CHECK(rockcat_profile_set_int(q, ROCKCAT_SET_EFFECT_SPEED, 3) == ROCKCAT_OK);
    rockcat_assignment copy{0xb8, 0x06, 0x01};
    CHECK(rockcat_profile_set_input(q, 1, 127, &copy) == ROCKCAT_OK); // A with Easy-Shift: ctrl+c
    rockcat_macro m;
    std::memset(&m, 0, sizeof m);
    std::snprintf(m.name, sizeof m.name, "hi");
    m.count = 2;
    m.keys[0] = rockcat_keystroke{0x0b, 1, 20};
    m.keys[1] = rockcat_keystroke{0x0b, 2, 20};
    CHECK(rockcat_profile_set_macro(q, 1, 0, &m) == ROCKCAT_OK);    // Q with Easy-Shift
    CHECK(rockcat_profile_set_macro(q, 0, 0, &m) == ROCKCAT_ERR_UNSUPPORTED);
    CHECK(rockcat_profile_write(dev, q) == ROCKCAT_OK);
    rockcat_profile_free(q);
    q = nullptr;
    CHECK(rockcat_profile_read(dev, 2, &q) == ROCKCAT_OK && q);
    if (q) {
        CHECK(rockcat_profile_get_int(q, ROCKCAT_SET_EFFECT, &v) == ROCKCAT_OK && v == ROCKCAT_EFFECT_IMPULSE);
        CHECK(rockcat_profile_get_int(q, ROCKCAT_SET_EFFECT_SPEED, &v) == ROCKCAT_OK && v == 3);
        CHECK(rockcat_profile_get_input(q, 1, 127, &a) == ROCKCAT_OK && a.type == 0xb8 && a.param1 == 0x06);
        rockcat_macro back;
        CHECK(rockcat_profile_get_macro(dev, q, 1, 0, &back) == ROCKCAT_OK && back.count == 2 && back.keys[1].action == 2 &&
              std::strcmp(back.name, "hi") == 0 && back.profile == 2 && back.button == 10);
        CHECK(rockcat_profile_reset_inputs(q) == ROCKCAT_OK);
        CHECK(rockcat_profile_get_input(q, 1, 127, &a) == ROCKCAT_OK && a.type == 0x04 && a.param1 == 0);
        rockcat_profile_free(q);
    }
    // one backlight, but it takes frames like the MK: one light for the engine, the mouse settings for the equalizer
    {
        const rockcat_caps *caps = rockcat_get_caps(dev);
        CHECK(caps && caps->led_count == 0 && (caps->features & ROCKCAT_HAS_DIRECT_LIGHT));
        CHECK(((rockcat_engine_effects(caps) >> ROCKCAT_EFFECT_EQUALIZER) & 1) == 1);
        const rockcat_effect_option *o = nullptr;
        const int n = rockcat_effect_options_for(caps, ROCKCAT_EFFECT_EQUALIZER, &o);
        bool m_style = false;
        for (int i = 0; i < n; ++i)
            m_style = m_style || std::strcmp(o[i].key, "m_style") == 0;
        CHECK(m_style);
        // no colours on it and one light: nothing about colours, rainbows or single keys is offered
        CHECK(rockcat_effect_option_applies(caps, 0x2f76, 0, ROCKCAT_EFFECT_EQUALIZER, "m_quiet") == 0);
        CHECK(rockcat_effect_option_applies(caps, 0x2f76, 0, ROCKCAT_EFFECT_EQUALIZER, "m_rainbow") == 0);
        CHECK(rockcat_effect_option_applies(caps, 0x2f76, 0, ROCKCAT_EFFECT_EQUALIZER, "m_floor") == 1);
        CHECK(rockcat_effect_choice_applies(caps, ROCKCAT_EFFECT_EQUALIZER, "m_style", 0) == 1);
        CHECK(rockcat_effect_choice_applies(caps, ROCKCAT_EFFECT_EQUALIZER, "m_style", 1) == 0); // colour fade
        CHECK(rockcat_effect_option_applies(caps, 0x2f76, 0, ROCKCAT_EFFECT_FIRE, "sparks") == 0);
        CHECK(rockcat_effect_option_applies(caps, 0x2f76, 0, ROCKCAT_EFFECT_FIRE, "colours") == 0);
        CHECK(rockcat_effect_choice_applies(caps, ROCKCAT_EFFECT_OPTIONS_IDLE, "idle_style", 1) == 1); // fade out
        CHECK(rockcat_effect_choice_applies(caps, ROCKCAT_EFFECT_OPTIONS_IDLE, "idle_style", 3) == 0); // starlit sky
        CHECK(rockcat_effect_choice_applies(caps, ROCKCAT_EFFECT_OPTIONS_IDLE, "wake_style", 2) == 0); // old tv
        const rockcat_color dim{255, 0x20, 0x20, 0x40};
        rockcat_color many[96] = {};
        CHECK(rockcat_direct_begin(dev) == ROCKCAT_OK);
        CHECK(rockcat_direct_frame(dev, &dim, 1) == ROCKCAT_OK);
        CHECK(rockcat_direct_frame(dev, many, 96) == ROCKCAT_ERR_ARGUMENT);
        CHECK(rockcat_direct_end(dev) == ROCKCAT_OK);
    }
    uint8_t active = 9, count = 0;
    CHECK(rockcat_set_active_profile(dev, 3) == ROCKCAT_OK);
    CHECK(rockcat_get_active_profile(dev, &active, &count) == ROCKCAT_OK && active == 3 && count == 5);
    rockcat_close(dev);
    return failures ? 1 : 0;
}

// the Lua cant be read, its settings come back from the config dir. what was written has to be what gets read
// the effects the pc draws that came later (laser to lua): each one drawn for a few seconds on a board of 22 x 6 keys
// with a key going down in the middle of it. they have to show something, and the two with a file have to cope with
// a good one, a broken one and none at all
static void put_bits(std::vector<uint8_t> &out, unsigned &hold, int &held, unsigned code, int bits)
{
    hold |= code << held;
    held += bits;
    while (held >= 8) {
        out.push_back(static_cast<uint8_t>(hold & 0xff));
        hold >>= 8;
        held -= 8;
    }
}

// a gif of 4 x 2 pixels with two pictures: all red for 0.2 s, then all blue for 0.3 s. packed the lazy way, a clear
// code in front of every pixel, which every decoder has to take
static std::string tiny_gif(const std::string &dir)
{
    std::vector<uint8_t> g = {'G', 'I', 'F', '8', '9', 'a', 4, 0, 2, 0, 0x81, 0, 0, 0, 0, 0, 255, 0, 0, 0, 0, 255, 0, 255, 0};
    const int delays[2] = {20, 30};
    for (int f = 0; f < 2; ++f) {
        const uint8_t control[] = {0x21, 0xf9, 4, 0, static_cast<uint8_t>(delays[f]), 0, 0, 0};
        g.insert(g.end(), control, control + sizeof control);
        const uint8_t image[] = {0x2c, 0, 0, 0, 0, 4, 0, 2, 0, 0, 2};
        g.insert(g.end(), image, image + sizeof image);
        std::vector<uint8_t> data;
        unsigned hold = 0;
        int held = 0;
        for (int i = 0; i < 8; ++i) {
            put_bits(data, hold, held, 4, 3);
            put_bits(data, hold, held, static_cast<unsigned>(f + 1), 3);
        }
        put_bits(data, hold, held, 5, 3);
        if (held)
            data.push_back(static_cast<uint8_t>(hold & 0xff));
        g.push_back(static_cast<uint8_t>(data.size()));
        g.insert(g.end(), data.begin(), data.end());
        g.push_back(0);
    }
    g.push_back(0x3b);
    const std::string path = dir + "/tiny.gif";
    FILE *out = std::fopen(path.c_str(), "wb");
    if (out) {
        std::fwrite(g.data(), 1, g.size(), out);
        std::fclose(out);
    }
    return path;
}

static int effects_checks(const std::string &dir)
{
    int failures = 0;
    {
        // the Kone AIMO: hardware effect and engine as two choices like everywhere else. the engine's goes in as AIMO
        setenv("ROCKCAT_SIM", "kone-aimo-remastered", 1);
        rockcat_device *dev = nullptr;
        rockcat_profile *p = nullptr;
        CHECK(rockcat_open(nullptr, &dev) == ROCKCAT_OK && dev && rockcat_profile_read(dev, 0, &p) == ROCKCAT_OK && p);
        if (p) {
            int e = -1, by = 0, hw = -1;
            CHECK(rockcat_profile_set_hardware_effect(p, ROCKCAT_EFFECT_BREATHING) == ROCKCAT_OK);
            CHECK(rockcat_profile_set_engine(p, 1, ROCKCAT_EFFECT_FIRE) == ROCKCAT_OK);
            CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_EFFECT, &e) == ROCKCAT_OK && e == ROCKCAT_EFFECT_AIMO);
            CHECK(rockcat_profile_get_effect(p, &e, &by) == ROCKCAT_OK && e == ROCKCAT_EFFECT_FIRE && by == 1);
            CHECK(rockcat_profile_get_hardware_effect(p, &hw) == ROCKCAT_OK && hw == ROCKCAT_EFFECT_BREATHING);
            CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_EFFECT, ROCKCAT_EFFECT_FIRE) == ROCKCAT_ERR_UNSUPPORTED);
            CHECK(rockcat_profile_set_engine(p, 0, -1) == ROCKCAT_OK);
            CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_EFFECT, &e) == ROCKCAT_OK && e == ROCKCAT_EFFECT_BREATHING);
            // the equalizer of a mouse: no bars, and the meter only with enough lights
            const rockcat_effect_option *o = nullptr;
            const int n = rockcat_effect_options_for(rockcat_get_caps(dev), ROCKCAT_EFFECT_EQUALIZER, &o);
            CHECK(n > 0 && o && std::strcmp(o[0].key, "m_style") == 0 && std::strstr(o[0].choices, "Two bars"));
            CHECK(rockcat_effect_option_set(ROCKCAT_PID_KONE_AIMO_REMASTERED, 0, ROCKCAT_EFFECT_EQUALIZER, "m_style", 1) == ROCKCAT_OK);
            CHECK(rockcat_effect_option_get(ROCKCAT_PID_KONE_AIMO_REMASTERED, 0, ROCKCAT_EFFECT_EQUALIZER, "m_style") == 1);
            // only what counts with the others as they are: colour fade has no "brightness when silent", the rainbow
            // takes the place of the two colours. a keyboard has the volume ones only on "Volume only"
            const rockcat_caps *kc = rockcat_get_caps(dev);
            const uint16_t kp = ROCKCAT_PID_KONE_AIMO_REMASTERED;
            CHECK(rockcat_effect_option_applies(kc, kp, 0, ROCKCAT_EFFECT_EQUALIZER, "m_floor") == 0);
            CHECK(rockcat_effect_option_applies(kc, kp, 0, ROCKCAT_EFFECT_EQUALIZER, "m_quiet") == 1);
            CHECK(rockcat_effect_option_applies(kc, kp, 0, ROCKCAT_EFFECT_EQUALIZER, "m_hue") == 0);
            // flipping is for bars: not for colour fade, and not for a mouse whose lights are only left and right
            CHECK(rockcat_effect_option_applies(kc, kp, 0, ROCKCAT_EFFECT_EQUALIZER, "m_flip") == 0);
            CHECK(rockcat_effect_option_set(kp, 0, ROCKCAT_EFFECT_EQUALIZER, "m_style", 3) == ROCKCAT_OK);
            CHECK(rockcat_effect_option_applies(kc, kp, 0, ROCKCAT_EFFECT_EQUALIZER, "m_flip") == 1);
            rockcat_caps pairs = *kc;
            pairs.features |= ROCKCAT_DIRECT_PAIRS;
            CHECK(rockcat_effect_option_applies(&pairs, kp, 0, ROCKCAT_EFFECT_EQUALIZER, "m_flip") == 0);
            CHECK(rockcat_effect_option_applies(nullptr, 0x2fda, 3, ROCKCAT_EFFECT_EQUALIZER, "flip") == 1);
            CHECK(rockcat_effect_option_set(kp, 0, ROCKCAT_EFFECT_EQUALIZER, "m_style", 1) == ROCKCAT_OK);
            CHECK(rockcat_effect_option_set(kp, 0, ROCKCAT_EFFECT_EQUALIZER, "m_rainbow", 1) == ROCKCAT_OK);
            CHECK(rockcat_effect_option_applies(kc, kp, 0, ROCKCAT_EFFECT_EQUALIZER, "m_quiet") == 0);
            CHECK(rockcat_effect_option_applies(kc, kp, 0, ROCKCAT_EFFECT_EQUALIZER, "m_hue") == 1);
            CHECK(rockcat_effect_option_applies(nullptr, 0x2fda, 3, ROCKCAT_EFFECT_EQUALIZER, "v_style") == 0);
            CHECK(rockcat_effect_option_applies(nullptr, 0x2fda, 3, ROCKCAT_EFFECT_EQUALIZER, "bar_colour") == 1);
            CHECK(rockcat_effect_option_set(0x2fda, 3, ROCKCAT_EFFECT_EQUALIZER, "style", 2) == ROCKCAT_OK);
            CHECK(rockcat_effect_option_applies(nullptr, 0x2fda, 3, ROCKCAT_EFFECT_EQUALIZER, "v_style") == 1);
            CHECK(rockcat_effect_option_applies(nullptr, 0x2fda, 3, ROCKCAT_EFFECT_EQUALIZER, "bar_colour") == 0);
            // how fast and how much it adjusts only matters while it does, on a mouse and on a keyboard
            // (off until somebody turns it on)
            const std::pair<const rockcat_caps *, uint16_t> both[] = {{kc, kp}, {nullptr, 0x2fda}};
            for (const auto &d : both) {
                for (int on : {0, 1}) {
                    if (on)
                        CHECK(rockcat_effect_option_set(d.second, 3, ROCKCAT_EFFECT_EQUALIZER, "auto", 1) == ROCKCAT_OK);
                    CHECK(rockcat_effect_option_applies(d.first, d.second, 3, ROCKCAT_EFFECT_EQUALIZER, "auto") == 1);
                    for (const char *key : {"adapt", "depth"})
                        CHECK(rockcat_effect_option_applies(d.first, d.second, 3, ROCKCAT_EFFECT_EQUALIZER, key) == on);
                }
            }
            {
                // a beat: one loud chunk in ten, the rest at 60%. twenty seconds of it (43 chunks a second)
                auto beat = [](double volume, int chunks) {
                    std::vector<double> v;
                    for (int i = 0; i < chunks; ++i)
                        v.push_back(volume * (i % 10 == 9 ? 1.0 : 0.6));
                    return v;
                };
                auto ends = [](const std::vector<kb_heard> &h) { // the quietest and the loudest of the last ten
                    double lo = 1, hi = 0;
                    for (size_t i = h.size() - 10; i < h.size(); ++i) {
                        lo = std::min(lo, h[i].band);
                        hi = std::max(hi, h[i].band);
                    }
                    return std::make_pair(lo, hi);
                };
                // ten times quieter comes out the same, unless it is told not to adjust
                const auto loud = ends(kb_fx_pretend_listen({{"auto", 1}}, beat(1.0, 860))), quiet = ends(kb_fx_pretend_listen({{"auto", 1}}, beat(0.1, 860)));
                CHECK(loud.second > 0.95 && std::fabs(loud.first - quiet.first) < 0.02 && std::fabs(loud.second - quiet.second) < 0.02);
                CHECK(ends(kb_fx_pretend_listen({}, beat(0.1, 860))).second < 0.7 * ends(kb_fx_pretend_listen({}, beat(0.3, 860))).second);
                // more contrast, more room between the beat and what is behind it. a tone that just stays on never goes dark
                const auto flat = ends(kb_fx_pretend_listen({{"auto", 1}, {"depth", 0}}, beat(1.0, 860))), deep = ends(kb_fx_pretend_listen({{"auto", 1}, {"depth", 100}}, beat(1.0, 860)));
                CHECK(flat.first > loud.first + 0.05 && loud.first > deep.first + 0.05 && deep.second > 0.95);
                CHECK(ends(kb_fx_pretend_listen({{"auto", 1}, {"depth", 100}}, std::vector<double>(4300, 0.5))).first > 0.95);
                // loud, then ten times quieter for three seconds: fast is over it by then, slow is not
                std::vector<double> drop = beat(1.0, 430);
                for (double v : beat(0.1, 130))
                    drop.push_back(v);
                CHECK(ends(kb_fx_pretend_listen({{"auto", 1}, {"adapt", 20}}, drop)).second > 0.9);
                CHECK(ends(kb_fx_pretend_listen({{"auto", 1}, {"adapt", 1}}, drop)).second < 0.2);
                CHECK(kb_fx_pretend_listen({{"auto", 1}, {"adapt", 20}}, drop).back().loud > 0.3 && kb_fx_pretend_listen({{"auto", 1}, {"adapt", 1}}, drop).back().loud < 0.2);
                // silence is silence
                drop.insert(drop.end(), 200, 0.0);
                const kb_heard end = kb_fx_pretend_listen({{"auto", 1}}, drop).back();
                CHECK(end.band == 0 && end.loud < 0.001);
            }
            // a board without colours (Sova MK) gets no choice that is about colours, the key colours stay
            rockcat_caps grey{};
            grey.kind = ROCKCAT_KIND_KEYBOARD;
            grey.features = ROCKCAT_HAS_LED_BRIGHTNESS;
            CHECK(rockcat_effect_choice_applies(&grey, ROCKCAT_EFFECT_EQUALIZER, "style", 1) == 0);
            CHECK(rockcat_effect_choice_applies(&grey, ROCKCAT_EFFECT_EQUALIZER, "style", 2) == 1);
            CHECK(rockcat_effect_choice_applies(&grey, ROCKCAT_EFFECT_EQUALIZER, "v_style", 2) == 0);
            CHECK(rockcat_effect_choice_applies(&grey, ROCKCAT_EFFECT_RIPPLE, "ring", 1) == 1);
            CHECK(rockcat_effect_choice_applies(&grey, ROCKCAT_EFFECT_RIPPLE, "ring", 2) == 0);
            CHECK(rockcat_effect_choice_applies(kc, ROCKCAT_EFFECT_RIPPLE, "ring", 2) == 1);
            rockcat_profile_free(p);
        }
        if (dev)
            rockcat_close(dev);
        unsetenv("ROCKCAT_SIM");
    }
    kb_board board;
    const int cols = 22, rows = 6;
    board.leds = cols * rows;
    board.aspect = 0.3;
    for (int r = 0; r < rows; ++r)
        for (int c = 0; c < cols; ++c) {
            board.x.push_back(c / (cols - 1.0));
            board.y.push_back(r / (rows - 1.0));
            board.base.push_back(rockcat_color{255, 0, 40, 200});
        }
    const int middle = 2 * cols + 10;
    auto options = [](int effect) {
        std::map<std::string, int> o;
        const rockcat_effect_option *list = nullptr;
        for (int i = 0, n = rockcat_effect_options(effect, &list); i < n; ++i)
            o[list[i].key] = list[i].fallback;
        return o;
    };
    // how many keys ever showed anything but black, and how many ever changed, over four seconds of it
    auto play = [&](kb_fx *fx, int *lit, int *moved) {
        std::vector<rockcat_color> frame(static_cast<size_t>(board.leds)), first;
        std::vector<char> was_lit(frame.size(), 0), has_moved(frame.size(), 0);
        for (int n = 0; n < 240; ++n) {
            const double t = n / 60.0;
            if (n == 30)
                kb_fx_key(fx, board, middle, true, t);
            if (n == 120)
                kb_fx_key(fx, board, middle, false, t);
            kb_fx_render(fx, board, t, 1 / 60.0, frame.data());
            if (n == 0)
                first = frame;
            for (size_t k = 0; k < frame.size(); ++k) {
                was_lit[k] |= frame[k].r || frame[k].g || frame[k].b;
                has_moved[k] |= frame[k].r != first[k].r || frame[k].g != first[k].g || frame[k].b != first[k].b;
            }
        }
        *lit = static_cast<int>(std::count(was_lit.begin(), was_lit.end(), 1));
        *moved = static_cast<int>(std::count(has_moved.begin(), has_moved.end(), 1));
    };
    int lit = 0, moved = 0;
    for (int effect : {ROCKCAT_EFFECT_LASER, ROCKCAT_EFFECT_FERROFLUID, ROCKCAT_EFFECT_WATER, ROCKCAT_EFFECT_RAIN, ROCKCAT_EFFECT_CRT,
                       ROCKCAT_EFFECT_SPOTLIGHT, ROCKCAT_EFFECT_BANNER}) {
        std::fprintf(stderr, "%s\n", rockcat_effect_name(static_cast<uint8_t>(effect)));
        CHECK(rockcat_effect_options(effect, nullptr) > 0);
        kb_fx *fx = kb_fx_new();
        kb_fx_setup(fx, effect, options(effect));
        play(fx, &lit, &moved);
        CHECK(lit > 10 && moved > 5);
        kb_fx_free(fx);
    }
    // the strobe: one colour on the whole board, then the other, as often as asked when every frame comes when its due
    {
        std::map<std::string, int> o = options(ROCKCAT_EFFECT_STROBE);
        o["colour1"] = 0xff0000;
        o["colour2"] = 0x0000ff;
        std::vector<rockcat_color> frame(static_cast<size_t>(board.leds));
        // how many times the colour changes in two seconds. slowest = what a frame takes at least on the device
        auto flips = [&](int rate, int slowest) {
            o["rate"] = rate;
            kb_fx *fx = kb_fx_new();
            kb_fx_setup(fx, ROCKCAT_EFFECT_STROBE, o);
            int n = 0, ms = 0;
            bool red = true;
            while (ms < 2000) {
                kb_fx_render(fx, board, ms / 1000.0, 0.01, frame.data());
                const bool now = frame[0].r == 255;
                for (const rockcat_color &c : frame)
                    CHECK(c.r == (now ? 255 : 0) && c.g == 0 && c.b == (now ? 0 : 255));
                n += now != red;
                red = now;
                const int wait = kb_fx_frame_ms(fx);
                CHECK(wait >= 1 && wait <= 33);
                ms += std::max(wait, slowest);
            }
            kb_fx_free(fx);
            return n;
        };
        CHECK(std::abs(flips(2, 1) - 8) <= 1);
        CHECK(std::abs(flips(15, 1) - 60) <= 2);
        CHECK(std::abs(flips(50, 1) - 200) <= 2);
        // a device that needs 27 ms for a frame flips on every one of them
        CHECK(std::abs(flips(50, 27) - 2000 / 27) <= 2);
        // everything else keeps its thirtieth of a second
        kb_fx *fx = kb_fx_new();
        kb_fx_setup(fx, ROCKCAT_EFFECT_WAVE, options(ROCKCAT_EFFECT_WAVE));
        CHECK(kb_fx_frame_ms(fx) == 33);
        kb_fx_free(fx);
    }
    // the banner. the font first: small letters are big ones, umlauts stay, other accents go, rubbish is a question mark
    {
        auto same = [](const std::string &a, const std::string &b) {
            const std::vector<kb_glyph> l = kb_font_text(a, false), r = kb_font_text(b, false);
            bool eq = l.size() == r.size();
            for (size_t i = 0; eq && i < l.size(); ++i)
                eq = l[i].width == r[i].width && std::strcmp(l[i].rows, r[i].rows) == 0;
            return eq;
        };
        CHECK(same("rockcat", "ROCKCAT") && same("\xc3\xa4", "\xc3\x84") && !same("\xc3\xa4", "a") && same("\xc3\xa9", "E"));
        CHECK(same("\xff", "?") && same("\xe2\x82", "??") && same("\xf0\x9f\x98\x80", "?") && kb_font_text("", false).empty());
        for (int c = 32; c < 127; ++c)
            for (bool tall : {false, true})
                for (const kb_glyph &g : kb_font_text(std::string(1, static_cast<char>(c)), tall))
                    CHECK(g.width > 0 && g.height == (tall ? 5 : 4) && std::strlen(g.rows) == static_cast<size_t>(g.width * g.height));
        // the text itself: there is one before anybody typed, and it comes back as it went in
        char text[64] = "";
        CHECK(rockcat_effect_text_get(0x2fda, 2, ROCKCAT_EFFECT_BANNER, "text", text, sizeof text) > 0 && text[0]);
        CHECK(rockcat_effect_text_set(0x2fda, 2, ROCKCAT_EFFECT_BANNER, "text", " a = b; #1") == ROCKCAT_OK);
        CHECK(rockcat_effect_text_get(0x2fda, 2, ROCKCAT_EFFECT_BANNER, "text", text, sizeof text) == 10 && std::strcmp(text, " a = b; #1") == 0);
        CHECK(kb_fx_texts(0x2fda, 2, ROCKCAT_EFFECT_BANNER)["text"] == " a = b; #1");
        CHECK(rockcat_effect_options_reset(0x2fda, 2, ROCKCAT_EFFECT_BANNER) == ROCKCAT_OK);

        std::vector<rockcat_color> frame(static_cast<size_t>(board.leds));
        std::map<std::string, int> o = options(ROCKCAT_EFFECT_BANNER);
        // one word standing still in the middle is exactly its letter: an N on the four rows under the F keys
        o["move"] = 2;
        o["colour"] = 0xff0000;
        kb_fx *fx = kb_fx_new();
        kb_fx_setup(fx, ROCKCAT_EFFECT_BANNER, o, {{"text", "N"}});
        for (int n = 0; n < 48; ++n)
            kb_fx_render(fx, board, n / 60.0, 1 / 60.0, frame.data());
        std::string picture;
        for (int r = 0; r < rows; ++r)
            for (int c = 9; c < 13; ++c)
                picture += frame[static_cast<size_t>(r * cols + c)].r > 128 ? '#' : '.';
        CHECK(picture == "...." + std::string(kb_font_text("N", false)[0].rows) + "....");
        kb_fx_free(fx);
        // running through, at an angle too: a key is the text colour or the background, never something in between
        o["move"] = 0;
        for (int angle : {0, 20, 90}) {
            o["angle"] = angle;
            fx = kb_fx_new();
            kb_fx_setup(fx, ROCKCAT_EFFECT_BANNER, o, {{"text", "SHARP"}});
            for (int n = 0; n < 300; ++n) {
                kb_fx_render(fx, board, n / 30.0, 1 / 30.0, frame.data());
                for (const rockcat_color &c : frame)
                    CHECK(c.r == 0 || c.r == 255);
            }
            kb_fx_free(fx);
        }
        // every movement with every style from all around: something shows up, and a text that runs through is gone in between
        for (int move = 0; move < 3; ++move)
            for (int style = 0; style < 7; ++style)
                for (int angle = 0; angle < 360; angle += 45)
                    for (int turn = 0; turn < 2; ++turn) {
                        // (all seven styles on two of the angles is plenty)
                        if (style && angle != 0 && angle != 135)
                            continue;
                        o["move"] = move;
                        o["style"] = style;
                        o["angle"] = angle;
                        o["turn"] = turn;
                        fx = kb_fx_new();
                        kb_fx_setup(fx, ROCKCAT_EFFECT_BANNER, o, {{"text", "HI YOU"}});
                        int seen = 0, empty = 0;
                        for (int n = 0; n < 400; ++n) {
                            kb_fx_render(fx, board, n / 30.0, 1 / 30.0, frame.data());
                            int on = 0;
                            for (const rockcat_color &c : frame)
                                on += c.r > 128;
                            seen = std::max(seen, on);
                            empty += on == 0;
                        }
                        CHECK(seen >= 5 && (move == 1 || empty > 0));
                        kb_fx_free(fx);
                    }
        // nothing but spaces has no words, and is no reason to fall over
        fx = kb_fx_new();
        kb_fx_setup(fx, ROCKCAT_EFFECT_BANNER, o, {{"text", "   "}});
        for (int n = 0; n < 100; ++n)
            kb_fx_render(fx, board, n / 30.0, 1 / 30.0, frame.data());
        kb_fx_free(fx);
    }
    // the laser stays in the row of the key that shot it
    {
        kb_fx *fx = kb_fx_new();
        std::map<std::string, int> o = options(ROCKCAT_EFFECT_LASER);
        o["base"] = 1;
        o["base_level"] = 0;
        kb_fx_setup(fx, ROCKCAT_EFFECT_LASER, o);
        std::vector<rockcat_color> frame(static_cast<size_t>(board.leds));
        kb_fx_render(fx, board, 0, 1 / 60.0, frame.data());
        kb_fx_key(fx, board, middle, true, 0.01);
        int in_row = 0, elsewhere = 0;
        for (int n = 1; n < 40; ++n) {
            kb_fx_render(fx, board, n / 60.0, 1 / 60.0, frame.data());
            for (int k = 0; k < board.leds; ++k)
                if (frame[static_cast<size_t>(k)].r || frame[static_cast<size_t>(k)].g || frame[static_cast<size_t>(k)].b)
                    ++(k / cols == 2 ? in_row : elsewhere);
        }
        CHECK(in_row > 20 && elsewhere == 0);
        kb_fx_free(fx);
    }
    // wave: the middle can be moved. out from the left edge every key of a column is the same no more, a key at the
    // far left and one at the far right differ where with the middle in the middle they are alike
    {
        kb_fx *fx = kb_fx_new();
        std::map<std::string, int> o = options(ROCKCAT_EFFECT_WAVE);
        o["direction"] = 1;
        std::vector<rockcat_color> frame(static_cast<size_t>(board.leds));
        kb_fx_setup(fx, ROCKCAT_EFFECT_WAVE, o);
        kb_fx_render(fx, board, 1, 1 / 60.0, frame.data());
        const size_t left = 2 * cols, right = 2 * cols + cols - 1;
        CHECK(frame[left].r == frame[right].r && frame[left].g == frame[right].g && frame[left].b == frame[right].b);
        o["centre_x"] = 20;
        kb_fx_setup(fx, ROCKCAT_EFFECT_WAVE, o);
        kb_fx_render(fx, board, 1, 1 / 60.0, frame.data());
        CHECK(frame[left].r != frame[right].r || frame[left].g != frame[right].g || frame[left].b != frame[right].b);
        kb_fx_free(fx);
    }
    // gif: red, then blue, and again
    {
        const std::string path = tiny_gif(dir);
        kb_gif g = kb_gif_load(path);
        CHECK(g.error.empty() && g.frames.size() == 2 && g.width == 4 && g.height == 2 && std::fabs(g.length - 0.5) < 1e-9);
        double r = 0, gr = 0, b = 0;
        g.at(0.1, 0.5, 0.5, &r, &gr, &b);
        CHECK(r == 1 && gr == 0 && b == 0);
        g.at(0.3, 0.5, 0.5, &r, &gr, &b);
        CHECK(r == 0 && gr == 0 && b == 1);
        g.at(0.6, 0.5, 0.5, &r, &gr, &b);
        CHECK(r == 1 && b == 0);
        CHECK(!kb_gif_load(dir + "/none.gif").error.empty() && !kb_gif_load("").error.empty());
        // cut off anywhere, or with rubbish in it, it must come back with an error or with what was whole. never crash
        FILE *in = std::fopen(path.c_str(), "rb");
        std::vector<uint8_t> whole(512);
        whole.resize(in ? std::fread(whole.data(), 1, whole.size(), in) : 0);
        if (in)
            std::fclose(in);
        for (size_t cut = 0; cut < whole.size(); ++cut) {
            const std::string broken = dir + "/broken.gif";
            FILE *out = std::fopen(broken.c_str(), "wb");
            std::fwrite(whole.data(), 1, cut, out);
            std::fclose(out);
            kb_gif part = kb_gif_load(broken);
            CHECK(part.frames.size() <= 2 && (part.error.empty() != part.frames.empty()));
            std::vector<uint8_t> junk = whole;
            junk[cut] ^= 0x5a;
            out = std::fopen(broken.c_str(), "wb");
            std::fwrite(junk.data(), 1, junk.size(), out);
            std::fclose(out);
            kb_gif_load(broken);
        }
        kb_fx *fx = kb_fx_new();
        kb_fx_setup(fx, ROCKCAT_EFFECT_GIF, options(ROCKCAT_EFFECT_GIF), {{"file", path}});
        std::vector<rockcat_color> frame(static_cast<size_t>(board.leds));
        kb_fx_render(fx, board, 0.1, 1 / 60.0, frame.data());
        CHECK(frame[static_cast<size_t>(middle)].r == 255 && frame[static_cast<size_t>(middle)].b == 0 && kb_fx_error(fx).empty());
        kb_fx_render(fx, board, 0.3, 1 / 60.0, frame.data());
        CHECK(frame[static_cast<size_t>(middle)].r == 0 && frame[static_cast<size_t>(middle)].b == 255);
        kb_fx_setup(fx, ROCKCAT_EFFECT_GIF, options(ROCKCAT_EFFECT_GIF), {{"file", dir + "/none.gif"}});
        kb_fx_render(fx, board, 0.4, 1 / 60.0, frame.data());
        CHECK(!kb_fx_error(fx).empty());
        kb_fx_free(fx);
    }
    // the text options: a file goes in and comes out, a number option is no text, a line break is not taken
    {
        char text[64] = "";
        CHECK(rockcat_effect_text_set(0x2fda, 1, ROCKCAT_EFFECT_GIF, "file", "/some/where.gif") == ROCKCAT_OK);
        CHECK(rockcat_effect_text_get(0x2fda, 1, ROCKCAT_EFFECT_GIF, "file", text, sizeof text) == 15 && std::strcmp(text, "/some/where.gif") == 0);
        CHECK(rockcat_effect_text_set(0x2fda, 1, ROCKCAT_EFFECT_GIF, "speed", "x") == ROCKCAT_ERR_ARGUMENT);
        CHECK(rockcat_effect_text_set(0x2fda, 1, ROCKCAT_EFFECT_GIF, "file", "a\nb") == ROCKCAT_ERR_ARGUMENT);
        CHECK(rockcat_effect_text_get(0x2fda, 1, ROCKCAT_EFFECT_LUA, "error", text, sizeof text) == 0);
        // reset: one effect goes back to how it comes and the others keep theirs, reset all takes everything of that
        // profile, and another profile or device never hears of it
        CHECK(rockcat_effect_option_set(0x2fda, 1, ROCKCAT_EFFECT_WAVE, "speed", 33) == ROCKCAT_OK);
        CHECK(rockcat_effect_option_set(0x2fda, 1, ROCKCAT_EFFECT_FIRE, "speed", 44) == ROCKCAT_OK);
        CHECK(rockcat_effect_option_set(0x2fda, 2, ROCKCAT_EFFECT_FIRE, "speed", 55) == ROCKCAT_OK);
        CHECK(rockcat_effect_option_set(0x2f94, 1, ROCKCAT_EFFECT_FIRE, "speed", 66) == ROCKCAT_OK);
        CHECK(rockcat_effect_option_set(0x2fda, 1, ROCKCAT_EFFECT_OPTIONS_IDLE, "idle_after", 300) == ROCKCAT_OK);
        CHECK(rockcat_effect_options_reset(0x2fda, 1, ROCKCAT_EFFECT_WAVE) == ROCKCAT_OK);
        CHECK(rockcat_effect_option_get(0x2fda, 1, ROCKCAT_EFFECT_WAVE, "speed") == 8);
        CHECK(rockcat_effect_option_get(0x2fda, 1, ROCKCAT_EFFECT_FIRE, "speed") == 44);
        CHECK(rockcat_effect_options_reset(0x2fda, 1, ROCKCAT_EFFECT_SNAKE) == ROCKCAT_ERR_ARGUMENT);
        CHECK(rockcat_effect_options_reset(0x2fda, 1, ROCKCAT_EFFECT_OPTIONS_ALL) == ROCKCAT_OK);
        CHECK(rockcat_effect_option_get(0x2fda, 1, ROCKCAT_EFFECT_FIRE, "speed") == 10);
        CHECK(rockcat_effect_option_get(0x2fda, 1, ROCKCAT_EFFECT_OPTIONS_IDLE, "idle_after") == 900);
        CHECK(rockcat_effect_text_get(0x2fda, 1, ROCKCAT_EFFECT_GIF, "file", text, sizeof text) == 0);
        CHECK(rockcat_effect_option_get(0x2fda, 2, ROCKCAT_EFFECT_FIRE, "speed") == 55);
        CHECK(rockcat_effect_option_get(0x2f94, 1, ROCKCAT_EFFECT_FIRE, "speed") == 66);
    }
    // lua, if there is one on this computer: a script that lights the key that is held and dims the rest
    {
        const std::string path = dir + "/test.lua";
        auto write = [&](const char *text) {
            FILE *out = std::fopen(path.c_str(), "w");
            std::fputs(text, out);
            std::fclose(out);
        };
        write("held = {}\n"
              "function key(i, down, t) held[i] = down end\n"
              "function render(t, dt)\n"
              "  for i = 1, leds do\n"
              "    if keys[i] then\n"
              "      local r, g, b = get(i)\n"
              "      if held[i] then set(i, 1, 1, 1) else set(i, r * 0.5, g * 0.5, b * 0.5) end\n"
              "    end\n"
              "  end\n"
              "end\n");
        std::string why;
        kb_lua *probe = kb_lua_open(path, board.leds, board.x.data(), board.y.data(), board.aspect, &why);
        if (!probe && why.find("not installed") != std::string::npos) {
            std::fprintf(stderr, "no lua here, that part is skipped\n");
        } else {
            CHECK(probe && why.empty());
            kb_lua_close(probe);
            kb_fx *fx = kb_fx_new();
            std::vector<rockcat_color> frame(static_cast<size_t>(board.leds));
            kb_fx_setup(fx, ROCKCAT_EFFECT_LUA, options(ROCKCAT_EFFECT_LUA), {{"file", path}});
            kb_fx_render(fx, board, 0, 1 / 60.0, frame.data());
            CHECK(kb_fx_error(fx).empty());
            CHECK(frame[0].r == 0 && frame[0].g == 20 && frame[0].b == 100);
            kb_fx_key(fx, board, middle, true, 0.1);
            kb_fx_render(fx, board, 0.1, 1 / 60.0, frame.data());
            CHECK(frame[static_cast<size_t>(middle)].r == 255 && frame[static_cast<size_t>(middle)].g == 255 && frame[0].b == 100);
            kb_fx_free(fx);
            // mistakes: one lua finds when it reads the file, one that only shows when it runs, one that never ends, and
            // things a lighting effect has no business with. each ends in an error and a board that still shows something
            const char *const bad[] = {"function render(t, dt) set(1, 1 end\n", "function render(t, dt) nothing.here = 1 end\n",
                                       "function render(t, dt) while true do end end\n", "io.write('x')\nfunction render(t, dt) end\n",
                                       "x = 1\n"};
            for (const char *text : bad) {
                write(text);
                fx = kb_fx_new();
                kb_fx_setup(fx, ROCKCAT_EFFECT_LUA, options(ROCKCAT_EFFECT_LUA), {{"file", path}});
                kb_fx_render(fx, board, 0, 1 / 60.0, frame.data());
                CHECK(!kb_fx_error(fx).empty());
                CHECK(frame[0].b > 0);
                kb_fx_free(fx);
            }
        }
    }
    return failures ? 1 : 0;
}

// not a test: draws an effect as text, a few pictures of a 44 x 6 board, to look at what it does without a keyboard.
// "effects-look EFFECT [HOLD]": HOLD = a key in the middle is held from second 1 to second 3 (1, the default) or not (0)
static int effects_look(int effect, bool hold)
{
    kb_board board;
    const int cols = 44, rows = 6;
    board.leds = cols * rows;
    board.aspect = 0.3;
    for (int r = 0; r < rows; ++r)
        for (int c = 0; c < cols; ++c) {
            board.x.push_back(c / (cols - 1.0));
            board.y.push_back(r / (rows - 1.0));
            board.base.push_back(rockcat_color{255, 0, 0, 0});
        }
    std::map<std::string, int> o;
    const rockcat_effect_option *list = nullptr;
    for (int i = 0, n = rockcat_effect_options(effect, &list); i < n; ++i)
        o[list[i].key] = list[i].fallback;
    o["base"] = 1;
    o["base_colour"] = 0;
    kb_fx *fx = kb_fx_new();
    kb_fx_setup(fx, effect, o);
    std::vector<rockcat_color> frame(static_cast<size_t>(board.leds));
    const int key = 1 * cols + 34;
    for (int n = 0; n <= 480; ++n) {
        const double t = n / 60.0;
        if (hold && n == 60)
            kb_fx_key(fx, board, key, true, t);
        if (hold && n == 180)
            kb_fx_key(fx, board, key, false, t);
        // and a second one on the other side, a bit later, to see things split
        if (hold && n == 90)
            kb_fx_key(fx, board, 3 * cols + 6, true, t);
        if (hold && n == 180)
            kb_fx_key(fx, board, 3 * cols + 6, false, t);
        kb_fx_render(fx, board, t, 1 / 60.0, frame.data());
        if (n % 20 != 0)
            continue;
        std::printf("t=%.2f%s\n", t, hold && n >= 60 && n < 180 ? "  (key held at X)" : "");
        for (int r = 0; r < rows; ++r) {
            for (int c = 0; c < cols; ++c) {
                const rockcat_color &px = frame[static_cast<size_t>(r * cols + c)];
                const int v = std::max({px.r, px.g, px.b});
                const bool white = std::min({px.r, px.g, px.b}) > 150;
                std::putchar(hold && n >= 60 && n < 180 && r * cols + c == key ? 'X' : white ? '#' : " .:-=+*%@"[v * 8 / 255]);
            }
            std::putchar('\n');
        }
    }
    kb_fx_free(fx);
    return 0;
}

static int lua_checks()
{
    int failures = 0;
    setenv("ROCKCAT_SIM", "lua", 1);
    rockcat_device *dev = nullptr;
    CHECK(rockcat_open(nullptr, &dev) == ROCKCAT_OK && dev);
    if (!dev)
        return 1;
    rockcat_profile *p = nullptr;
    CHECK(rockcat_profile_read(dev, 0, &p) == ROCKCAT_OK && p);
    if (!p)
        return 1;
    int v = -1, x = 0, en = 0;
    CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_DPI_ACTIVE, &v) == ROCKCAT_OK && v == 2);
    CHECK(rockcat_profile_get_dpi(p, 3, &x, nullptr, &en) == ROCKCAT_OK && x == 1250 && en == 1);
    CHECK(rockcat_profile_set_dpi(p, 3, 1300, 1300, 1) == ROCKCAT_ERR_ARGUMENT); // the steps are fixed
    CHECK(rockcat_profile_set_dpi(p, 3, 1250, 1250, 0) == ROCKCAT_OK);
    CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_POLLING_HZ, 250) == ROCKCAT_OK);
    CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_POLLING_HZ, 333) == ROCKCAT_ERR_ARGUMENT);
    CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_EFFECT, ROCKCAT_EFFECT_BREATHING) == ROCKCAT_OK);
    CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_EFFECT, ROCKCAT_EFFECT_WAVE) == ROCKCAT_ERR_ARGUMENT);
    CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_LEFT_HANDED, 1) == ROCKCAT_OK);
    rockcat_assignment a{0x85, 0, 0};
    CHECK(rockcat_profile_set_input(p, 0, 5, &a) == ROCKCAT_OK);
    rockcat_assignment key{0x20, 0, 0}; // nothing the Lua knows
    CHECK(rockcat_profile_set_input(p, 0, 5, &key) == ROCKCAT_ERR_ARGUMENT);
    CHECK(rockcat_profile_write(dev, p) == ROCKCAT_OK);
    rockcat_profile_free(p);
    p = nullptr;
    CHECK(rockcat_profile_read(dev, 0, &p) == ROCKCAT_OK && p);
    if (p) {
        CHECK(rockcat_profile_get_dpi(p, 3, nullptr, nullptr, &en) == ROCKCAT_OK && en == 0);
        CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_POLLING_HZ, &v) == ROCKCAT_OK && v == 250);
        CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_EFFECT, &v) == ROCKCAT_OK && v == ROCKCAT_EFFECT_BREATHING);
        CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_LEFT_HANDED, &v) == ROCKCAT_OK && v == 1);
        CHECK(rockcat_profile_get_input(p, 0, 5, &a) == ROCKCAT_OK && a.type == 0x85);
        // the engine: the equalizer has no number in the mouse, "on" goes in while it draws
        CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_EFFECT, ROCKCAT_EFFECT_EQUALIZER) == ROCKCAT_ERR_UNSUPPORTED);
        CHECK(rockcat_profile_set_engine(p, 1, ROCKCAT_EFFECT_EQUALIZER) == ROCKCAT_OK);
        CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_EFFECT, &v) == ROCKCAT_OK && v == ROCKCAT_EFFECT_FULLY_LIT);
        CHECK(rockcat_profile_set_engine(p, 0, -1) == ROCKCAT_OK);
        CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_EFFECT, &v) == ROCKCAT_OK && v == ROCKCAT_EFFECT_BREATHING);
        rockcat_profile_free(p);
    }
    // light from the pc: one light, levels by switching it in a thread of its own. closing the device with it running is fine
    const rockcat_caps *caps = rockcat_get_caps(dev);
    CHECK(caps && (caps->features & ROCKCAT_HAS_DIRECT_LIGHT) && ((rockcat_engine_effects(caps) >> ROCKCAT_EFFECT_EQUALIZER) & 1));
    const rockcat_color half{128, 255, 255, 255}, two[2] = {half, half};
    CHECK(rockcat_direct_begin(dev) == ROCKCAT_OK);
    CHECK(rockcat_direct_frame(dev, &half, 1) == ROCKCAT_OK);
    CHECK(rockcat_direct_frame(dev, two, 2) == ROCKCAT_ERR_ARGUMENT);
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    CHECK(rockcat_direct_end(dev) == ROCKCAT_OK);
    CHECK(rockcat_direct_frame(dev, &half, 1) == ROCKCAT_OK);
    rockcat_close(dev);
    return failures ? 1 : 0;
}

// says yes to everything and keeps the last report it got
struct emp_listener final : transport {
    std::vector<uint8_t> last;
    int get_feature(uint8_t *buf, size_t len) override
    {
        if (len >= 2)
            buf[1] = 1; // ready
        return static_cast<int>(len);
    }
    int set_feature(const uint8_t *buf, size_t len) override
    {
        last.assign(buf, buf + len);
        return static_cast<int>(len);
    }
    int read(uint8_t *, size_t, int) override { return 0; }
    void sleep_ms(int) override {}
};

// a real Kone EMP (firmware 1.17), read out with 'backup'
static int emp_checks(const char *file)
{
    int failures = 0;
    rockcat_device_info info;
    std::unique_ptr<transport> rep = transport_replay(file, &info);
    if (!rep)
        return fail("cant read the recording");
    rockcat_device *dev = device_from_transport(std::move(rep), info);
    const rockcat_caps *caps = rockcat_get_caps(dev);
    CHECK(caps && caps->tested == ROCKCAT_TESTED_HARDWARE);
    rockcat_profile *p[5] = {};
    for (int i = 0; i < 5; ++i)
        CHECK(rockcat_profile_read(dev, i, &p[i]) == ROCKCAT_OK && p[i]);
    CHECK(rockcat_replay_verdict(dev, 1) == ROCKCAT_OK);
    for (rockcat_profile *x : p)
        if (!x)
            return 1;
    int x = 0, en = -1, v = -1;
    rockcat_color c{};
    rockcat_assignment a{};
    CHECK(rockcat_profile_get_dpi(p[0], 4, &x, nullptr, &en) == ROCKCAT_OK && x == 12000 && en == 1);
    CHECK(rockcat_profile_get_int(p[0], ROCKCAT_SET_SENSITIVITY_X, &v) == ROCKCAT_OK && v == -5);
    // 37 00 6e is written next to palette colour 14, the mouse shows the palette one: 0a28ff, which looks mint on its leds
    CHECK(rockcat_profile_get_led(p[0], 0, &c, &en) == ROCKCAT_OK && c.r == 0x58 && c.g == 0xff && c.b == 0x74 && en == 1);
    // the only light with a colour of its own is the third one of profile 5: 0003bf, the 3 green make it a light blue
    CHECK(rockcat_profile_get_led(p[4], 2, &c, &en) == ROCKCAT_OK && c.r == 0x00 && c.g == 0x93 && c.b == 0xbf && en == 1);
    // palette 5, ffc800 in the firmware: lime
    CHECK(rockcat_profile_get_led(p[4], 1, &c, &en) == ROCKCAT_OK && c.r == 0xb9 && c.g == 0xff && c.b == 0x00);
    CHECK(rockcat_profile_get_int(p[2], ROCKCAT_SET_COLOR_FLOW, &v) == ROCKCAT_OK && v == 1);
    CHECK(rockcat_profile_get_input(p[0], 0, 9, &a) == ROCKCAT_OK && a.type == ROCKCAT_BT_PROFILE_UP);
    CHECK(rockcat_profile_reset_inputs(p[0]) == ROCKCAT_OK);
    CHECK(rockcat_profile_get_input(p[0], 0, 9, &a) == ROCKCAT_OK && a.type == ROCKCAT_BT_DPI_UP);
    // every colour goes in as an own one, matched to the leds (white 1207ff, cyan 0007ff, blue with a bit of green: pure blue)
    uint8_t raw[8192] = {};
    const size_t n = sizeof raw;
    CHECK(rockcat_profile_set_led(p[4], 2, rockcat_color{255, 0x00, 0x48, 0xff}, 1) == ROCKCAT_OK);
    CHECK(rockcat_profile_get_led(p[4], 2, &c, &en) == ROCKCAT_OK && c.r == 0x00 && c.g == 0x00 && c.b == 0xff && en == 1);
    CHECK(rockcat_profile_export(p[4], raw, n) > 0 && raw[8 + 31] == 0x1e && (raw[8 + 19] & 0x40));
    CHECK(rockcat_profile_set_led(p[4], 2, rockcat_color{255, 0xff, 0xff, 0xff}, 1) == ROCKCAT_OK);
    CHECK(rockcat_profile_export(p[4], raw, n) > 0 && raw[8 + 32] == 0x12 && raw[8 + 33] == 0x07 && raw[8 + 34] == 0xff);
    CHECK(rockcat_profile_set_led(p[4], 2, rockcat_color{255, 0x00, 0xff, 0xff}, 1) == ROCKCAT_OK);
    CHECK(rockcat_profile_export(p[4], raw, n) > 0 && raw[8 + 32] == 0x00 && raw[8 + 33] == 0x07 && raw[8 + 34] == 0xff);
    for (rockcat_profile *q : p)
        rockcat_profile_free(q);
    rockcat_close(dev);

    // frames: matched to the leds the same way, pure colours stay. two leds are one side
    auto *ear = new emp_listener;
    dev = device_from_transport(std::unique_ptr<transport>(ear), info);
    const rockcat_color blue{255, 0x00, 0x48, 0xff}, white{255, 255, 255, 255}, red{255, 255, 0, 0}, dark{255, 0, 0, 0};
    const rockcat_color one[4] = {blue, blue, white, white}, two[4] = {red, red, dark, dark};
    CHECK(rockcat_direct_frame(dev, one, 4) == ROCKCAT_OK);
    CHECK((ear->last == std::vector<uint8_t>{0x12, 8, 0x00, 0x00, 0xff, 0x12, 0x07, 0xff}));
    CHECK(rockcat_direct_frame(dev, two, 4) == ROCKCAT_OK);
    CHECK((ear->last == std::vector<uint8_t>{0x12, 8, 0xff, 0, 0, 0, 0, 0}));
    rockcat_close(dev);
    return failures ? 1 : 0;
}

// a real Kone AIMO Remastered (firmware 1.05) and a real Tyon (black, firmware 1.33), both read out with 'backup'. every
// value checked here was also looked at on the mouse itself, see docs/protocol/kone-aimo.md and classic.md
static int real_mouse_checks(const char *kone_file, const char *tyon_file)
{
    int failures = 0;
    for (const char *file : {kone_file, tyon_file}) {
        rockcat_device_info info;
        std::unique_ptr<transport> rep = transport_replay(file, &info);
        if (!rep)
            return fail("cant read the recording");
        const bool kone = info.product_id == ROCKCAT_PID_KONE_AIMO_REMASTERED;
        rockcat_device *dev = device_from_transport(std::move(rep), info);
        const rockcat_caps *caps = rockcat_get_caps(dev);
        CHECK(caps && caps->tested == ROCKCAT_TESTED_HARDWARE);
        rockcat_profile *p[5] = {};
        for (int i = 0; i < 5; ++i)
            CHECK(rockcat_profile_read(dev, i, &p[i]) == ROCKCAT_OK && p[i]);
        CHECK(rockcat_replay_verdict(dev, 1) == ROCKCAT_OK);
        for (rockcat_profile *x : p)
            if (!x)
                return 1;
        int x = 0, en = -1, v = -1;
        rockcat_color c{};
        rockcat_assignment a{};
        if (kone) {
            // profile 2: dpi 400 800 1200 1600 3200 with 1200 on, 1000 Hz, 8 ms, AIMO theme 7 (index 6), green wheel
            CHECK(rockcat_profile_get_dpi(p[1], 2, &x, nullptr, &en) == ROCKCAT_OK && x == 1200 && en == 1);
            CHECK(rockcat_profile_get_int(p[1], ROCKCAT_SET_DPI_ACTIVE, &v) == ROCKCAT_OK && v == 2);
            CHECK(rockcat_profile_get_int(p[1], ROCKCAT_SET_POLLING_HZ, &v) == ROCKCAT_OK && v == 1000);
            CHECK(rockcat_profile_get_int(p[1], ROCKCAT_SET_DEBOUNCE_MS, &v) == ROCKCAT_OK && v == 8);
            CHECK(rockcat_profile_get_int(p[1], ROCKCAT_SET_COLOR_THEME, &v) == ROCKCAT_OK && v == 6);
            CHECK(rockcat_profile_get_led(p[1], 0, &c, &en) == ROCKCAT_OK && c.r == 0 && c.g == 255 && c.b == 0 && en == 1);
            // thumb Easy-Shift[+] is a shortcut (4) there, Easy-Shift + DPI up switches profiles
            CHECK(rockcat_profile_get_input(p[1], 0, 9, &a) == ROCKCAT_OK && a.type == 0x05);
            CHECK(rockcat_profile_get_input(p[1], 1, 10, &a) == ROCKCAT_OK && a.type == 0x11);
        } else {
            // profile 1: 1200 2000 3000 on, 5400 8200 off, 3000 active, 1000 Hz, fully lit with both lights off
            CHECK(rockcat_profile_get_dpi(p[0], 0, &x, nullptr, &en) == ROCKCAT_OK && x == 1200 && en == 1);
            CHECK(rockcat_profile_get_dpi(p[0], 3, &x, nullptr, &en) == ROCKCAT_OK && x == 5400 && en == 0);
            CHECK(rockcat_profile_get_int(p[0], ROCKCAT_SET_DPI_ACTIVE, &v) == ROCKCAT_OK && v == 2);
            CHECK(rockcat_profile_get_int(p[0], ROCKCAT_SET_POLLING_HZ, &v) == ROCKCAT_OK && v == 1000);
            CHECK(rockcat_profile_get_int(p[0], ROCKCAT_SET_EFFECT, &v) == ROCKCAT_OK && v == ROCKCAT_EFFECT_FULLY_LIT);
            CHECK(rockcat_profile_get_led(p[0], 0, &c, &en) == ROCKCAT_OK && c.r == 0xe7 && c.g == 0xdc && en == 0);
            // profile 5: heartbeat, blue wheel. its buttons in the roccat-tools order, which a real one agrees with:
            // thumb back is browser back, the fin goes tilt right / left, the wheel scrolls
            CHECK(rockcat_profile_get_int(p[4], ROCKCAT_SET_EFFECT, &v) == ROCKCAT_OK && v == ROCKCAT_EFFECT_HEARTBEAT);
            CHECK(rockcat_profile_get_led(p[4], 0, &c, &en) == ROCKCAT_OK && c.b == 0xff && c.r == 0 && en == 1);
            CHECK(rockcat_profile_get_input(p[4], 0, 3, &a) == ROCKCAT_OK && a.type == 0x08);
            CHECK(rockcat_profile_get_input(p[4], 0, 12, &a) == ROCKCAT_OK && a.type == 0x0a);
            CHECK(rockcat_profile_get_input(p[4], 0, 14, &a) == ROCKCAT_OK && a.type == 0x0d);
            // macros work since the pauses behind each half, but not on the first two buttons (no slot in the firmware)
            CHECK(caps && (caps->features & ROCKCAT_HAS_MACROS));
            rockcat_macro none{};
            CHECK(rockcat_profile_set_macro(p[4], 0, 1, &none) == ROCKCAT_ERR_UNSUPPORTED);
            CHECK(rockcat_profile_set_macro(p[4], 0, 2, &none) == ROCKCAT_OK);
        }
        for (rockcat_profile *q : p)
            rockcat_profile_free(q);
        rockcat_close(dev);
    }
    return failures ? 1 : 0;
}

// Nyth, Tyon, Kiro, Savu against their pretend selves: what goes out has to come back, macros where there are some
// a real first Kone, firmware 1.41, five profiles nobody ever touched: what its backup read looked like through the kernel files
static int kone_og_real_checks(const char *file)
{
    int failures = 0;
    rockcat_device_info info;
    std::unique_ptr<transport> rep = transport_replay(file, &info);
    if (!rep)
        return fail("cant read the recording");
    rockcat_device *dev = device_from_transport(std::move(rep), info);
    const rockcat_caps *caps = rockcat_get_caps(dev);
    CHECK(caps && caps->tested == ROCKCAT_TESTED_HARDWARE);
    rockcat_profile *p[5] = {};
    for (int i = 0; i < 5; ++i)
        CHECK(rockcat_profile_read(dev, i, &p[i]) == ROCKCAT_OK && p[i]);
    CHECK(rockcat_replay_verdict(dev, 1) == ROCKCAT_OK);
    for (rockcat_profile *x : p)
        if (!x)
            return 1;
    int x = 0, en = -1, v = -1;
    rockcat_color c{};
    rockcat_assignment a{};
    CHECK(rockcat_profile_get_dpi(p[4], 5, &x, nullptr, &en) == ROCKCAT_OK && x == 3200 && en == 1);
    CHECK(rockcat_profile_get_int(p[2], ROCKCAT_SET_POLLING_HZ, &v) == ROCKCAT_OK && v == 1000);
    CHECK(rockcat_profile_get_int(p[2], ROCKCAT_SET_EFFECT, &v) == ROCKCAT_OK && v == ROCKCAT_EFFECT_FULLY_LIT);
    CHECK(rockcat_profile_get_int(p[2], ROCKCAT_SET_SENSITIVITY_Y, &v) == ROCKCAT_OK && v == 0);
    CHECK(rockcat_profile_get_led(p[1], 4, &c, &en) == ROCKCAT_OK && c.r == 0x49 && c.g == 0x9e && c.b == 0xd7 && en == 1);
    CHECK(rockcat_profile_get_input(p[3], 0, 0, &a) == ROCKCAT_OK && a.type == ROCKCAT_BT_WINDOWS_KEY);
    CHECK(rockcat_profile_get_input(p[3], 0, 7, &a) == ROCKCAT_OK && a.type == ROCKCAT_BT_DPI_DOWN);
    // the factory layout the library has is the one the mouse came with: a reset changes nothing
    std::vector<uint8_t> before(8 + 975), after(8 + 975);
    rockcat_profile_export(p[0], before.data(), before.size());
    CHECK(rockcat_profile_reset_inputs(p[0]) == ROCKCAT_OK);
    rockcat_profile_export(p[0], after.data(), after.size());
    CHECK(before == after);
    for (rockcat_profile *x : p)
        rockcat_profile_free(x);
    rockcat_close(dev);
    return failures;
}

// the first Kone, against the pretend one: everything in one 975 byte profile, its own button numbers, macros inside the buttons
static int kone_og_checks()
{
    int failures = 0;
    setenv("ROCKCAT_SIM", "kone", 1);
    rockcat_device *dev = nullptr;
    CHECK(rockcat_open(nullptr, &dev) == ROCKCAT_OK && dev);
    if (!dev)
        return 1;
    char fw[16] = "";
    CHECK(rockcat_get_firmware_version(dev, fw, sizeof fw) == ROCKCAT_OK && std::strcmp(fw, "1.41") == 0);
    uint8_t active = 9, count = 0;
    CHECK(rockcat_get_active_profile(dev, &active, &count) == ROCKCAT_OK && active == 0 && count == 5);
    // only what the mouse can do by itself gets offered, the media buttons need somebody on the pc
    const rockcat_caps *kcaps = rockcat_get_caps(dev);
    CHECK(rockcat_assignment_settable(kcaps, ROCKCAT_BT_SHORTCUT) == 1 && rockcat_assignment_settable(kcaps, ROCKCAT_BT_MACRO) == 1);
    CHECK(rockcat_assignment_settable(kcaps, ROCKCAT_BT_DPI_UP) == 1 && rockcat_assignment_settable(kcaps, 0xe9) == 1);
    CHECK(rockcat_assignment_settable(kcaps, ROCKCAT_BT_VOLUME_UP) == 0 && rockcat_assignment_settable(kcaps, ROCKCAT_BT_PLAY_PAUSE) == 0);
    CHECK(rockcat_assignment_settable(kcaps, ROCKCAT_BT_EASYSHIFT) == 0 && rockcat_assignment_settable(kcaps, ROCKCAT_BT_UNUSED) == 0);
    // the laser power is only looked at. no calibration on = the stored one is the one in use
    int laser = -1, laser_now = -1;
    CHECK(rockcat_get_laser_power(dev, &laser, &laser_now) == ROCKCAT_OK && laser == 0x3d && laser_now == laser);
    CHECK(rockcat_set_active_profile(dev, 3) == ROCKCAT_OK);
    CHECK(rockcat_get_active_profile(dev, &active, nullptr) == ROCKCAT_OK && active == 3);
    CHECK(rockcat_set_active_profile(dev, 5) == ROCKCAT_ERR_ARGUMENT);
    rockcat_profile *p = nullptr;
    CHECK(rockcat_profile_read(dev, 2, &p) == ROCKCAT_OK && p);
    if (!p)
        return 1;
    int v = -1, x = 0, en = 0;
    CHECK(rockcat_profile_get_dpi(p, 5, &x, nullptr, &en) == ROCKCAT_OK && x == 3200 && en == 1);
    CHECK(rockcat_profile_set_dpi(p, 5, 2800, 2800, 1) == ROCKCAT_ERR_ARGUMENT); // the levels are fixed
    CHECK(rockcat_profile_set_dpi(p, 5, 3200, 3200, 0) == ROCKCAT_OK);
    CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_DPI_ACTIVE, 2) == ROCKCAT_OK);
    CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_POLLING_HZ, 500) == ROCKCAT_OK);
    CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_POLLING_HZ, 250) == ROCKCAT_ERR_ARGUMENT);
    CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_EFFECT, ROCKCAT_EFFECT_HEARTBEAT) == ROCKCAT_OK);
    CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_EFFECT, ROCKCAT_EFFECT_OFF) == ROCKCAT_ERR_ARGUMENT);
    CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_EFFECT_SPEED, 9) == ROCKCAT_OK);
    CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_SENSITIVITY_X, -2) == ROCKCAT_OK);
    CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_SENSITIVITY_Y, 4) == ROCKCAT_OK);
    CHECK(rockcat_profile_set_led(p, 4, rockcat_color{255, 250, 5, 5}, 0) == ROCKCAT_OK);
    rockcat_assignment a{};
    // the top button comes as the left windows key
    CHECK(rockcat_profile_get_input(p, 0, 0, &a) == ROCKCAT_OK && a.type == ROCKCAT_BT_WINDOWS_KEY);
    CHECK(rockcat_profile_get_input(p, 0, 6, &a) == ROCKCAT_OK && a.type == ROCKCAT_BT_DPI_UP);
    CHECK(rockcat_profile_get_input(p, 1, 0, &a) == ROCKCAT_ERR_ARGUMENT); // no Easy-Shift on this one
    rockcat_assignment key{ROCKCAT_BT_SHORTCUT, ROCKCAT_MOD_CTRL, 0x06};
    CHECK(rockcat_profile_set_input(p, 0, 0, &key) == ROCKCAT_OK);
    rockcat_assignment two{ROCKCAT_BT_SHORTCUT, ROCKCAT_MOD_CTRL | ROCKCAT_MOD_SHIFT, 0x06};
    CHECK(rockcat_profile_set_input(p, 0, 1, &two) == ROCKCAT_ERR_ARGUMENT); // one modifier is all it has
    rockcat_assignment up{ROCKCAT_BT_PROFILE_UP, 0, 0}, next{ROCKCAT_BT_NEXT_TRACK, 0, 0}, shift{ROCKCAT_BT_EASYSHIFT, 0, 0};
    CHECK(rockcat_profile_set_input(p, 0, 1, &up) == ROCKCAT_OK);
    // the media buttons need somebody on the pc to press the real key, and nobody does
    CHECK(rockcat_profile_set_input(p, 0, 2, &next) == ROCKCAT_ERR_ARGUMENT);
    CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_COLOR_FLOW, 1) == ROCKCAT_ERR_UNSUPPORTED);
    CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_LIGHT_MOVEMENT, ROCKCAT_MOVEMENT_COUNTERCLOCKWISE) == ROCKCAT_OK);
    CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_LIGHT_MOVEMENT, 5) == ROCKCAT_ERR_ARGUMENT);
    CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_RANDOM_COLORS, 1) == ROCKCAT_OK);
    CHECK(rockcat_profile_set_input(p, 0, 2, &shift) == ROCKCAT_ERR_ARGUMENT);
    static rockcat_macro mac;
    std::memset(&mac, 0, sizeof mac);
    std::snprintf(mac.name, sizeof mac.name, "hi");
    mac.count = 2;
    mac.keys[0] = rockcat_keystroke{0x04, ROCKCAT_KEY_PRESS, 10};
    mac.keys[1] = rockcat_keystroke{0x04, ROCKCAT_KEY_RELEASE, 300};
    rockcat_assignment macro{ROCKCAT_BT_MACRO, 0, 0};
    CHECK(rockcat_profile_set_macro(p, 0, 3, &mac) == ROCKCAT_OK);
    CHECK(rockcat_profile_set_input(p, 0, 3, &macro) == ROCKCAT_OK);
    mac.count = 21;
    CHECK(rockcat_profile_set_macro(p, 0, 4, &mac) == ROCKCAT_ERR_ARGUMENT);
    // a key turned into a macro without one being set: nothing left in it, not the key held down forever
    CHECK(rockcat_profile_set_input(p, 0, 0, &macro) == ROCKCAT_OK);
    CHECK(rockcat_profile_get_macro(dev, p, 0, 0, &mac) == ROCKCAT_OK && mac.count == 0);
    CHECK(rockcat_profile_set_input(p, 0, 0, &key) == ROCKCAT_OK);
    std::vector<uint8_t> blob(static_cast<size_t>(rockcat_profile_export(p, nullptr, 0)));
    CHECK(blob.size() == 8 + 975 && rockcat_profile_export(p, blob.data(), blob.size()) == static_cast<int>(blob.size()));
    CHECK(rockcat_profile_write(dev, p) == ROCKCAT_OK);
    rockcat_profile_free(p);
    p = nullptr;
    CHECK(rockcat_profile_read(dev, 2, &p) == ROCKCAT_OK && p);
    if (p) {
        CHECK(rockcat_profile_get_dpi(p, 5, nullptr, nullptr, &en) == ROCKCAT_OK && en == 0);
        CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_DPI_ACTIVE, &v) == ROCKCAT_OK && v == 2);
        CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_POLLING_HZ, &v) == ROCKCAT_OK && v == 500);
        CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_EFFECT, &v) == ROCKCAT_OK && v == ROCKCAT_EFFECT_HEARTBEAT);
        CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_EFFECT_SPEED, &v) == ROCKCAT_OK && v == 9);
        CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_SENSITIVITY_X, &v) == ROCKCAT_OK && v == -2);
        CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_SENSITIVITY_Y, &v) == ROCKCAT_OK && v == 4);
        rockcat_color c{};
        CHECK(rockcat_profile_get_led(p, 4, &c, &en) == ROCKCAT_OK && c.r == 250 && c.g == 5 && en == 0);
        CHECK(rockcat_profile_get_input(p, 0, 0, &a) == ROCKCAT_OK && a.type == ROCKCAT_BT_SHORTCUT && a.param1 == ROCKCAT_MOD_CTRL && a.param2 == 0x06);
        CHECK(rockcat_profile_get_input(p, 0, 1, &a) == ROCKCAT_OK && a.type == ROCKCAT_BT_PROFILE_UP);
        CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_LIGHT_MOVEMENT, &v) == ROCKCAT_OK && v == ROCKCAT_MOVEMENT_COUNTERCLOCKWISE);
        CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_RANDOM_COLORS, &v) == ROCKCAT_OK && v == 1);
        CHECK(rockcat_profile_get_input(p, 0, 3, &a) == ROCKCAT_OK && a.type == ROCKCAT_BT_MACRO);
        CHECK(rockcat_profile_get_macro(dev, p, 0, 3, &mac) == ROCKCAT_OK && mac.count == 2 && mac.keys[1].action == ROCKCAT_KEY_RELEASE &&
              mac.keys[1].delay_ms == 300 && std::strcmp(mac.name, "hi") == 0);
        // what the gui does on every apply: hand every button back as it came. nothing may change from that
        std::vector<uint8_t> before(blob.size()), after(blob.size());
        rockcat_profile_export(p, before.data(), before.size());
        for (int i = 0; i < 8; ++i)
            CHECK(rockcat_profile_get_input(p, 0, i, &a) == ROCKCAT_OK && rockcat_profile_set_input(p, 0, i, &a) == ROCKCAT_OK);
        rockcat_profile_export(p, after.data(), after.size());
        CHECK(before == after);
        CHECK(rockcat_profile_reset_inputs(p) == ROCKCAT_OK);
        CHECK(rockcat_profile_get_input(p, 0, 0, &a) == ROCKCAT_OK && a.type == ROCKCAT_BT_WINDOWS_KEY);
        // a backup of slot 3 into slot 5
        rockcat_profile *q = nullptr;
        CHECK(rockcat_profile_import(dev, blob.data(), blob.size(), &q) == ROCKCAT_OK && q);
        if (q) {
            CHECK(rockcat_profile_set_index(q, 4) == ROCKCAT_OK && rockcat_profile_write(dev, q) == ROCKCAT_OK);
            rockcat_profile_free(q);
        }
        rockcat_profile_free(p);
        p = nullptr;
        CHECK(rockcat_profile_read(dev, 4, &p) == ROCKCAT_OK && p);
        if (p) {
            CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_POLLING_HZ, &v) == ROCKCAT_OK && v == 500);
            rockcat_profile_free(p);
        }
    }
    const rockcat_caps *caps = rockcat_get_caps(dev);
    CHECK(caps && caps->input_count == 8 && caps->layer_count == 1 && caps->led_count == 5 && caps->dpi_levels == 6);
    int grams = -1;
    CHECK(rockcat_get_weight(dev, &grams) == ROCKCAT_OK && grams == 5);
    // the TCU: off out of the box. a calibration switches it on in the settings and in byte 15 of every profile, and a
    // profile that was read before that must not switch its own byte back when it gets written
    rockcat_tdcu t{};
    CHECK(rockcat_read_tdcu(dev, &t) == ROCKCAT_OK && t.mode == 0);
    rockcat_profile *stale = nullptr;
    CHECK(rockcat_profile_read(dev, 0, &stale) == ROCKCAT_OK && stale);
    CHECK(rockcat_calibration_start(dev) == ROCKCAT_OK);
    int finished = 0;
    for (int i = 0; i < 200 && !finished; ++i) {
        CHECK(rockcat_calibration_poll(dev, &finished) == ROCKCAT_OK);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    CHECK(finished == 1 && rockcat_calibration_finish(dev, 1) == ROCKCAT_OK);
    CHECK(rockcat_set_active_profile(dev, 0) == ROCKCAT_OK);
    CHECK(rockcat_read_tdcu(dev, &t) == ROCKCAT_OK && t.mode == 2 && t.value != 0);
    if (stale) {
        CHECK(rockcat_profile_set_int(stale, ROCKCAT_SET_POLLING_HZ, 125) == ROCKCAT_OK && rockcat_profile_write(dev, stale) == ROCKCAT_OK);
        rockcat_profile_free(stale);
    }
    CHECK(rockcat_read_tdcu(dev, &t) == ROCKCAT_OK && t.mode == 2);
    CHECK(rockcat_calibration_off(dev) == ROCKCAT_OK);
    CHECK(rockcat_read_tdcu(dev, &t) == ROCKCAT_OK && t.mode == 0);
    rockcat_close(dev);
    unsetenv("ROCKCAT_SIM");
    return failures;
}

static int classic_checks()
{
    int failures = 0;
    const struct {
        const char *sim;
        int dpi; // a value the mouse can take on level 1
        bool macros;
        int profile;
    } mice[] = {{"nyth", 1230, true, 3}, {"tyon", 1400, true, 2}, {"kiro", 1250, false, 0}, {"savu", 800, false, 4}, {"kone-emp", 1300, true, 1}, {"kone-pure-owl-eye", 1100, true, 2}, {"leadr", 2400, true, 3}, {"kova-aimo", 1250, true, 1}};
    for (const auto &m : mice) {
        std::fprintf(stderr, "%s\n", m.sim);
        setenv("ROCKCAT_SIM", m.sim, 1);
        rockcat_device *dev = nullptr;
        CHECK(rockcat_open(nullptr, &dev) == ROCKCAT_OK && dev);
        if (!dev)
            return 1;
        rockcat_profile *p = nullptr;
        CHECK(rockcat_profile_read(dev, m.profile, &p) == ROCKCAT_OK && p);
        if (!p)
            return 1;
        CHECK(rockcat_profile_set_dpi(p, 1, m.dpi, m.dpi, 1) == ROCKCAT_OK);
        CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_EFFECT, ROCKCAT_EFFECT_BREATHING) == ROCKCAT_OK);
        CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_POLLING_HZ, 500) == ROCKCAT_OK);
        CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_COLOR_FLOW, 0) == ROCKCAT_OK);
        CHECK(rockcat_profile_set_led(p, 0, rockcat_color{255, 255, 0, 0}, 1) == ROCKCAT_OK);
        rockcat_assignment a{0x07, 0, 0};
        CHECK(rockcat_profile_set_input(p, 0, 2, &a) == ROCKCAT_OK);
        rockcat_macro mac;
        std::memset(&mac, 0, sizeof mac);
        mac.count = 2;
        mac.keys[0] = rockcat_keystroke{0x04, 1, 10};
        mac.keys[1] = rockcat_keystroke{0x04, 2, 10};
        CHECK((rockcat_profile_set_macro(p, 0, 3, &mac) == ROCKCAT_OK) == m.macros);
        const bool tyon = std::strcmp(m.sim, "tyon") == 0;
        const bool emp = std::strcmp(m.sim, "kone-emp") == 0;
        // sensitivity: only the Tyon and the Kone EMP so far. one value for both axes until they differ
        CHECK((rockcat_profile_set_int(p, ROCKCAT_SET_SENSITIVITY_X, -2) == ROCKCAT_OK) == (tyon || emp));
        CHECK((rockcat_profile_set_int(p, ROCKCAT_SET_SENSITIVITY_Y, 4) == ROCKCAT_OK) == (tyon || emp));
        if (emp) {
            // out of the factory its palette colours, shown as the leds show them: the firmwares blue 0a28ff comes out mint.
            // a colour from us is always an own one, and a light alone goes off by being black, with its colour kept as the
            // closest one of the palette
            rockcat_color was{};
            CHECK(rockcat_profile_get_led(p, 1, &was, nullptr) == ROCKCAT_OK && was.r == 0x58 && was.g == 0xff && was.b == 0x74);
            CHECK(rockcat_profile_set_led(p, 3, rockcat_color{255, 250, 5, 5}, 0) == ROCKCAT_OK);
        }
        CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_SENSITIVITY_X, 6) != ROCKCAT_OK);
        CHECK(rockcat_profile_write(dev, p) == ROCKCAT_OK);
        rockcat_profile_free(p);
        p = nullptr;
        CHECK(rockcat_profile_read(dev, m.profile, &p) == ROCKCAT_OK && p);
        if (!p)
            return 1;
        int x = 0, en = 0, v = -1;
        CHECK(rockcat_profile_get_dpi(p, 1, &x, nullptr, &en) == ROCKCAT_OK && x == m.dpi && en == 1);
        CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_EFFECT, &v) == ROCKCAT_OK && v == ROCKCAT_EFFECT_BREATHING);
        CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_POLLING_HZ, &v) == ROCKCAT_OK && v == 500);
        CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_COLOR_FLOW, &v) == ROCKCAT_OK && v == 0);
        rockcat_color c{};
        CHECK(rockcat_profile_get_led(p, 0, &c, &en) == ROCKCAT_OK && c.r == 255 && c.g == 0 && en == 1);
        CHECK(rockcat_profile_get_input(p, 0, 2, &a) == ROCKCAT_OK && a.type == 0x07);
        if (tyon || emp) {
            int sx = 9, sy = 9;
            CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_SENSITIVITY_X, &sx) == ROCKCAT_OK && sx == -2);
            CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_SENSITIVITY_Y, &sy) == ROCKCAT_OK && sy == 4);
        }
        if (emp) {
            // (the export is 8 bytes of our own, then the settings report)
            std::vector<uint8_t> all(static_cast<size_t>(std::max(0, rockcat_profile_export(p, nullptr, 0))));
            rockcat_profile_export(p, all.data(), all.size());
            CHECK(all.size() > 8 + 41 && all[8] == 0x06 && all[9] == 0x29);
            const uint8_t *raw = all.data() + 8;
            CHECK(raw[19] == 0x97 && raw[23] == 0x1e && raw[24] == 0xff && raw[25] == 0 && raw[35] == 0x01 && raw[36] == 0 && raw[37] == 0 && raw[38] == 0);
            CHECK(rockcat_profile_get_led(p, 3, &c, &en) == ROCKCAT_OK && c.r == 255 && c.g == 0 && c.b == 0 && en == 0);
        }
        if (tyon) {
            // the sensor: five pictures, a try-out the mouse says yes to, then kept with what the pictures said
            rockcat_tdcu t{};
            int done = 0, level = -1;
            CHECK(rockcat_read_tdcu(dev, &t) == ROCKCAT_OK && t.mode == 0);
            CHECK(rockcat_calibration_start(dev) == ROCKCAT_OK);
            for (int i = 0; i < 20 && !done; ++i)
                CHECK(rockcat_calibration_poll(dev, &done) == ROCKCAT_OK);
            CHECK(done == 1);
            CHECK(rockcat_calibration_finish(dev, 1) == ROCKCAT_OK);
            CHECK(rockcat_read_tdcu(dev, &t) == ROCKCAT_OK && t.mode == 2 && t.value == 0x21);
            CHECK(rockcat_calibration_off(dev) == ROCKCAT_OK);
            CHECK(rockcat_read_tdcu(dev, &t) == ROCKCAT_OK && t.mode == 0);
            CHECK(rockcat_set_lift_off(dev, ROCKCAT_LIFT_OFF_EXTRA_LOW) == ROCKCAT_OK);
            CHECK(rockcat_get_lift_off(dev, &level) == ROCKCAT_OK && level == ROCKCAT_LIFT_OFF_EXTRA_LOW);
            // the paddle: rest, up, down as the pretend one moves it. saving before its through is refused
            rockcat_paddle pad{};
            CHECK(rockcat_paddle_calibration_start(dev) == ROCKCAT_OK);
            CHECK(rockcat_paddle_calibration_poll(dev, &pad) == ROCKCAT_OK && pad.phase != ROCKCAT_PADDLE_DONE);
            for (int i = 0; i < 200 && pad.phase != ROCKCAT_PADDLE_DONE; ++i)
                CHECK(rockcat_paddle_calibration_poll(dev, &pad) == ROCKCAT_OK);
            CHECK(pad.phase == ROCKCAT_PADDLE_DONE && pad.rest == 123 && pad.up == 31 && pad.down == 222);
            CHECK(rockcat_paddle_calibration_finish(dev, 1) == ROCKCAT_OK);
            CHECK(rockcat_paddle_calibration_start(dev) == ROCKCAT_OK);
            CHECK(rockcat_paddle_calibration_finish(dev, 1) == ROCKCAT_ERR_ARGUMENT);
            // lights from the pc
            const rockcat_color both[2] = {{255, 255, 0, 0}, {255, 0, 255, 0}};
            CHECK(rockcat_direct_begin(dev) == ROCKCAT_OK);
            CHECK(rockcat_direct_frame(dev, both, 2) == ROCKCAT_OK);
            CHECK(rockcat_direct_end(dev) == ROCKCAT_OK);
        } else {
            rockcat_paddle pad{};
            CHECK(rockcat_paddle_calibration_start(dev) == ROCKCAT_ERR_UNSUPPORTED);
            CHECK(rockcat_paddle_calibration_poll(dev, &pad) == ROCKCAT_ERR_UNSUPPORTED);
        }
        // lights from the pc: Tyon, Nyth, Kova AIMO (talk report), Kone EMP. those get the engine, the others dont
        const bool talks = tyon || emp || std::strcmp(m.sim, "nyth") == 0 || std::strcmp(m.sim, "kova-aimo") == 0;
        const rockcat_caps *caps = rockcat_get_caps(dev);
        CHECK(((caps->features & ROCKCAT_HAS_DIRECT_LIGHT) != 0) == talks);
        CHECK(((rockcat_engine_effects(caps) >> ROCKCAT_EFFECT_EQUALIZER) & 1) == (talks ? 1u : 0u));
        if (talks) {
            const rockcat_color red[4] = {{255, 255, 0, 0}, {255, 255, 0, 0}, {255, 255, 0, 0}, {255, 255, 0, 0}};
            CHECK(rockcat_direct_begin(dev) == ROCKCAT_OK);
            CHECK(rockcat_direct_frame(dev, red, caps->led_count) == ROCKCAT_OK);
            CHECK(rockcat_direct_end(dev) == ROCKCAT_OK);
        }
        CHECK(((caps->features & ROCKCAT_DIRECT_PAIRS) != 0) == emp);
        if (emp) {
            // the equalizer as a bar: one light on each side, both have to fill up with the volume
            kb_board board;
            board.leds = 2;
            board.mouse = board.sides = true;
            board.x = {0, 1};
            board.y = {0.5, 0.5};
            board.base.assign(2, rockcat_color{255, 1, 2, 200});
            std::map<std::string, int> opt = kb_fx_options(0x2e24, 4, ROCKCAT_EFFECT_EQUALIZER);
            opt["m_quiet"] = opt["m_loud"] = 0xff0000;
            opt["m_floor"] = opt["m_rainbow"] = 0;
            for (int style : {3, 4}) {
                opt["m_style"] = style;
                int before = -1;
                for (double level : {0.0, 0.2, 0.45, 1.0}) {
                    rockcat_color out[2];
                    kb_fx *fx = kb_fx_new();
                    kb_fx_pretend_sound(fx, level);
                    kb_fx_setup(fx, ROCKCAT_EFFECT_EQUALIZER, opt);
                    for (int i = 0; i < 300; ++i)
                        kb_fx_render(fx, board, i * 0.03, 0.03, out);
                    kb_fx_free(fx);
                    CHECK(out[0].r == out[1].r && out[0].r > before);
                    before = out[0].r;
                }
                CHECK(before == 255);
            }
        }
        if (m.macros) {
            rockcat_macro back;
            CHECK(rockcat_profile_get_macro(dev, p, 0, 3, &back) == ROCKCAT_OK && back.count == 2 && back.button == 3 && back.profile == m.profile);
        }
        // (these two have no factory buttons anybody knows, they have to say so and not make some up)
        if (std::strcmp(m.sim, "kone-pure-owl-eye") == 0 || std::strcmp(m.sim, "leadr") == 0) {
            CHECK(rockcat_profile_reset_inputs(p) == ROCKCAT_ERR_UNSUPPORTED);
        } else {
            CHECK(rockcat_profile_reset_inputs(p) == ROCKCAT_OK);
            CHECK(rockcat_profile_get_input(p, 0, 2, &a) == ROCKCAT_OK && a.type == 0x03);
        }
        rockcat_profile_free(p);
        rockcat_close(dev);
    }
    return failures ? 1 : 0;
}

// Isku and Isku FX against their pretend selves: keys stored column wise, the macro in its 2083 byte report, the FX light
static int isku_checks()
{
    int failures = 0;
    for (const char *name : {"isku", "isku-fx"}) {
        std::fprintf(stderr, "%s\n", name);
        const bool fx = std::strcmp(name, "isku-fx") == 0;
        setenv("ROCKCAT_SIM", name, 1);
        rockcat_device *dev = nullptr;
        CHECK(rockcat_open(nullptr, &dev) == ROCKCAT_OK && dev);
        if (!dev)
            return 1;
        rockcat_profile *p = nullptr;
        CHECK(rockcat_profile_read(dev, 1, &p) == ROCKCAT_OK && p);
        if (!p)
            return 1;
        rockcat_assignment a{};
        CHECK(rockcat_profile_get_input(p, 0, 0x38, &a) == ROCKCAT_OK && a.type == 0xff); // Caps Lock is Easy-Shift
        CHECK(rockcat_profile_get_input(p, 0, 0x0a, &a) == ROCKCAT_ERR_UNSUPPORTED);      // "1" is just 1 without Easy-Shift
        CHECK(rockcat_profile_get_input(p, 0, 150, &a) == ROCKCAT_ERR_ARGUMENT);          // a key nothing can be set on
        rockcat_assignment sc{0xb8, 0x01, 0x06};
        CHECK(rockcat_profile_set_input(p, 1, 0x0f, &sc) == ROCKCAT_OK); // Q with Easy-Shift
        rockcat_assignment up{0xb0, 0, 0};
        CHECK(rockcat_profile_set_input(p, 1, 0x1e, &up) == ROCKCAT_OK); // T1 with Easy-Shift
        rockcat_assignment media{0xa1, 0, 0};
        CHECK(rockcat_profile_set_input(p, 0, 0x30, &media) == ROCKCAT_OK);
        rockcat_macro mac;
        std::memset(&mac, 0, sizeof mac);
        std::snprintf(mac.name, sizeof mac.name, "hi");
        mac.count = 2;
        mac.keys[0] = rockcat_keystroke{0x0b, 1, 5};
        mac.keys[1] = rockcat_keystroke{0x0b, 2, 5};
        CHECK(rockcat_profile_set_macro(p, 1, 0, &mac) == ROCKCAT_OK);       // shift M1, key index 5
        CHECK(rockcat_profile_set_macro(p, 0, 0x24, &mac) == ROCKCAT_ERR_UNSUPPORTED); // F1 cant
        CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_BRIGHTNESS, 51) == ROCKCAT_OK);
        CHECK((rockcat_profile_set_int(p, ROCKCAT_SET_EFFECT, ROCKCAT_EFFECT_BREATHING) == ROCKCAT_OK) == fx);
        if (fx)
            CHECK(rockcat_profile_set_led(p, 0, rockcat_color{255, 255, 0, 0}, 1) == ROCKCAT_OK);
        CHECK(rockcat_profile_write(dev, p) == ROCKCAT_OK);
        rockcat_profile_free(p);
        p = nullptr;
        CHECK(rockcat_profile_read(dev, 1, &p) == ROCKCAT_OK && p);
        if (!p)
            return 1;
        CHECK(rockcat_profile_get_input(p, 1, 0x0f, &a) == ROCKCAT_OK && a.type == 0xb8 && a.param1 == 0x01 && a.param2 == 0x06);
        CHECK(rockcat_profile_get_input(p, 1, 0x1e, &a) == ROCKCAT_OK && a.type == 0xb0);
        CHECK(rockcat_profile_get_input(p, 0, 0x1e, &a) == ROCKCAT_OK && a.type == 0xb1); // T1 itself untouched, profile down
        CHECK(rockcat_profile_get_input(p, 0, 0x30, &a) == ROCKCAT_OK && a.type == 0xa1);
        rockcat_macro back;
        CHECK(rockcat_profile_get_macro(dev, p, 1, 0, &back) == ROCKCAT_OK && back.count == 2 && back.button == 5 &&
              std::strcmp(back.name, "hi") == 0);
        int v = -1;
        CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_BRIGHTNESS, &v) == ROCKCAT_OK && v == 51);
        if (fx) {
            rockcat_color c{};
            int en = 0;
            CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_EFFECT, &v) == ROCKCAT_OK && v == ROCKCAT_EFFECT_BREATHING);
            CHECK(rockcat_profile_get_led(p, 0, &c, &en) == ROCKCAT_OK && c.r == 255 && c.b == 0 && en == 1);
        }
        // a slot nobody wrote to comes back all ff, report id too: no macro, not an error
        CHECK(rockcat_profile_get_macro(dev, p, 0, 1, &back) == ROCKCAT_OK && back.count == 0);
        CHECK(rockcat_profile_reset_inputs(p) == ROCKCAT_OK);
        // out of the box a key holds its own HID usage (Q is 14), not roccat-tools' ef placeholder
        CHECK(rockcat_profile_get_input(p, 1, 0x0f, &a) == ROCKCAT_OK && a.type == 0x14 && a.param1 == 0);
        CHECK(rockcat_profile_get_input(p, 1, 0x1e, &a) == ROCKCAT_OK && a.type == 0xb8 && a.param2 == 0x39); // Caps Lock
        CHECK(rockcat_profile_get_input(p, 0, 0x00, &a) == ROCKCAT_OK && a.type == 0xd3); // M1 shift+1
        rockcat_profile_free(p);
        rockcat_close(dev);
    }
    return failures ? 1 : 0;
}

// the Horde AIMO: five profiles and six light strips. first a real one, of which nobody touched profiles 3 to 5: the M keys of 2 to 5
// come with a wrong checksum out of the factory and have to be readable anyway
static int horde_aimo_checks(const char *file)
{
    int failures = 0;
    rockcat_device_info info;
    std::unique_ptr<transport> rep = transport_replay(file, &info);
    if (!rep)
        return fail("cant read the recording");
    rockcat_device *dev = device_from_transport(std::move(rep), info);
    rockcat_profile *real[5] = {};
    for (int i = 0; i < 5; ++i)
        CHECK(rockcat_profile_read(dev, i, &real[i]) == ROCKCAT_OK && real[i]);
    CHECK(rockcat_replay_verdict(dev, 1) == ROCKCAT_OK);
    rockcat_assignment a{};
    rockcat_color c{};
    int v = -1;
    if (real[0]) {
        CHECK(rockcat_profile_get_led(real[0], 0, &c, nullptr) == ROCKCAT_OK && c.r == 0xc5 && c.g == 0x0b && c.b == 0xdb);
        CHECK(rockcat_profile_get_int(real[0], ROCKCAT_SET_BRIGHTNESS, &v) == ROCKCAT_OK && v == 255);
        CHECK(rockcat_profile_get_int(real[0], ROCKCAT_SET_IDLE_MINUTES, &v) == ROCKCAT_OK && v == 15);
    }
    if (real[4]) {
        CHECK(rockcat_profile_get_input(real[4], 1, 125, &a) == ROCKCAT_OK && a.type == 0xd8); // M1 with Easy-Shift
        CHECK(rockcat_profile_get_int(real[4], ROCKCAT_SET_EFFECT, &v) == ROCKCAT_OK && v == ROCKCAT_EFFECT_AIMO);
        // the report says 00ff50 here, but index 0 = palette colour 0, and thats what the keyboard shows
        CHECK(rockcat_profile_get_led(real[4], 1, &c, nullptr) == ROCKCAT_OK && c.r == 255 && c.g == 0 && c.b == 0);
    }
    for (rockcat_profile *x : real)
        rockcat_profile_free(x);
    rockcat_close(dev);

    std::string runtime = "/tmp/rockcat-test-" + std::to_string(getpid());
    mkdir(runtime.c_str(), 0700);
    setenv("XDG_RUNTIME_DIR", runtime.c_str(), 1);
    setenv("XDG_CONFIG_HOME", runtime.c_str(), 1);
    setenv("ROCKCAT_SIM", "horde-aimo", 1);
    dev = nullptr;
    CHECK(rockcat_open(nullptr, &dev) == ROCKCAT_OK && dev);
    if (!dev)
        return 1;
    const rockcat_caps *caps = rockcat_get_caps(dev);
    CHECK(caps && caps->profile_count == 5 && caps->led_count == 6);
    char fw[16];
    CHECK(rockcat_get_firmware_version(dev, fw, sizeof fw) == ROCKCAT_OK && std::strcmp(fw, "1.28") == 0);
    CHECK(rockcat_set_active_profile(dev, 3) == ROCKCAT_OK && rockcat_set_active_profile(dev, 5) == ROCKCAT_ERR_ARGUMENT);
    uint8_t active = 9, count = 0;
    CHECK(rockcat_get_active_profile(dev, &active, &count) == ROCKCAT_OK && active == 3 && count == 5);

    rockcat_profile *p = nullptr;
    CHECK(rockcat_profile_read(dev, 3, &p) == ROCKCAT_OK && p);
    if (!p)
        return 1;
    rockcat_assignment mute{ROCKCAT_KF_MUTE, 0, 0};
    CHECK(rockcat_profile_set_input(p, 0, 125, &mute) == ROCKCAT_OK);
    CHECK(rockcat_profile_set_led(p, 5, rockcat_color{255, 0x12, 0x34, 0x56}, 1) == ROCKCAT_OK);
    CHECK(rockcat_profile_set_led(p, 6, c, 1) == ROCKCAT_ERR_ARGUMENT);
    CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_EFFECT, ROCKCAT_EFFECT_COLORWAVE) == ROCKCAT_OK);
    CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_EFFECT, ROCKCAT_EFFECT_OFF) == ROCKCAT_ERR_ARGUMENT);
    CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_EFFECT_SPEED, 12) == ROCKCAT_ERR_ARGUMENT);
    CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_BRIGHTNESS, 100) == ROCKCAT_OK);
    CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_IDLE_MINUTES, 3) == ROCKCAT_OK);
    CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_IDLE_BRIGHTNESS, 102) == ROCKCAT_OK);
    CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_COLOR_THEME, 1) == ROCKCAT_ERR_UNSUPPORTED);
    CHECK(rockcat_profile_write(dev, p) == ROCKCAT_OK);
    rockcat_profile_free(p);
    p = nullptr;
    CHECK(rockcat_profile_read(dev, 3, &p) == ROCKCAT_OK && p);
    if (!p)
        return 1;
    CHECK(rockcat_profile_get_input(p, 0, 125, &a) == ROCKCAT_OK && a.type == ROCKCAT_KF_MUTE);
    CHECK(rockcat_profile_get_led(p, 5, &c, nullptr) == ROCKCAT_OK && c.r == 0x12 && c.g == 0x34 && c.b == 0x56);
    CHECK(rockcat_profile_get_led(p, 4, &c, nullptr) == ROCKCAT_OK && c.r == 255 && c.g == 0);
    CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_EFFECT, &v) == ROCKCAT_OK && v == ROCKCAT_EFFECT_COLORWAVE);
    CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_BRIGHTNESS, &v) == ROCKCAT_OK && v == 100); // step 9 of 23
    CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_IDLE_BRIGHTNESS, &v) == ROCKCAT_OK && v == 102);
    // into another slot, the others stay what they were
    CHECK(rockcat_profile_set_index(p, 1) == ROCKCAT_OK && rockcat_profile_set_index(p, 5) == ROCKCAT_ERR_ARGUMENT);
    CHECK(rockcat_profile_write(dev, p) == ROCKCAT_OK);
    rockcat_profile_free(p);
    for (int i : {0, 1}) {
        p = nullptr;
        CHECK(rockcat_profile_read(dev, i, &p) == ROCKCAT_OK && p);
        if (!p)
            return 1;
        CHECK(rockcat_profile_get_input(p, 0, 125, &a) == ROCKCAT_OK && a.type == (i == 1 ? ROCKCAT_KF_MUTE : 0xd3));
        CHECK(rockcat_profile_get_led(p, 5, &c, nullptr) == ROCKCAT_OK && c.b == (i == 1 ? 0x56 : 0));
        rockcat_profile_free(p);
    }

    // light from the pc: it wants to be asked first
    std::vector<rockcat_color> frame(6, rockcat_color{255, 1, 2, 3});
    const uint8_t raw[24] = {0x18, 24};
    uint8_t status[3] = {0x04};
    CHECK(dev->io->set_feature(raw, sizeof raw) == ROCKCAT_OK && dev->io->get_feature(status, 3) == 3 && status[1] == 2);
    CHECK(rockcat_direct_begin(dev) == ROCKCAT_OK);
    CHECK(rockcat_direct_frame(dev, frame.data(), 6) == ROCKCAT_OK);
    CHECK(rockcat_direct_frame(dev, frame.data(), 5) == ROCKCAT_ERR_ARGUMENT);
    CHECK(rockcat_direct_end(dev) == ROCKCAT_OK);

    // which key sits on which strip: the number row is 3 4 4 4 3 4 keys wide (the last one is the numpad), seen on a real one
    const rockcat_key *keys = nullptr;
    const int n = rockcat_keyboard_keys(caps, 0, &keys);
    int wide[6] = {};
    for (int i = 0; i < n; ++i) {
        const int light = rockcat_keyboard_key_light(caps, &keys[i]);
        if (keys[i].led == 259)
            CHECK(light == -1); // the dial
        else
            CHECK(light >= 0 && light < 6);
        if (keys[i].y == 100 && light >= 0)
            ++wide[light];
    }
    CHECK(wide[0] == 3 && wide[1] == 4 && wide[2] == 4 && wide[3] == 4 && wide[4] == 3 && wide[5] == 4);
    CHECK(rockcat_keyboard_light_strips(caps) == 1 && rockcat_keyboard_light_outline(caps, 5, nullptr, 0) == 0);
    CHECK(std::strcmp(rockcat_led_label(caps, 0), "Strip 1") == 0);

    // the equalizer: every strip its own frequencies, or a bar to each side that starts in the middle
    {
        const rockcat_effect_option *o = nullptr;
        const int options = rockcat_effect_options_for(caps, ROCKCAT_EFFECT_EQUALIZER, &o);
        bool split = false;
        for (int i = 0; i < options; ++i)
            split = split || std::strcmp(o[i].key, "m_split") == 0;
        CHECK(options > 0 && !split);
        kb_board board;
        board.leds = 6;
        board.mouse = board.strips = true;
        board.x = {0.1, 0.25, 0.4, 0.6, 0.75, 0.9};
        board.y.assign(6, 0.5);
        board.base.assign(6, rockcat_color{255, 1, 2, 200});
        std::map<std::string, int> opt = kb_fx_options(0x303e, 4, ROCKCAT_EFFECT_EQUALIZER);
        opt["m_quiet"] = opt["m_loud"] = 0xff0000;
        opt["m_floor"] = 0;
        rockcat_color out[6];
        auto play = [&](int style, double level) {
            opt["m_style"] = style;
            kb_fx *fx = kb_fx_new();
            kb_fx_pretend_sound(fx, level);
            kb_fx_setup(fx, ROCKCAT_EFFECT_EQUALIZER, opt);
            for (int i = 0; i < 300; ++i)
                kb_fx_render(fx, board, i * 0.03, 0.03, out);
            kb_fx_free(fx);
        };
        for (int style : {3, 4}) {
            play(style, 0);
            CHECK(out[0].r == 0 && out[2].r == 0 && out[5].r == 0);
            play(style, 1);
            CHECK(out[0].r == 255 && out[2].r == 255 && out[5].r == 255);
            play(style, 0.4);
            CHECK(out[2].r > 50 && out[2].r == out[3].r && out[0].r == out[5].r);
            CHECK(style == 3 ? out[0].r == out[2].r : out[0].r == 0);
        }
        // the other way around: the bars start outside and meet in the middle
        opt["m_flip"] = 1;
        play(4, 0.4);
        CHECK(out[0].r > 50 && out[0].r == out[5].r && out[2].r == 0 && out[3].r == 0);
    }

    // the engine on it: a wave has to look different from one strip to the next
    CHECK(rockcat_profile_read(dev, 3, &p) == ROCKCAT_OK && p);
    CHECK(rockcat_profile_select_effect(p, ROCKCAT_EFFECT_WAVE, 1) == ROCKCAT_OK && rockcat_profile_write(dev, p) == ROCKCAT_OK);
    rockcat_profile_free(p);
    rockcat_close(dev);
    rockcat_engine *e = nullptr;
    CHECK(rockcat_engine_start("sim:horde-aimo", ROCKCAT_ENGINE_AUTO, &e) == ROCKCAT_OK && e);
    rockcat_engine_status st{};
    for (int i = 0; e && i < 40 && !st.rendering; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        rockcat_engine_get_status(e, &st);
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    CHECK(st.rendering && st.effect == ROCKCAT_EFFECT_WAVE);
    CHECK(e && rockcat_engine_get_frame(e, frame.data(), 6) == 6);
    for (int i = 0; i + 1 < 6; ++i)
        CHECK(std::memcmp(&frame[static_cast<size_t>(i)], &frame[static_cast<size_t>(i + 1)], sizeof frame[0]) != 0);
    if (e)
        rockcat_engine_stop(e);
    return failures ? 1 : 0;
}

// the pretend Skeltr: keys by Swarm number, macros on the Easy-Shift side, five light zones and frames for them
// first a real one: profile 2 has a wrong size byte in its thumb key report, profiles 4 and 5 were never used
static int skeltr_checks(const char *file)
{
    int failures = 0;
    rockcat_device_info info;
    std::unique_ptr<transport> rep = transport_replay(file, &info);
    if (!rep)
        return fail("cant read the recording");
    rockcat_device *dev = device_from_transport(std::move(rep), info);
    rockcat_profile *real[5] = {};
    for (int i = 0; i < 5; ++i)
        CHECK(rockcat_profile_read(dev, i, &real[i]) == ROCKCAT_OK && real[i]);
    CHECK(rockcat_replay_verdict(dev, 1) == ROCKCAT_OK);
    rockcat_assignment ra{};
    rockcat_color rc{};
    if (real[1]) {
        CHECK(rockcat_profile_get_input(real[1], 0, 257, &ra) == ROCKCAT_OK && ra.type == 0xb1); // T3
        CHECK(rockcat_profile_get_led(real[1], 0, &rc, nullptr) == ROCKCAT_OK && rc.r == 0 && rc.g == 0x48 && rc.b == 0xff);
    }
    if (real[4])
        CHECK(rockcat_profile_get_input(real[4], 0, 120, &ra) == ROCKCAT_OK && ra.type == 0x14); // blank = factory, Q is Q
    for (rockcat_profile *x : real)
        rockcat_profile_free(x);
    rockcat_close(dev);

    // the engine lock goes in here, a rockcat that runs on a real one right now has the other
    std::string runtime = "/tmp/rockcat-test-" + std::to_string(getpid());
    mkdir(runtime.c_str(), 0700);
    setenv("XDG_RUNTIME_DIR", runtime.c_str(), 1);
    setenv("ROCKCAT_SIM", "skeltr", 1);
    dev = nullptr;
    CHECK(rockcat_open(nullptr, &dev) == ROCKCAT_OK && dev);
    if (!dev)
        return 1;
    rockcat_profile *p = nullptr;
    CHECK(rockcat_profile_read(dev, 2, &p) == ROCKCAT_OK && p);
    if (!p)
        return 1;
    rockcat_assignment a{};
    CHECK(rockcat_profile_get_input(p, 0, 120, &a) == ROCKCAT_OK && a.type == 0x14); // Q in slot 120
    CHECK(rockcat_profile_get_input(p, 2, 78, &a) == ROCKCAT_OK && a.type == ROCKCAT_KF_MUTE); // Fn + F1
    CHECK(rockcat_profile_get_input(p, 0, 123, &a) == ROCKCAT_ERR_ARGUMENT); // Esc stays Esc
    rockcat_assignment sc{0xb8, 0x06, 0x01};
    CHECK(rockcat_profile_set_input(p, 1, 120, &sc) == ROCKCAT_OK);
    rockcat_assignment up{0xb0, 0, 0};
    CHECK(rockcat_profile_set_input(p, 1, 256, &up) == ROCKCAT_OK); // T2 with Easy-Shift
    rockcat_macro mac;
    std::memset(&mac, 0, sizeof mac);
    mac.count = 1;
    mac.keys[0] = rockcat_keystroke{0x04, 1, 5};
    CHECK(rockcat_profile_set_macro(p, 1, 120, &mac) == ROCKCAT_OK); // Q with Easy-Shift: macro 21
    CHECK(rockcat_profile_set_led(p, 3, rockcat_color{255, 0, 255, 0}, 1) == ROCKCAT_OK);
    CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_EFFECT, ROCKCAT_EFFECT_FADE) == ROCKCAT_OK);
    CHECK(rockcat_profile_write(dev, p) == ROCKCAT_OK);
    rockcat_profile_free(p);
    p = nullptr;
    CHECK(rockcat_profile_read(dev, 2, &p) == ROCKCAT_OK && p);
    if (!p)
        return 1;
    CHECK(rockcat_profile_get_input(p, 1, 120, &a) == ROCKCAT_OK && a.type == 0xb8 && a.param1 == 0x06);
    CHECK(rockcat_profile_get_input(p, 1, 256, &a) == ROCKCAT_OK && a.type == 0xb0);
    rockcat_macro back;
    CHECK(rockcat_profile_get_macro(dev, p, 1, 120, &back) == ROCKCAT_OK && back.count == 1 && back.button == 21 && back.profile == 2);
    rockcat_color c{};
    CHECK(rockcat_profile_get_led(p, 3, &c, nullptr) == ROCKCAT_OK && c.g == 255 && c.r == 0);
    int v = -1;
    CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_EFFECT, &v) == ROCKCAT_OK && v == ROCKCAT_EFFECT_FADE);
    // switching to a slot nobody used has to leave a keyboard that can type, in every slot its own profile keys can reach now
    CHECK(rockcat_set_active_profile(dev, 4) == ROCKCAT_OK);
    for (uint8_t slot : {3, 4}) {
        const uint8_t sel[3] = {0x04, slot, 0x40};
        uint8_t keys[149] = {0x06};
        CHECK(dev->io->set_feature(sel, 3) == ROCKCAT_OK && dev->io->get_feature(keys, sizeof keys) == 149);
        CHECK(keys[2] == slot && keys[3 + 120] == 0x14);
    }
    uint8_t prof[4] = {0x05};
    CHECK(dev->io->get_feature(prof, 4) == 4 && prof[2] == 4 && prof[3] == 5);
    CHECK(std::strcmp(rockcat_led_label(rockcat_get_caps(dev), 1), "Top left") == 0); // a zone, not the key with led number 1
    // keys say what they are from the factory, whatever they are set to (recorded on a real one: Q, numpad 5, Caps Lock)
    const device_desc *desc = device_find(0x1e7d, 0x2fc6);
    auto event = [&](std::vector<uint8_t> in) {
        rockcat_event ev{ROCKCAT_EVENT_NONE, -1, 0};
        CHECK(desc->family->decode_event(in.data(), static_cast<int>(in.size()), &ev));
        return ev;
    };
    rockcat_event ev = event({0x03, 0x00, 0x09, 0x14, 0x00});
    CHECK(ev.type == ROCKCAT_EVENT_KEY && ev.value == 120 && ev.pressed);
    ev = event({0x03, 0x00, 0x09, 0x14, 0x01});
    CHECK(ev.type == ROCKCAT_EVENT_KEY && ev.value == 120 && !ev.pressed);
    CHECK(event({0x03, 0x00, 0x0a, 0x39, 0x00}).type == ROCKCAT_EVENT_NONE); // Caps Lock that is Caps Lock
    ev = event({0x03, 0x00, 0x0a, 0xff, 0x00});
    CHECK(ev.type == ROCKCAT_EVENT_EASYSHIFT && ev.pressed);
    CHECK(event({0x03, 0x00, 0xe0, 0x00, 0x00}).type == ROCKCAT_EVENT_NONE); // every five seconds
    ev = event({0x03, 0x00, 0x10, 0x01, 0x00});
    CHECK(ev.type == ROCKCAT_EVENT_HOST_ACTION && ev.value == 0x10 && ev.pressed); // "open driver"
    // bluetooth: one and the same report starts and stops pairing, so asking twice must not undo it
    int bt = -1;
    CHECK(rockcat_bluetooth_get(dev, &bt) == ROCKCAT_OK && bt == ROCKCAT_BLUETOOTH_IDLE);
    CHECK(rockcat_bluetooth_pair(dev, 0) == ROCKCAT_OK && rockcat_bluetooth_get(dev, &bt) == ROCKCAT_OK && bt == ROCKCAT_BLUETOOTH_IDLE);
    for (int i = 0; i < 2; ++i)
        CHECK(rockcat_bluetooth_pair(dev, 1) == ROCKCAT_OK && rockcat_bluetooth_get(dev, &bt) == ROCKCAT_OK && bt == ROCKCAT_BLUETOOTH_PAIRING);
    CHECK(rockcat_bluetooth_pair(dev, 0) == ROCKCAT_OK && rockcat_bluetooth_get(dev, &bt) == ROCKCAT_OK && bt == ROCKCAT_BLUETOOTH_IDLE);
    // which way the colours flow, and a light that is off
    CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_COLOR_FLOW, ROCKCAT_FLOW_LEFT) == ROCKCAT_OK);
    CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_COLOR_FLOW, &v) == ROCKCAT_OK && v == ROCKCAT_FLOW_LEFT);
    int lit = -1;
    CHECK(rockcat_profile_set_led(p, 2, rockcat_color{255, 9, 9, 9}, 0) == ROCKCAT_OK);
    CHECK(rockcat_profile_get_led(p, 2, nullptr, &lit) == ROCKCAT_OK && lit == 0);
    CHECK(rockcat_keyboard_light_outline(rockcat_get_caps(dev), 0, nullptr, 0) == 0 && rockcat_keyboard_light_outline(rockcat_get_caps(dev), 1, nullptr, 0) >= 3);
    // the engine: a wave is not the same colour left and right, and the effect of the keyboard stays stored under it
    CHECK(rockcat_set_active_profile(dev, 2) == ROCKCAT_OK);
    CHECK(rockcat_profile_select_effect(p, ROCKCAT_EFFECT_WAVE, 1) == ROCKCAT_OK && rockcat_profile_write(dev, p) == ROCKCAT_OK);
    CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_EFFECT, &v) == ROCKCAT_OK && v == ROCKCAT_EFFECT_FADE);
    rockcat_device_info where;
    rockcat_get_info(dev, &where);
    rockcat_engine *engine = nullptr;
    CHECK(rockcat_engine_start(where.path, ROCKCAT_ENGINE_AUTO, &engine) == ROCKCAT_OK && engine);
    if (engine) {
        rockcat_color shown[5] = {};
        bool drawing = false;
        for (int i = 0; i < 200 && !drawing; ++i) {
            rockcat_engine_status st;
            rockcat_engine_get_status(engine, &st);
            drawing = st.rendering && st.effect == ROCKCAT_EFFECT_WAVE && rockcat_engine_get_frame(engine, shown, 5) == 5;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        CHECK(drawing);
        CHECK(shown[1].r != shown[3].r || shown[1].g != shown[3].g || shown[1].b != shown[3].b);
        rockcat_engine_stop(engine);
    }
    // a ripple: the light under the keys answers at once, the ring gets to the near side before the far one
    {
        kb_board board;
        board.leds = 3;
        board.x = {0.5, 0, 1};
        board.y = {0.5, 0.5, 0.5};
        board.base.assign(3, rockcat_color{255, 0, 0, 0});
        board.key_x = {-1, 0.2};
        board.key_y = {-1, 0.5};
        kb_fx *fx = kb_fx_new();
        kb_fx_setup(fx, ROCKCAT_EFFECT_RIPPLE, kb_fx_options(0x2fc6, 4, ROCKCAT_EFFECT_RIPPLE));
        rockcat_color out[3];
        auto bright = [&](int i) { return std::max({out[i].r, out[i].g, out[i].b}); };
        kb_fx_render(fx, board, 0, 0.03, out);
        CHECK(bright(0) == 0);
        kb_fx_key(fx, board, 1, true, 1.0);
        kb_fx_render(fx, board, 1.01, 0.03, out);
        CHECK(bright(0) > 150 && bright(2) < 20);
        int near_side = 0, far_side = 0;
        for (double t = 1.02; t < 1.8; t += 0.02) {
            kb_fx_render(fx, board, t, 0.02, out);
            near_side = std::max<int>(near_side, bright(1));
            far_side = std::max<int>(far_side, bright(2));
        }
        CHECK(near_side > 80 && far_side < near_side);
        kb_fx_free(fx);
    }
    // the equalizer as a bar: the lower side lights fill up first, then the upper ones, and all of them move. the light
    // under the keys goes along, keeps its colour or is off
    {
        const rockcat_effect_option *o = nullptr;
        const int n = rockcat_effect_options_for(rockcat_get_caps(dev), ROCKCAT_EFFECT_EQUALIZER, &o);
        bool keys_option = false;
        for (int i = 0; i < n; ++i)
            keys_option = keys_option || std::strcmp(o[i].key, "m_keys") == 0;
        CHECK(keys_option);
        kb_board board;
        board.leds = 5;
        board.mouse = true;
        board.x = {0.5, 0, 0, 1, 1};
        board.y = {0.5, 0.1, 0.3, 0.1, 0.3};
        board.base.assign(5, rockcat_color{255, 1, 2, 200});
        board.key_x = {-1, 0.2};
        board.key_y = {-1, 0.5};
        std::map<std::string, int> opt = kb_fx_options(0x2fc6, 4, ROCKCAT_EFFECT_EQUALIZER);
        opt["m_quiet"] = opt["m_loud"] = 0xff0000;
        opt["m_floor"] = 0;
        opt["m_split"] = 30;
        rockcat_color out[5];
        auto play = [&](int style, int keys, double level) {
            opt["m_style"] = style;
            opt["m_keys"] = keys;
            kb_fx *fx = kb_fx_new();
            kb_fx_pretend_sound(fx, level);
            kb_fx_setup(fx, ROCKCAT_EFFECT_EQUALIZER, opt);
            for (int i = 0; i < 300; ++i)
                kb_fx_render(fx, board, i * 0.03, 0.03, out);
            kb_fx_free(fx);
        };
        for (int style : {3, 4}) {
            play(style, 0, 0);
            CHECK(out[0].r == 0 && out[1].r == 0 && out[2].r == 0);
            play(style, 0, 0.2);
            CHECK(out[0].r > 20 && out[2].r > 50 && out[2].r < 200 && out[1].r == 0);
            play(style, 0, 0.45);
            CHECK(out[2].r > out[1].r && out[1].r > 50 && out[1].r < 250);
            CHECK(out[1].r == out[3].r && out[2].r == out[4].r);
            play(style, 0, 1);
            CHECK(out[0].r == 255 && out[1].r == 255 && out[2].r == 255);
        }
        // the distance: none = all the same, half = the upper ones wait until the lower ones are full, all of it = a gap
        opt["m_split"] = 0;
        play(3, 0, 0.3);
        CHECK(out[1].r == out[2].r && out[1].r > 50);
        opt["m_split"] = 50;
        play(3, 0, 0.37); // just under half
        CHECK(out[1].r == 0 && out[2].r > 200);
        play(3, 0, 0.55);
        CHECK(out[1].r > 50 && out[1].r < 200 && out[2].r == 255);
        opt["m_split"] = 100;
        play(3, 0, 0.2);
        CHECK(out[1].r == 0 && out[2].r > 50 && out[2].r < 200);
        for (double level : {0.4, 0.55}) {
            play(3, 0, level);
            CHECK(out[1].r == 0 && out[2].r == 255);
        }
        // (the lower ones get to the loud colour by themselves, the upper ones are still quiet then)
        opt["m_quiet"] = 0x0000ff;
        opt["m_floor"] = 50;
        play(3, 0, 0.45);
        CHECK(out[2].r == 255 && out[2].b == 0 && out[1].r == 0 && out[1].b > 100 && out[1].b < 140);
        opt["m_quiet"] = 0xff0000;
        opt["m_floor"] = 0;
        play(3, 0, 1);
        CHECK(out[1].r == 255 && out[2].r == 255);
        // hanging from the top: the upper ones are first
        opt["m_flip"] = 1;
        opt["m_split"] = 50;
        for (int style : {3, 4}) {
            play(style, 0, 0.37);
            CHECK(out[2].r == 0 && out[4].r == 0 && out[1].r > 200 && out[3].r > 200);
        }
        // a mouse with lights in a row from back to front, and a board with keys: which end lights up at half volume
        for (bool mouse : {true, false})
            for (int style : {0, 1, 2, 3, 4})
                for (int flip : {0, 1}) {
                    if (mouse ? style < 3 : style > 2)
                        continue;
                    kb_board row;
                    row.leds = 5;
                    row.mouse = mouse;
                    row.x.assign(5, 0.5);
                    row.y = {0, 0.25, 0.5, 0.75, 1};
                    row.base.assign(5, rockcat_color{255, 0, 0, 0});
                    std::map<std::string, int> o = kb_fx_options(0x2fda, 4, ROCKCAT_EFFECT_EQUALIZER);
                    o["style"] = style;
                    o["m_style"] = style;
                    o["v_style"] = 3;
                    o["m_floor"] = o["v_floor"] = o["base_level"] = 0;
                    o["flip"] = o["m_flip"] = o["v_flip"] = flip;
                    rockcat_color lit[5];
                    kb_fx *fx = kb_fx_new();
                    kb_fx_pretend_sound(fx, 0.4);
                    kb_fx_setup(fx, ROCKCAT_EFFECT_EQUALIZER, o);
                    for (int i = 0; i < 300; ++i)
                        kb_fx_render(fx, row, i * 0.03, 0.03, lit);
                    kb_fx_free(fx);
                    const auto bright = [&](int i) { return lit[i].r + lit[i].g + lit[i].b; };
                    CHECK(flip ? bright(0) > 100 && bright(4) == 0 : bright(4) > 100 && bright(0) == 0);
                }
        const rockcat_caps *sc_caps = rockcat_get_caps(dev);
        CHECK(rockcat_effect_option_applies(sc_caps, 0x2fc6, 4, ROCKCAT_EFFECT_EQUALIZER, "m_split") == 1);
        CHECK(rockcat_effect_option_set(0x2fc6, 4, ROCKCAT_EFFECT_EQUALIZER, "m_style", 2) == ROCKCAT_OK);
        CHECK(rockcat_effect_option_applies(sc_caps, 0x2fc6, 4, ROCKCAT_EFFECT_EQUALIZER, "m_split") == 0);
        for (int style = 0; style < 5; ++style) {
            play(style, 1, 0.3);
            CHECK(out[0].r == 1 && out[0].g == 2 && out[0].b == 200);
            play(style, 2, 0.3);
            CHECK(out[0].r == 0 && out[0].g == 0 && out[0].b == 0);
        }
    }
    CHECK(rockcat_direct_begin(dev) == ROCKCAT_OK);
    std::vector<rockcat_color> frame(5, rockcat_color{255, 10, 20, 30});
    CHECK(rockcat_direct_frame(dev, frame.data(), 5) == ROCKCAT_OK);
    CHECK(rockcat_direct_end(dev) == ROCKCAT_OK);
    rockcat_profile_free(p);
    rockcat_close(dev);
    unlink((runtime + "/rockcat-engine-2fc6.lock").c_str());
    rmdir(runtime.c_str());
    return failures ? 1 : 0;
}

// Isku+ and Isku+ Force FX against their pretend selves. the Force FX has Easy-Shift and thumb keys both on report 0b,
// they must not end up in each others place
static int isku_plus_checks()
{
    int failures = 0;
    for (const char *name : {"isku-plus", "isku-plus-force-fx"}) {
        std::fprintf(stderr, "%s\n", name);
        setenv("ROCKCAT_SIM", name, 1);
        rockcat_device *dev = nullptr;
        CHECK(rockcat_open(nullptr, &dev) == ROCKCAT_OK && dev);
        if (!dev)
            return 1;
        rockcat_profile *p = nullptr;
        CHECK(rockcat_profile_read(dev, 1, &p) == ROCKCAT_OK && p);
        if (!p)
            return 1;
        rockcat_assignment a{};
        CHECK(rockcat_profile_get_input(p, 0, 120, &a) == ROCKCAT_OK && a.type == 0x14);
        CHECK(rockcat_profile_get_input(p, 1, 59, &a) == ROCKCAT_ERR_UNSUPPORTED); // H has no Easy-Shift side, only the left 20
        rockcat_assignment sc{0xb8, 0x06, 0x01}, up{0xb0, 0, 0}, mute{ROCKCAT_KF_MUTE, 0, 0};
        CHECK(rockcat_profile_set_input(p, 1, 120, &sc) == ROCKCAT_OK);
        CHECK(rockcat_profile_set_input(p, 1, 255, &up) == ROCKCAT_OK);
        CHECK(rockcat_profile_set_input(p, 2, 118, &mute) == ROCKCAT_OK);
        rockcat_macro mac;
        std::memset(&mac, 0, sizeof mac);
        mac.count = 1;
        mac.keys[0] = rockcat_keystroke{0x04, 1, 5};
        CHECK(rockcat_profile_set_macro(p, 1, 18, &mac) == ROCKCAT_OK); // M1 with Easy-Shift
        CHECK(rockcat_profile_write(dev, p) == ROCKCAT_OK);
        rockcat_profile_free(p);
        p = nullptr;
        CHECK(rockcat_profile_read(dev, 1, &p) == ROCKCAT_OK && p);
        if (!p)
            return 1;
        CHECK(rockcat_profile_get_input(p, 1, 120, &a) == ROCKCAT_OK && a.type == 0xb8 && a.param1 == 0x06);
        CHECK(rockcat_profile_get_input(p, 1, 255, &a) == ROCKCAT_OK && a.type == 0xb0);
        CHECK(rockcat_profile_get_input(p, 2, 118, &a) == ROCKCAT_OK && a.type == ROCKCAT_KF_MUTE);
        rockcat_macro back;
        CHECK(rockcat_profile_get_macro(dev, p, 1, 18, &back) == ROCKCAT_OK && back.count == 1 && back.button == 5);
        CHECK(rockcat_profile_reset_inputs(p) == ROCKCAT_OK);
        CHECK(rockcat_profile_get_input(p, 1, 120, &a) == ROCKCAT_OK && a.type == 0x14 && a.param1 == 0);
        rockcat_profile_free(p);
        rockcat_close(dev);
    }
    return failures ? 1 : 0;
}

// a pretend device with an ear on the wire: everything that gets sent ends up in wire, feature reports and output reports alike
struct tap final : transport {
    std::unique_ptr<transport> inner;
    std::vector<std::vector<uint8_t>> &wire;
    tap(std::unique_ptr<transport> t, std::vector<std::vector<uint8_t>> &w) : inner(std::move(t)), wire(w) {}
    int get_feature(uint8_t *buf, size_t len) override { return inner->get_feature(buf, len); }
    int set_feature(const uint8_t *buf, size_t len) override
    {
        wire.emplace_back(buf, buf + len);
        return inner->set_feature(buf, len);
    }
    int read(uint8_t *buf, size_t len, int timeout_ms) override { return inner->read(buf, len, timeout_ms); }
    int write(const uint8_t *buf, size_t len) override
    {
        wire.emplace_back(buf, buf + len);
        return inner->write(buf, len);
    }
    void sleep_ms(int) override {}
};

static rockcat_device *open_tapped(const char *sim, std::vector<std::vector<uint8_t>> &wire)
{
    rockcat_device_info info{};
    std::unique_ptr<transport> t = transport_sim(sim, &info);
    return t ? device_from_transport(std::unique_ptr<transport>(new tap(std::move(t), wire)), info) : nullptr;
}

// what is on the wire with that report id, in order
static std::vector<std::vector<uint8_t>> sent_as(const std::vector<std::vector<uint8_t>> &wire, uint8_t id)
{
    std::vector<std::vector<uint8_t>> out;
    for (const auto &w : wire)
        if (w[0] == id)
            out.push_back(w);
    return out;
}

static int stored_effect_of(rockcat_device *dev, int profile)
{
    rockcat_profile *p = nullptr;
    int e = -1;
    if (rockcat_profile_read(dev, profile, &p) == ROCKCAT_OK)
        rockcat_profile_get_int(p, ROCKCAT_SET_EFFECT, &e);
    rockcat_profile_free(p);
    return e;
}

// park_effect and the light only devices write to the config dir, which must not be the real one
static std::string own_config_dir()
{
    std::string dir = "/tmp/rockcat-test-" + std::to_string(getpid());
    mkdir(dir.c_str(), 0700);
    setenv("XDG_CONFIG_HOME", dir.c_str(), 1);
    // the locks of the engines are in there. a rockcat that is running for the real keyboard would keep the pretend one from getting its own
    setenv("XDG_RUNTIME_DIR", dir.c_str(), 1);
    return dir;
}

// Vulcan 120 AIMO, TKL AIMO and Vulcan 80 against their pretend boards: keys on all three layers, the light settings, a write and a read back
static int vulcan_checks()
{
    int failures = 0;
    own_config_dir();
    for (const char *name : {"vulcan-120-aimo", "vulcan-tkl-aimo", "vulcan-80"}) {
        const bool v80 = std::strcmp(name, "vulcan-80") == 0, tkl = std::strcmp(name, "vulcan-tkl-aimo") == 0;
        const int one = tkl ? 23 : 19; // the key "1", the TKL counts like the Vulcan Pro
        std::fprintf(stderr, "%s\n", name);
        setenv("ROCKCAT_SIM", name, 1);
        rockcat_device *dev = nullptr;
        CHECK(rockcat_open(nullptr, &dev) == ROCKCAT_OK && dev);
        if (!dev)
            return 1;
        const rockcat_caps *caps = rockcat_get_caps(dev);
        CHECK(caps && caps->profile_count == 1 && caps->input_count == (v80 ? 116 : tkl ? 124 : 114));
        CHECK(caps && ((caps->features & ROCKCAT_HAS_RGB) != 0) == !v80);
        rockcat_profile *p = nullptr;
        CHECK(rockcat_profile_read(dev, 0, &p) == ROCKCAT_OK && p);
        if (!p)
            return 1;
        if (!v80 && !tkl) {
            // breathing drawn by the engine: the keyboard gets the carrier, stored as breathing it would breathe as well
            rockcat_profile *q = rockcat_profile_clone(p);
            int e = -1, by = 0;
            CHECK(rockcat_profile_set_engine(q, 1, ROCKCAT_EFFECT_BREATHING) == ROCKCAT_OK);
            CHECK(rockcat_profile_get_int(q, ROCKCAT_SET_EFFECT, &e) == ROCKCAT_OK && e == ROCKCAT_EFFECT_FULLY_LIT);
            CHECK(rockcat_profile_get_effect(q, &e, &by) == ROCKCAT_OK && e == ROCKCAT_EFFECT_BREATHING && by == 1);
            CHECK(rockcat_profile_set_engine(q, 0, -1) == ROCKCAT_OK);
            rockcat_profile_free(q);
        }
        rockcat_assignment a{};
        CHECK(rockcat_profile_get_input(p, 0, 1, &a) == ROCKCAT_OK && a.type == 0x29); // Esc
        // the Vulcan 80 has its media keys in 06 (Mute = d2 out of the box), the AIMO boards dont know what FX does
        if (tkl) {
            // Ins is in 07 with Print Screen on its Fn side, the numpad isnt there at all
            CHECK(rockcat_profile_get_input(p, 0, 37, &a) == ROCKCAT_OK && a.type == 0x49);
            CHECK(rockcat_profile_get_input(p, 2, 37, &a) == ROCKCAT_OK && a.type == 0x46);
            CHECK(rockcat_profile_get_input(p, 0, 40, &a) == ROCKCAT_ERR_ARGUMENT);
            CHECK(rockcat_profile_get_input(p, 0, 67, &a) == ROCKCAT_OK && a.type == 0xff); // Caps Lock is Easy-Shift
        } else {
            CHECK(rockcat_profile_get_input(p, 0, 112, &a) == (v80 ? ROCKCAT_OK : ROCKCAT_ERR_UNSUPPORTED));
            if (v80)
                CHECK(a.type == 0xd2);
            CHECK(rockcat_profile_get_input(p, 0, 115, &a) == (v80 ? ROCKCAT_OK : ROCKCAT_ERR_ARGUMENT));
        }
        rockcat_assignment sc{0xb8, 0x06, 0x01}, mute{ROCKCAT_KF_MUTE, 0, 0}, b{0x05, 0, 0};
        CHECK(rockcat_profile_set_input(p, 1, one, &sc) == ROCKCAT_OK); // Easy-Shift + 1
        CHECK(rockcat_profile_set_input(p, 2, 2, &mute) == ROCKCAT_OK);  // Fn + F1
        CHECK(rockcat_profile_set_input(p, 0, 1, &b) == ROCKCAT_OK);
        if (v80) {
            CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_EFFECT, ROCKCAT_EFFECT_AIMO) == ROCKCAT_ERR_ARGUMENT);
            CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_EFFECT, ROCKCAT_EFFECT_FADE) == ROCKCAT_OK);
            CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_BRIGHTNESS, 128) == ROCKCAT_OK); // step 6, 0x82
            CHECK(rockcat_profile_set_led(p, 1, rockcat_color{128, 0x20, 0x60, 0xff}, 1) == ROCKCAT_OK);
            CHECK(rockcat_profile_set_led(p, 113, rockcat_color{255, 0, 0, 0}, 0) == ROCKCAT_OK);
        } else {
            // the TKL has 11 as its carrier, for when the pc draws
            CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_EFFECT, ROCKCAT_EFFECT_FADE) == (tkl ? ROCKCAT_OK : ROCKCAT_ERR_ARGUMENT));
            CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_EFFECT, ROCKCAT_EFFECT_COLORWAVE) == ROCKCAT_OK);
            CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_EFFECT, ROCKCAT_EFFECT_BREATHING) == ROCKCAT_OK);
            CHECK(rockcat_profile_set_led(p, 1, rockcat_color{255, 0xff, 0x10, 0x00}, 1) == ROCKCAT_OK);
        }
        CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_EFFECT_SPEED, 4) == ROCKCAT_OK);
        CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_EFFECT_SPEED, 12) == ROCKCAT_ERR_ARGUMENT);
        CHECK(rockcat_profile_write(dev, p) == ROCKCAT_OK);
        rockcat_profile_free(p);
        p = nullptr;
        CHECK(rockcat_profile_read(dev, 0, &p) == ROCKCAT_OK && p);
        if (!p)
            return 1;
        CHECK(rockcat_profile_get_input(p, 1, one, &a) == ROCKCAT_OK && a.type == 0xb8 && a.param1 == 0x06);
        CHECK(rockcat_profile_get_input(p, 2, 2, &a) == ROCKCAT_OK && a.type == ROCKCAT_KF_MUTE);
        CHECK(rockcat_profile_get_input(p, 0, 1, &a) == ROCKCAT_OK && a.type == 0x05);
        int v = -1, on = -1;
        rockcat_color c{};
        CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_EFFECT_SPEED, &v) == ROCKCAT_OK && v == 4);
        if (v80) {
            CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_EFFECT, &v) == ROCKCAT_OK && v == ROCKCAT_EFFECT_FADE);
            CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_BRIGHTNESS, &v) == ROCKCAT_OK && v == 0x82);
            CHECK(rockcat_profile_get_led(p, 1, &c, &on) == ROCKCAT_OK && on == 1 && c.a == 128 && c.b == 0xff);
            CHECK(rockcat_profile_get_led(p, 113, &c, &on) == ROCKCAT_OK && on == 0);
            CHECK(rockcat_profile_get_led(p, 2, &c, &on) == ROCKCAT_OK && on == 1 && c.a == 255); // F1 untouched
            CHECK(rockcat_profile_get_led(p, 17, &c, &on) == ROCKCAT_ERR_ARGUMENT);               // no key 17
        } else {
            CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_EFFECT, &v) == ROCKCAT_OK && v == ROCKCAT_EFFECT_BREATHING);
            CHECK(rockcat_profile_get_led(p, 1, &c, &on) == ROCKCAT_OK && c.r == 0xff && c.g == 0x10 && c.b == 0);
        }
        CHECK(rockcat_profile_reset_inputs(p) == ROCKCAT_OK);
        CHECK(rockcat_profile_get_input(p, 0, 1, &a) == ROCKCAT_OK && a.type == 0x29);
        CHECK(rockcat_profile_get_input(p, 1, one, &a) == ROCKCAT_OK && a.type == 0x1e && a.param1 == 0);
        rockcat_profile_free(p);
        rockcat_close(dev);
    }
    // lights from the pc on the TKL: it only takes frames while neither fully lit nor colour wave is stored, so 11 goes in and what was
    // there comes back. the Turtle Beach one is the same board under another vendor id
    for (const char *name : {"vulcan-tkl-aimo", "vulcan-ii-tkl"}) {
        std::fprintf(stderr, "%s, from the pc\n", name);
        std::vector<std::vector<uint8_t>> wire;
        rockcat_device *dev = open_tapped(name, wire);
        CHECK(dev && dev->desc && dev->info.vendor_id == dev->desc->vid);
        if (!dev || !dev->desc)
            return 1;
        CHECK((dev->desc->vid == ROCKCAT_VID_TURTLE_BEACH) == (std::strcmp(name, "vulcan-ii-tkl") == 0));
        char fw[16] = "";
        CHECK(rockcat_get_firmware_version(dev, fw, sizeof fw) == ROCKCAT_OK && std::strcmp(fw, "1.16") == 0);
        rockcat_profile *p = nullptr;
        CHECK(rockcat_profile_read(dev, 0, &p) == ROCKCAT_OK && rockcat_profile_set_int(p, ROCKCAT_SET_EFFECT, ROCKCAT_EFFECT_FULLY_LIT) == ROCKCAT_OK &&
              rockcat_profile_write(dev, p) == ROCKCAT_OK);
        rockcat_profile_free(p);
        wire.clear();
        CHECK(rockcat_direct_begin(dev) == ROCKCAT_OK);
        CHECK(stored_effect_of(dev, 0) == ROCKCAT_EFFECT_FADE);
        std::vector<rockcat_color> all(static_cast<size_t>(dev->desc->caps.led_count), rockcat_color{255, 1, 2, 3});
        CHECK(rockcat_direct_frame(dev, all.data(), static_cast<int>(all.size())) == ROCKCAT_OK);
        const auto packets = sent_as(wire, 0);
        CHECK(packets.size() == 7 && packets[0].size() == 65 && packets[0][1] == 0xa1 && packets[0][2] == 0x01 && packets[0][3] == 0x01 && packets[0][4] == 0xb4);
        const auto host = sent_as(wire, 0x15);
        CHECK(host.size() == 1 && host[0] == (std::vector<uint8_t>{0x15, 0x00, 0x01}));
        CHECK(rockcat_direct_end(dev) == ROCKCAT_OK);
        CHECK(sent_as(wire, 0x15).back() == (std::vector<uint8_t>{0x15, 0x00, 0x00}));
        CHECK(stored_effect_of(dev, 0) == ROCKCAT_EFFECT_FULLY_LIT);
        // nothing taken, nothing to give back: no light report goes out
        wire.clear();
        CHECK(rockcat_direct_end(dev) == ROCKCAT_OK && sent_as(wire, 0x0d).empty());
        rockcat_close(dev);
    }
    // the Horde boards: key number = slot, M keys in 08 (normal and Easy-Shift), Caps Lock in 0a. the plain one keeps its light as it is
    for (const char *name : {"horde", "horde-aimo"}) {
        std::fprintf(stderr, "%s\n", name);
        setenv("ROCKCAT_SIM", name, 1);
        rockcat_device *dev = nullptr;
        CHECK(rockcat_open(nullptr, &dev) == ROCKCAT_OK && dev);
        if (!dev)
            return 1;
        rockcat_profile *p = nullptr;
        CHECK(rockcat_profile_read(dev, 0, &p) == ROCKCAT_OK && p);
        if (!p)
            return 1;
        rockcat_assignment a{};
        int v = 0;
        CHECK(rockcat_profile_get_input(p, 0, 127, &a) == ROCKCAT_OK && a.type == 0x29); // Esc
        CHECK(rockcat_profile_get_input(p, 0, 258, &a) == ROCKCAT_OK && a.type == 0x39); // Caps Lock
        CHECK(rockcat_profile_get_input(p, 0, 125, &a) == ROCKCAT_OK && a.type == 0xd3); // M1
        CHECK(rockcat_profile_get_input(p, 1, 125, &a) == ROCKCAT_OK && a.type == 0xd8); // M1 with Easy-Shift
        CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_EFFECT, &v) == (std::strcmp(name, "horde") == 0 ? ROCKCAT_ERR_UNSUPPORTED : ROCKCAT_OK));
        rockcat_assignment b{0x05, 0, 0}, mute{ROCKCAT_KF_MUTE, 0, 0};
        CHECK(rockcat_profile_set_input(p, 0, 127, &b) == ROCKCAT_OK);
        CHECK(rockcat_profile_set_input(p, 1, 125, &mute) == ROCKCAT_OK);
        CHECK(rockcat_profile_write(dev, p) == ROCKCAT_OK);
        rockcat_profile_free(p);
        p = nullptr;
        CHECK(rockcat_profile_read(dev, 0, &p) == ROCKCAT_OK && p);
        if (!p)
            return 1;
        CHECK(rockcat_profile_get_input(p, 0, 127, &a) == ROCKCAT_OK && a.type == 0x05);
        CHECK(rockcat_profile_get_input(p, 1, 125, &a) == ROCKCAT_OK && a.type == ROCKCAT_KF_MUTE);
        CHECK(rockcat_profile_reset_inputs(p) == ROCKCAT_OK);
        CHECK(rockcat_profile_get_input(p, 1, 125, &a) == ROCKCAT_OK && a.type == 0xd8);
        rockcat_profile_free(p);
        rockcat_close(dev);
    }
    return failures ? 1 : 0;
}

// Vulcan Pro, TKL Pro, Vulcan II, II Max and II Mini against their pretend boards: five profiles, the 4 byte key entries, the light, write and read back
static int vulcan_pro_checks()
{
    int failures = 0;
    own_config_dir();
    for (const char *name : {"vulcan-pro", "vulcan-tkl-pro", "vulcan-ii", "vulcan-ii-max", "vulcan-ii-mini", "pyro", "magma", "magma-mini"}) {
        const bool mmini = std::strcmp(name, "magma-mini") == 0;
        const bool mini = std::strcmp(name, "vulcan-ii-mini") == 0 || mmini, max = std::strcmp(name, "vulcan-ii-max") == 0;
        const int profiles = std::strncmp(name, "magma", 5) == 0 ? 1 : 5, last = profiles == 1 ? 0 : 2; // a real Magma has just the one
        const int es_key = mmini ? 46 : 23; // the Magma Minis Easy-Shift side starts at Q
        const int f1 = mini ? 23 : 2, f2 = mini ? 24 : 3; // the Mini has its F keys on the number row with Fn
        const uint8_t es1 = mmini ? 0x14 : mini ? 0x00 : 0x1e; // and the II Mini nothing on Easy-Shift out of the box
        std::fprintf(stderr, "%s\n", name);
        setenv("ROCKCAT_SIM", name, 1);
        rockcat_device *dev = nullptr;
        CHECK(rockcat_open(nullptr, &dev) == ROCKCAT_OK && dev);
        if (!dev)
            return 1;
        const rockcat_caps *caps = rockcat_get_caps(dev);
        CHECK(caps && caps->profile_count == profiles && caps->layer_count == 3);
        CHECK(rockcat_set_active_profile(dev, static_cast<uint8_t>(last)) == ROCKCAT_OK);
        uint8_t active = 9, count = 0;
        CHECK(rockcat_get_active_profile(dev, &active, &count) == ROCKCAT_OK && active == last && count == profiles);
        rockcat_profile *p = nullptr;
        CHECK(rockcat_profile_read(dev, last, &p) == ROCKCAT_OK && p);
        if (!p)
            return 1;
        rockcat_assignment a{};
        CHECK(rockcat_profile_get_input(p, 0, 46, &a) == ROCKCAT_OK && a.type == 0x14);        // Q, one byte in 06
        if (!mini)
            CHECK(rockcat_profile_get_input(p, 0, 2, &a) == ROCKCAT_OK && a.type == 0x3a); // F1, an entry in 0a
        CHECK(rockcat_profile_get_input(p, 1, es_key, &a) == ROCKCAT_OK && a.type == es1); // Easy-Shift + 1
        // Fn + F1: profile 1 out of the box, except on the TKL Pro and the Pyro where the first F keys stay themselves
        const bool tkl = std::strcmp(name, "vulcan-tkl-pro") == 0 || std::strcmp(name, "pyro") == 0 || std::strcmp(name, "magma") == 0;
        CHECK(rockcat_profile_get_input(p, 2, f1, &a) == ROCKCAT_OK);
        if (mini)
            CHECK(a.type == 0x3a); // Fn + 1 is F1
        else if (max)
            CHECK(a.type == 0xfe && a.param1 == 0x01 && a.param2 == 0x0d); // kept, kind 0d nobody has a name for
        else
            CHECK(rockcat_profile_get_input(p, 2, 2, &a) == ROCKCAT_OK && a.type == (tkl ? 0x3a : ROCKCAT_KF_PROFILE_1));
        CHECK(rockcat_profile_get_input(p, 2, mini ? 31 : 10, &a) == ROCKCAT_OK); // Fn + F9, whatever it is
        // the normal keys and not the ones of game mode, which have the left windows key off
        CHECK(rockcat_profile_get_input(p, 0, 107, &a) == ROCKCAT_OK && a.type != 0);
        rockcat_assignment b{0x05, 0, 0}, mute{ROCKCAT_KF_MUTE, 0, 0}, sc{0xb8, 0x06, 0x01}, cut{0x1b, 0, 0};
        // 06 never gets written, a real Magma broke from that
        CHECK(rockcat_profile_set_input(p, 0, 46, &b) == ROCKCAT_ERR_UNSUPPORTED && rockcat_profile_input_room(p, 0, 46) == 0);
        CHECK(rockcat_profile_set_input(p, 2, f2, &mute) == ROCKCAT_OK);
        CHECK(rockcat_profile_set_input(p, 1, es_key, &sc) == ROCKCAT_ERR_ARGUMENT); // no shortcuts (yet)
        CHECK(rockcat_profile_set_input(p, 1, es_key, &cut) == ROCKCAT_OK);
        CHECK(rockcat_profile_set_led(p, 1, rockcat_color{255, 0x12, 0x34, 0x56}, 1) == ROCKCAT_OK);
        CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_EFFECT, ROCKCAT_EFFECT_BREATHING) == ROCKCAT_OK);
        CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_BRIGHTNESS, 120) == ROCKCAT_OK);
        CHECK(rockcat_profile_write(dev, p) == ROCKCAT_OK);
        rockcat_profile_free(p);
        p = nullptr;
        CHECK(rockcat_profile_read(dev, last, &p) == ROCKCAT_OK && p);
        if (!p)
            return 1;
        CHECK(rockcat_profile_get_input(p, 0, 46, &a) == ROCKCAT_OK && a.type == 0x14);
        CHECK(rockcat_profile_get_input(p, 2, f2, &a) == ROCKCAT_OK && a.type == ROCKCAT_KF_MUTE);
        CHECK(rockcat_profile_get_input(p, 1, es_key, &a) == ROCKCAT_OK && a.type == 0x1b);
        rockcat_color c{};
        int on = 0, v = 0;
        CHECK(rockcat_profile_get_led(p, 1, &c, &on) == ROCKCAT_OK && c.r == 0x12 && c.g == 0x34 && c.b == 0x56);
        CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_EFFECT, &v) == ROCKCAT_OK && v == ROCKCAT_EFFECT_BREATHING);
        CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_BRIGHTNESS, &v) == ROCKCAT_OK && v == 120);
        // profile 1 is untouched
        rockcat_profile *q = nullptr;
        if (last)
            CHECK(rockcat_profile_read(dev, 0, &q) == ROCKCAT_OK && q);
        else
            CHECK(rockcat_profile_read(dev, 1, &q) == ROCKCAT_ERR_ARGUMENT && rockcat_set_active_profile(dev, 1) == ROCKCAT_ERR_ARGUMENT);
        if (q) {
            CHECK(rockcat_profile_get_input(q, 0, 46, &a) == ROCKCAT_OK && a.type == 0x14);
            rockcat_profile_free(q);
        }
        CHECK(rockcat_profile_reset_inputs(p) == ROCKCAT_OK);
        CHECK(rockcat_profile_get_input(p, 0, 46, &a) == ROCKCAT_OK && a.type == 0x14);
        CHECK(rockcat_profile_get_input(p, 1, es_key, &a) == ROCKCAT_OK && a.type == es1);
        rockcat_profile_free(p);
        rockcat_close(dev);
    }
    // lights from the pc. size of a frame, how many packets that is, and where a key ends up in it
    const struct {
        const char *name;
        int size, packets, key, packet, at;
    } streams[] = {
        {"vulcan-pro", 384, 6, 0, 0, 0},     {"vulcan-tkl-pro", 308, 5, 0, 0, 0}, {"vulcan-ii", 394, 7, 0, 0, 0},
        {"vulcan-ii-max", 567, 9, 0, 0, 0},  {"vulcan-ii-mini", 345, 6, 0, 0, 0}, {"pyro", 378, 6, 0, 0, 0},
        {"magma", 64, 1, 0, 0, 0},           {"magma-mini", 64, 1, 0, 0, 0},      {"vulcan-ii-tkl-pro", 320, 5, 1, 0, 4},
    };
    for (const auto &t : streams) {
        std::fprintf(stderr, "%s, from the pc\n", t.name);
        std::vector<std::vector<uint8_t>> wire;
        rockcat_device *dev = open_tapped(t.name, wire);
        CHECK(dev && dev->desc && dev->info.vendor_id == dev->desc->vid);
        if (!dev || !dev->desc)
            return 1;
        uint8_t active = 0;
        CHECK(rockcat_get_active_profile(dev, &active, nullptr) == ROCKCAT_OK);
        rockcat_profile *p = nullptr;
        CHECK(rockcat_profile_read(dev, active, &p) == ROCKCAT_OK && rockcat_profile_set_int(p, ROCKCAT_SET_EFFECT, ROCKCAT_EFFECT_HEARTBEAT) == ROCKCAT_OK &&
              rockcat_profile_write(dev, p) == ROCKCAT_OK);
        rockcat_profile_free(p);
        wire.clear();
        CHECK(rockcat_direct_begin(dev) == ROCKCAT_OK && stored_effect_of(dev, active) == ROCKCAT_EFFECT_FADE);
        CHECK(sent_as(wire, 0x0e) == (std::vector<std::vector<uint8_t>>{{0x0e, 0x05, 0x01, 0x00, 0x00}}));
        // every light the same, so a shared one (Magma) has to come out as exactly that too
        std::vector<rockcat_color> all(static_cast<size_t>(dev->desc->caps.led_count), rockcat_color{255, 9, 9, 9});
        CHECK(rockcat_direct_frame(dev, all.data(), static_cast<int>(all.size())) == ROCKCAT_OK);
        const auto packets = sent_as(wire, 0);
        CHECK(static_cast<int>(packets.size()) == t.packets);
        const int head = t.size > 255 ? 4 : 3;
        for (size_t i = 0; i < packets.size(); ++i) {
            const auto &w = packets[i];
            CHECK(w.size() == 65 && w[1] == 0xa1 && w[2] == i + 1);
            CHECK(w[3] == (i == 0 ? t.size & 0xff : 0) && (head == 3 || w[4] == (i == 0 ? t.size >> 8 : 0)));
            for (size_t k = 1 + static_cast<size_t>(head); k < w.size(); ++k)
                CHECK(w[k] == 0 || w[k] == 9);
        }
        if (t.key) {
            wire.clear();
            std::fill(all.begin(), all.end(), rockcat_color{255, 0, 0, 0});
            all[static_cast<size_t>(t.key)] = rockcat_color{255, 0xee, 0, 0};
            CHECK(rockcat_direct_frame(dev, all.data(), static_cast<int>(all.size())) == ROCKCAT_OK);
            CHECK(sent_as(wire, 0)[static_cast<size_t>(t.packet)][static_cast<size_t>(1 + t.at)] == 0xee);
        }
        CHECK(rockcat_direct_end(dev) == ROCKCAT_OK && stored_effect_of(dev, active) == ROCKCAT_EFFECT_HEARTBEAT);
        CHECK(sent_as(wire, 0x0e).back() == (std::vector<uint8_t>{0x0e, 0x05, 0x00, 0x00, 0x00}));
        rockcat_close(dev);
    }
    // the picture of a Magma: a zone shows the average of its keys, the same number that goes over the wire. a Vulcan Pro has a
    // light per key and keeps what it gets
    for (const char *name : {"magma", "vulcan-pro"}) {
        std::vector<std::vector<uint8_t>> wire;
        rockcat_device *dev = open_tapped(name, wire);
        const rockcat_caps *caps = rockcat_get_caps(dev);
        std::vector<rockcat_color> keys(static_cast<size_t>(caps->led_count), rockcat_color{255, 0, 0, 0});
        for (int i = 1; i <= 12; ++i)
            keys[static_cast<size_t>(i)] = rockcat_color{255, 240, 0, 0};
        keys[1].a = 128;
        const std::vector<rockcat_color> before = keys;
        CHECK(rockcat_direct_begin(dev) == ROCKCAT_OK && rockcat_direct_frame(dev, keys.data(), caps->led_count) == ROCKCAT_OK);
        CHECK(rockcat_keyboard_share_lights(caps, keys.data(), caps->led_count) == ROCKCAT_OK);
        if (std::strcmp(name, "magma") == 0) {
            const auto w = sent_as(wire, 0).back();
            CHECK(keys[1].r == w[4] && keys[1].r > 0 && keys[22].r == w[4] && keys[5].r == w[5] && keys[9].r == w[6] && keys[13].r == 0 && w[7] == 0);
        } else {
            CHECK(std::memcmp(keys.data(), before.data(), keys.size() * sizeof keys[0]) == 0);
        }
        CHECK(rockcat_keyboard_share_lights(caps, keys.data(), 3) == ROCKCAT_ERR_ARGUMENT);
        rockcat_direct_end(dev);
        rockcat_close(dev);
    }
    // the II Max has F4 and 5 the other way round in its frames than in its light report
    {
        std::vector<std::vector<uint8_t>> wire;
        rockcat_device *dev = open_tapped("vulcan-ii-max", wire);
        auto place = [&](int key, bool stream) {
            wire.clear();
            const rockcat_color dark{255, 0, 0, 0}, lit{255, 0xee, 0xee, 0xee};
            if (stream) {
                std::vector<rockcat_color> all(static_cast<size_t>(dev->desc->caps.led_count), dark);
                all[static_cast<size_t>(key)] = lit;
                rockcat_direct_frame(dev, all.data(), static_cast<int>(all.size()));
                const auto w = sent_as(wire, 0);
                for (size_t n = 0; n < w.size(); ++n)
                    for (size_t k = 5; k < w[n].size(); ++k)
                        if (w[n][k] == 0xee)
                            return static_cast<int>(n * 60 + k - 5);
                return -1;
            }
            rockcat_profile *p = nullptr;
            if (rockcat_profile_read(dev, 1, &p) != ROCKCAT_OK)
                return -1;
            for (int led = 1; led < dev->desc->caps.led_count; ++led)
                rockcat_profile_set_led(p, led, led == key ? lit : dark, 1);
            rockcat_profile_write(dev, p);
            rockcat_profile_free(p);
            const auto w = sent_as(wire, 0x11);
            for (size_t k = 9; w.size() == 1 && k < w[0].size(); ++k)
                if (w[0][k] == 0xee)
                    return static_cast<int>(k - 9);
            return -2;
        };
        CHECK(rockcat_direct_begin(dev) == ROCKCAT_OK);
        CHECK(place(5, true) == place(27, false) && place(27, true) == place(5, false));
        CHECK(place(46, true) == place(46, false));
        CHECK(rockcat_direct_end(dev) == ROCKCAT_OK);
        rockcat_close(dev);
    }
    return failures ? 1 : 0;
}

// Suora against its pretend self: output reports and 64 byte packets instead of feature reports
static int suora_checks()
{
    int failures = 0;
    setenv("ROCKCAT_SIM", "suora", 1);
    rockcat_device *dev = nullptr;
    CHECK(rockcat_open(nullptr, &dev) == ROCKCAT_OK && dev);
    if (!dev)
        return 1;
    char fw[16] = "";
    CHECK(rockcat_get_firmware_version(dev, fw, sizeof fw) == ROCKCAT_OK && std::strcmp(fw, "1.24") == 0);
    rockcat_profile *p = nullptr;
    CHECK(rockcat_profile_read(dev, 0, &p) == ROCKCAT_OK && p);
    if (!p)
        return 1;
    rockcat_assignment a{};
    CHECK(rockcat_profile_get_input(p, 0, 24, &a) == ROCKCAT_OK && a.type == 0x14); // Q
    CHECK(rockcat_profile_get_input(p, 0, 41, &a) == ROCKCAT_OK && a.type == 0x3a); // F1, type 10
    CHECK(rockcat_profile_get_input(p, 0, 0, &a) == ROCKCAT_ERR_ARGUMENT);          // an empty matrix place
    rockcat_assignment b{0x05, 0, 0}, sc{ROCKCAT_KF_SHORTCUT, 0x01, 0x06}, mute{ROCKCAT_KF_MUTE, 0, 0}, three{ROCKCAT_KF_SHORTCUT, 0x07, 0x06};
    CHECK(rockcat_profile_set_input(p, 0, 24, &b) == ROCKCAT_OK);
    CHECK(rockcat_profile_set_input(p, 0, 48, &sc) == ROCKCAT_OK);     // A -> ctrl+c
    CHECK(rockcat_profile_set_input(p, 0, 48, &three) == ROCKCAT_ERR_ARGUMENT); // three modifiers dont fit
    CHECK(rockcat_profile_set_input(p, 0, 31, &mute) == ROCKCAT_OK);   // H -> mute
    CHECK(rockcat_profile_set_input(p, 0, 41, &b) == ROCKCAT_ERR_ARGUMENT); // F1 takes nothing else
    CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_EFFECT, ROCKCAT_EFFECT_FULLY_LIT) == ROCKCAT_OK);
    CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_BRIGHTNESS, 128) == ROCKCAT_OK);
    CHECK(rockcat_profile_write(dev, p) == ROCKCAT_OK);
    rockcat_profile_free(p);
    p = nullptr;
    CHECK(rockcat_profile_read(dev, 0, &p) == ROCKCAT_OK && p);
    if (!p)
        return 1;
    CHECK(rockcat_profile_get_input(p, 0, 24, &a) == ROCKCAT_OK && a.type == 0x05);
    CHECK(rockcat_profile_get_input(p, 0, 48, &a) == ROCKCAT_OK && a.type == ROCKCAT_KF_SHORTCUT && a.param1 == 0x01 && a.param2 == 0x06);
    CHECK(rockcat_profile_get_input(p, 0, 31, &a) == ROCKCAT_OK && a.type == ROCKCAT_KF_MUTE);
    int v = 0;
    CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_EFFECT, &v) == ROCKCAT_OK && v == ROCKCAT_EFFECT_FULLY_LIT);
    CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_BRIGHTNESS, &v) == ROCKCAT_OK && v == 127); // step 5 of 10
    CHECK(rockcat_profile_reset_inputs(p) == ROCKCAT_OK);
    CHECK(rockcat_profile_get_input(p, 0, 24, &a) == ROCKCAT_OK && a.type == 0x14);
    rockcat_profile_free(p);
    rockcat_close(dev);
    return failures ? 1 : 0;
}

// Suora FX: the recording of a real one, then its pretend self (which refuses a wrong checksum)
static int suora_fx_checks(const char *file)
{
    int failures = 0, v = 0;
    rockcat_assignment a{};
    rockcat_color c{};
    rockcat_device_info info;
    std::unique_ptr<transport> rep = transport_replay(file, &info);
    if (!rep)
        return fail("cant read the recording");
    rockcat_device *dev = device_from_transport(std::move(rep), info);
    rockcat_profile *p = nullptr;
    CHECK(rockcat_profile_read(dev, 0, &p) == ROCKCAT_OK && p);
    CHECK(rockcat_replay_verdict(dev, 1) == ROCKCAT_OK);
    if (p) {
        CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_EFFECT, &v) == ROCKCAT_OK && v == ROCKCAT_EFFECT_FULLY_LIT);
        CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_EFFECT_SPEED, &v) == ROCKCAT_OK && v == 4); // 7, counted from the slow end
        CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_BRIGHTNESS, &v) == ROCKCAT_OK && v == 255);
        CHECK(rockcat_profile_get_led(p, 5, &c, nullptr) == ROCKCAT_OK && c.r == 0 && c.g == 255 && c.b == 255); // one colour for all: cyan
        // the colours per key under it show up once the effect changes
        CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_EFFECT, ROCKCAT_EFFECT_SNAIL) == ROCKCAT_OK);
        CHECK(rockcat_profile_get_led(p, 5, &c, nullptr) == ROCKCAT_OK && c.r == 0x1f && c.g == 0x2b && c.b == 0x3a);
        // fresh out of the box every key is itself
        for (int i = 0; i < 126; ++i) {
            rockcat_assignment f{};
            if (rockcat_profile_get_input(p, 0, i, &a) == ROCKCAT_OK)
                CHECK(rockcat_profile_factory_input(p, 0, i, &f) == ROCKCAT_OK && a.type == f.type);
        }
        CHECK(rockcat_profile_get_input(p, 0, 6, &a) == ROCKCAT_OK && a.type == 0xe3); // left windows, which has an extra 1 in its slot
    }
    rockcat_profile_free(p);
    rockcat_close(dev);

    setenv("ROCKCAT_SIM", "suora-fx", 1);
    dev = nullptr;
    CHECK(rockcat_open(nullptr, &dev) == ROCKCAT_OK && dev);
    if (!dev)
        return 1;
    char fw[16] = "";
    CHECK(rockcat_get_firmware_version(dev, fw, sizeof fw) == ROCKCAT_OK && std::strcmp(fw, "3.00") == 0);
    const rockcat_caps *caps = rockcat_get_caps(dev);
    CHECK((caps->effects >> ROCKCAT_EFFECT_SCANNING) & 1); // past 32 bits
    CHECK(rockcat_effect_takes(caps, ROCKCAT_EFFECT_WAVE, ROCKCAT_SET_EFFECT_DIRECTION) && !rockcat_effect_takes(caps, ROCKCAT_EFFECT_WAVE, ROCKCAT_SET_EFFECT_COLOR));
    p = nullptr;
    CHECK(rockcat_profile_read(dev, 0, &p) == ROCKCAT_OK && p);
    if (!p)
        return 1;
    const rockcat_assignment b{0x05, 0, 0}, sc{ROCKCAT_KF_SHORTCUT, 0x01, 0x06}, mute{ROCKCAT_KF_MUTE, 0, 0}, sleep{0x82, 0, 0}, macro{ROCKCAT_KF_MACRO, 0, 0};
    CHECK(rockcat_profile_get_input(p, 0, 126, &a) == ROCKCAT_ERR_ARGUMENT);
    CHECK(rockcat_profile_set_input(p, 0, 5, &b) == ROCKCAT_OK);
    CHECK(rockcat_profile_set_input(p, 0, 17, &mute) == ROCKCAT_OK);
    CHECK(rockcat_profile_set_input(p, 0, 23, &sc) == ROCKCAT_OK);
    CHECK(rockcat_profile_set_input(p, 0, 29, &sleep) == ROCKCAT_OK);
    CHECK(rockcat_profile_set_input(p, 0, 60, &b) == ROCKCAT_ERR_ARGUMENT && rockcat_profile_input_room(p, 0, 60) == 0);   // Fn
    CHECK(rockcat_profile_set_input(p, 0, 125, &b) == ROCKCAT_ERR_ARGUMENT && rockcat_profile_input_room(p, 0, 125) == 0); // Mode
    CHECK(rockcat_profile_set_input(p, 0, 80, &b) == ROCKCAT_ERR_ARGUMENT); // Enter of an ISO board
    // two macros, one held, one with a wait that needs a word of its own
    rockcat_macro m{}, n{}, back{};
    m.count = 2;
    m.loop = 3;
    m.keys[0] = {0x04, ROCKCAT_KEY_PRESS, 1500};
    m.keys[1] = {0x04, ROCKCAT_KEY_RELEASE, 0};
    n = m;
    n.mode = ROCKCAT_MACRO_WHILE_PRESSED;
    n.keys[0].delay_ms = 0; // the keyboard cant do less than 10
    CHECK(rockcat_profile_set_macro(p, 0, 8, &m) == ROCKCAT_OK && rockcat_profile_set_input(p, 0, 8, &macro) == ROCKCAT_OK);
    CHECK(rockcat_profile_set_macro(p, 0, 9, &n) == ROCKCAT_OK && rockcat_profile_set_input(p, 0, 9, &macro) == ROCKCAT_OK);
    n.count = 100;
    CHECK(rockcat_profile_set_macro(p, 0, 10, &n) == ROCKCAT_ERR_ARGUMENT); // 94 events is all there is room for
    CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_EFFECT, ROCKCAT_EFFECT_WATER) == ROCKCAT_ERR_ARGUMENT);
    CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_EFFECT, ROCKCAT_EFFECT_RADAR) == ROCKCAT_OK);
    CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_EFFECT_DIRECTION, ROCKCAT_FLOW_LEFT) == ROCKCAT_OK);
    CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_EFFECT_COLOR, ROCKCAT_EFFECT_COLORS) == ROCKCAT_ERR_ARGUMENT);
    CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_EFFECT_COLOR, ROCKCAT_EFFECT_COLORS - 1) == ROCKCAT_OK);
    CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_EFFECT_SPEED, 10) == ROCKCAT_OK);
    CHECK(rockcat_profile_set_led(p, 8, rockcat_color{255, 1, 2, 3}, 1) == ROCKCAT_OK);
    CHECK(rockcat_profile_write(dev, p) == ROCKCAT_OK);
    rockcat_profile_free(p);
    p = nullptr;
    CHECK(rockcat_profile_read(dev, 0, &p) == ROCKCAT_OK && p);
    if (!p)
        return 1;
    CHECK(rockcat_profile_get_input(p, 0, 5, &a) == ROCKCAT_OK && a.type == 0x05);
    CHECK(rockcat_profile_get_input(p, 0, 17, &a) == ROCKCAT_OK && a.type == ROCKCAT_KF_MUTE);
    CHECK(rockcat_profile_get_input(p, 0, 23, &a) == ROCKCAT_OK && a.type == ROCKCAT_KF_SHORTCUT && a.param1 == 0x01 && a.param2 == 0x06);
    CHECK(rockcat_profile_get_input(p, 0, 29, &a) == ROCKCAT_OK && a.type == 0x82);
    CHECK(rockcat_profile_get_macro(dev, p, 0, 8, &back) == ROCKCAT_OK && back.count == 2 && back.loop == 3 && back.keys[0].delay_ms == 1500 &&
          back.keys[1].action == ROCKCAT_KEY_RELEASE && back.mode == ROCKCAT_MACRO_ON_PRESS);
    CHECK(rockcat_profile_get_macro(dev, p, 0, 9, &back) == ROCKCAT_OK && back.mode == ROCKCAT_MACRO_WHILE_PRESSED && back.keys[0].delay_ms == 10);
    CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_EFFECT, &v) == ROCKCAT_OK && v == ROCKCAT_EFFECT_RADAR);
    CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_EFFECT_DIRECTION, &v) == ROCKCAT_OK && v == ROCKCAT_FLOW_LEFT);
    CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_EFFECT_COLOR, &v) == ROCKCAT_OK && v == ROCKCAT_EFFECT_COLORS - 1);
    CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_EFFECT_SPEED, &v) == ROCKCAT_OK && v == 10);
    CHECK(rockcat_profile_get_led(p, 8, &c, nullptr) == ROCKCAT_OK && c.r == 1 && c.g == 2 && c.b == 3);
    CHECK(rockcat_profile_reset_inputs(p) == ROCKCAT_OK);
    CHECK(rockcat_profile_get_input(p, 0, 5, &a) == ROCKCAT_OK && a.type == 0x29);
    rockcat_profile_free(p);

    // light from the pc goes through one colour of its palette: the whole board at once, nothing per key
    CHECK((caps->features & ROCKCAT_HAS_DIRECT_LIGHT) && (caps->features & ROCKCAT_DIRECT_ONE_COLOUR));
    const uint64_t drawn = rockcat_engine_effects(caps);
    CHECK(((drawn >> ROCKCAT_EFFECT_COLOR_FLOW) & 1) && !((drawn >> ROCKCAT_EFFECT_WAVE) & 1) && !((drawn >> ROCKCAT_EFFECT_RIPPLE) & 1));
    std::vector<rockcat_color> frame(static_cast<size_t>(caps->led_count), rockcat_color{255, 200, 100, 0});
    CHECK(rockcat_direct_begin(dev) == ROCKCAT_OK);
    CHECK(rockcat_direct_frame(dev, frame.data(), caps->led_count) == ROCKCAT_OK);
    CHECK(rockcat_direct_frame(dev, frame.data(), 1) == ROCKCAT_OK);
    CHECK(rockcat_direct_frame(dev, frame.data(), 7) == ROCKCAT_ERR_ARGUMENT);
    // meanwhile the profile shows what was picked and not what the pc put there, also to another program
    auto radar_still = [&](rockcat_device *d, int speed) {
        rockcat_profile *q = nullptr;
        CHECK(rockcat_profile_read(d, 0, &q) == ROCKCAT_OK && q);
        if (!q)
            return;
        CHECK(rockcat_profile_get_int(q, ROCKCAT_SET_EFFECT, &v) == ROCKCAT_OK && v == ROCKCAT_EFFECT_RADAR);
        CHECK(rockcat_profile_get_int(q, ROCKCAT_SET_EFFECT_COLOR, &v) == ROCKCAT_OK && v == ROCKCAT_EFFECT_COLORS - 1);
        CHECK(rockcat_profile_get_int(q, ROCKCAT_SET_EFFECT_SPEED, &v) == ROCKCAT_OK && v == speed);
        rockcat_profile_free(q);
    };
    radar_still(dev, 10);
    p = nullptr;
    CHECK(rockcat_profile_read(dev, 0, &p) == ROCKCAT_OK && p);
    if (!p)
        return 1;
    CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_EFFECT_SPEED, 3) == ROCKCAT_OK && rockcat_profile_write(dev, p) == ROCKCAT_OK);
    rockcat_profile_free(p);
    radar_still(dev, 3);
    CHECK(rockcat_direct_frame(dev, frame.data(), 1) == ROCKCAT_OK); // still the pcs
    CHECK(rockcat_direct_end(dev) == ROCKCAT_OK);
    radar_still(dev, 3);
    CHECK(rockcat_direct_end(dev) == ROCKCAT_OK); // twice is fine
    radar_still(dev, 3);
    rockcat_close(dev);
    return failures ? 1 : 0;
}

// the devices whose light is known from OpenRGB and nothing else. nobody here has one, so this holds the bytes against what OpenRGB sends
static int light_checks()
{
    int failures = 0;
    own_config_dir();
    using bytes = std::vector<uint8_t>;
    const rockcat_color red{255, 0xff, 0, 0}, half{128, 0, 0xff, 0};

    // the Kain relatives: where a light sits in the settings, and in a frame
    const struct {
        const char *name;
        int leds;
        size_t settings, stride, frame, frame_stride;
    } pros[] = {{"burst-core", 1, 0x3f, 10, 11, 3}, {"burst-pro", 2, 0x3f, 10, 11, 3}, {"kone-pro", 2, 0x45, 5, 11, 3}, {"kone-xp", 20, 0xae, 6, 0x7a, 6}};
    for (const auto &t : pros) {
        std::fprintf(stderr, "%s\n", t.name);
        std::vector<bytes> wire;
        rockcat_device *dev = open_tapped(t.name, wire);
        CHECK(dev && dev->desc && dev->desc->interface_number == 3 && dev->desc->caps.led_count == t.leds);
        if (!dev || !dev->desc)
            return 1;
        CHECK(rockcat_set_active_profile(dev, 3) == ROCKCAT_OK);
        rockcat_profile *p = nullptr;
        CHECK(rockcat_profile_read(dev, 3, &p) == ROCKCAT_OK && p);
        if (!p)
            return 1;
        std::vector<uint8_t> before(512), after(512);
        const size_t n = static_cast<size_t>(rockcat_profile_export(p, before.data(), before.size()));
        const int last = t.leds - 1;
        CHECK(rockcat_profile_set_led(p, last, rockcat_color{200, 1, 2, 3}, 1) == ROCKCAT_OK);
        CHECK(rockcat_profile_set_led(p, t.leds, red, 1) == ROCKCAT_ERR_ARGUMENT);
        CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_EFFECT, ROCKCAT_EFFECT_FIRE) == ROCKCAT_ERR_UNSUPPORTED);
        CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_EFFECT, ROCKCAT_EFFECT_SNAKE) == ROCKCAT_ERR_ARGUMENT);
        CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_EFFECT, ROCKCAT_EFFECT_BREATHING) == ROCKCAT_OK);
        CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_EFFECT_SPEED, 9) == ROCKCAT_OK);
        CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_BRIGHTNESS, 77) == ROCKCAT_OK);
        wire.clear();
        CHECK(rockcat_profile_write(dev, p) == ROCKCAT_OK);
        const std::vector<bytes> out = sent_as(wire, 0x06);
        CHECK(out.size() == 1 && out[0].size() == t.settings);
        if (out.size() == 1 && out[0].size() == t.settings) {
            const bytes &w = out[0];
            const uint8_t *l = w.data() + 0x24 + t.stride * static_cast<size_t>(last);
            CHECK(w[2] == 3 && w[0x1e] == 3 && w[0x1f] == 9 && w[0x20] == 77);
            CHECK(l[0] == 0x14 && l[1] == 200 && l[2] == 1 && l[3] == 2 && l[4] == 3);
            CHECK(checksum_ok(w.data(), w.size()));
            // whatever is not light stays what it was
            const uint8_t *old = before.data() + n - t.settings;
            CHECK(std::memcmp(old, w.data(), 0x1e) == 0);
        }
        rockcat_profile_free(p);
        CHECK(stored_effect_of(dev, 3) == ROCKCAT_EFFECT_BREATHING && stored_effect_of(dev, 0) == ROCKCAT_EFFECT_COLORWAVE);
        wire.clear();
        std::vector<rockcat_color> frame(static_cast<size_t>(t.leds), red);
        frame.back() = half;
        CHECK(rockcat_direct_begin(dev) == ROCKCAT_OK && rockcat_direct_frame(dev, frame.data(), t.leds) == ROCKCAT_OK && rockcat_direct_end(dev) == ROCKCAT_OK);
        CHECK(sent_as(wire, 0x0e) == (std::vector<bytes>{{0x0e, 6, 1, 1, 0, 0xff}, {0x0e, 6, 1, 0, 0, 0xff}}));
        bytes want(t.frame, 0);
        want[0] = 0x0d;
        want[1] = static_cast<uint8_t>(t.frame);
        for (int i = 0; i < t.leds; ++i) {
            uint8_t *at = want.data() + 2 + t.frame_stride * static_cast<size_t>(i);
            at[i == last ? 1 : 0] = i == last ? 128 : 255;
            for (size_t k = 3; k < t.frame_stride; ++k)
                at[k] = 0xff;
        }
        CHECK(sent_as(wire, 0x0d) == std::vector<bytes>{want});
        rockcat_close(dev);
    }

    {
        std::fprintf(stderr, "sense-aimo\n");
        std::vector<bytes> wire;
        rockcat_device *dev = open_tapped("sense-aimo", wire);
        CHECK(dev && dev->desc);
        if (!dev || !dev->desc)
            return 1;
        char fw[16] = "";
        CHECK(rockcat_get_firmware_version(dev, fw, sizeof fw) == ROCKCAT_OK && std::strcmp(fw, "1.16") == 0);
        // a new pad has 9, and gets it back
        CHECK(rockcat_direct_begin(dev) == ROCKCAT_OK && stored_effect_of(dev, 0) == 11);
        CHECK(rockcat_direct_end(dev) == ROCKCAT_OK && stored_effect_of(dev, 0) == ROCKCAT_EFFECT_AIMO);
        wire.clear();
        rockcat_profile *p = nullptr;
        CHECK(rockcat_profile_read(dev, 0, &p) == ROCKCAT_OK && p);
        if (!p)
            return 1;
        CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_EFFECT, ROCKCAT_EFFECT_BREATHING) == ROCKCAT_OK && rockcat_profile_set_led(p, 1, rockcat_color{255, 0, 0xff, 0}, 1) == ROCKCAT_OK);
        for (int v = 1; v <= 11; ++v) {
            int back = 0;
            CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_EFFECT_SPEED, v) == ROCKCAT_OK && rockcat_profile_get_int(p, ROCKCAT_SET_EFFECT_SPEED, &back) == ROCKCAT_OK && back == v);
        }
        CHECK(rockcat_profile_write(dev, p) == ROCKCAT_OK);
        rockcat_profile_free(p);
        // 11 = as fast as it goes = 0 on the pad. the theme byte at the end is Swarms and stays
        CHECK(sent_as(wire, 2) == (std::vector<bytes>{{2, 0, 3, 0, 255, 0, 0xff, 0, 0, 0xff, 3, 0, 255, 0, 0, 0xff, 0, 0xff, 0x80}}));
        wire.clear();
        const rockcat_color two[2] = {red, half};
        CHECK(rockcat_direct_begin(dev) == ROCKCAT_OK && stored_effect_of(dev, 0) == 11);
        CHECK(rockcat_direct_frame(dev, two, 2) == ROCKCAT_OK);
        CHECK(sent_as(wire, 3) == (std::vector<bytes>{{3, 0xff, 0, 0, 0xff, 0, 128, 0, 0xff}}));
        CHECK(rockcat_direct_end(dev) == ROCKCAT_OK && stored_effect_of(dev, 0) == ROCKCAT_EFFECT_BREATHING);
        // one that isnt active goes in through 06, a 02 would switch to it
        wire.clear();
        uint8_t active = 9, count = 0;
        CHECK(rockcat_profile_read(dev, 3, &p) == ROCKCAT_OK && rockcat_profile_set_int(p, ROCKCAT_SET_EFFECT, ROCKCAT_EFFECT_HEARTBEAT) == ROCKCAT_OK);
        CHECK(rockcat_profile_write(dev, p) == ROCKCAT_OK);
        rockcat_profile_free(p);
        CHECK(sent_as(wire, 2).empty() && sent_as(wire, 6).size() == 1);
        CHECK(rockcat_get_active_profile(dev, &active, &count) == ROCKCAT_OK && active == 0 && count == 5);
        CHECK(stored_effect_of(dev, 3) == ROCKCAT_EFFECT_HEARTBEAT && stored_effect_of(dev, 0) == ROCKCAT_EFFECT_BREATHING && stored_effect_of(dev, 4) == ROCKCAT_EFFECT_AIMO);
        // switching takes the profile along and changes nothing in it
        CHECK(rockcat_set_active_profile(dev, 3) == ROCKCAT_OK && rockcat_get_active_profile(dev, &active, nullptr) == ROCKCAT_OK && active == 3);
        CHECK(stored_effect_of(dev, 3) == ROCKCAT_EFFECT_HEARTBEAT && stored_effect_of(dev, 0) == ROCKCAT_EFFECT_BREATHING);
        CHECK(rockcat_set_active_profile(dev, 5) != ROCKCAT_OK);
        rockcat_close(dev);
    }

    {
        std::fprintf(stderr, "valo\n");
        std::vector<bytes> wire;
        rockcat_device *dev = open_tapped("valo", wire);
        CHECK(dev && dev->desc);
        if (!dev || !dev->desc)
            return 1;
        char fw[16] = "";
        uint8_t active = 9, count = 0;
        int v = -1;
        CHECK(rockcat_get_firmware_version(dev, fw, sizeof fw) == ROCKCAT_OK && std::strcmp(fw, "1.93") == 0);
        CHECK(rockcat_get_active_profile(dev, &active, &count) == ROCKCAT_OK && active == 4 && count == 5);
        rockcat_profile *before = nullptr;
        CHECK(rockcat_profile_read(dev, 4, &before) == ROCKCAT_OK && before);
        // one brightness, everything else as it was, and the checksum made new (the one it hands out is stale)
        wire.clear();
        CHECK(rockcat_device_set_int(dev, ROCKCAT_DEVICE_KEY_LIGHT, 2) == ROCKCAT_OK && rockcat_device_get_int(dev, ROCKCAT_DEVICE_KEY_LIGHT, &v) == ROCKCAT_OK && v == 2);
        CHECK(sent_as(wire, 0x11) == (std::vector<bytes>{{0x11, 0x10, 0, 5, 5, 2, 0x32, 0x32, 0xc8, 0, 0xc8, 0, 0x1f, 0, 0, 0x2f, 0x02}}));
        // locked is the opposite of what the keyboard keeps
        CHECK(rockcat_device_get_int(dev, ROCKCAT_DEVICE_LOCKED_KEYS, &v) == ROCKCAT_OK && v == 0);
        CHECK(rockcat_device_set_int(dev, ROCKCAT_DEVICE_LOCKED_KEYS, 0x09) == ROCKCAT_OK && rockcat_device_get_int(dev, ROCKCAT_DEVICE_LOCKED_KEYS, &v) == ROCKCAT_OK && v == 0x09);
        CHECK(sent_as(wire, 0x11).back()[12] == 0x16);
        CHECK(rockcat_device_set_int(dev, ROCKCAT_DEVICE_LCD_CONTRAST, 3) == ROCKCAT_OK && rockcat_device_set_int(dev, ROCKCAT_DEVICE_ESC_SWAP, 1) == ROCKCAT_OK);
        CHECK(sent_as(wire, 0x13) == (std::vector<bytes>{{0x13, 3}}) && sent_as(wire, 0x14) == (std::vector<bytes>{{0x14, 1}}));
        for (const auto &bad : {std::make_pair(ROCKCAT_DEVICE_KEY_LIGHT, 6), std::make_pair(ROCKCAT_DEVICE_DIM_AFTER, 0), std::make_pair(ROCKCAT_DEVICE_LOCKED_KEYS, 32)})
            CHECK(rockcat_device_set_int(dev, bad.first, bad.second) == ROCKCAT_ERR_ARGUMENT);
        CHECK(rockcat_device_get_int(dev, ROCKCAT_DEVICE_CLICK_DEBOUNCE, &v) == ROCKCAT_ERR_UNSUPPORTED);
        // another profile: the layers stay, only the one there is no such layer for becomes the first
        wire.clear();
        CHECK(rockcat_set_active_profile(dev, 1) == ROCKCAT_OK && rockcat_get_active_profile(dev, &active, nullptr) == ROCKCAT_OK && active == 1);
        CHECK(sent_as(wire, 0x12) == (std::vector<bytes>{{0x12, 0x0d, 0, 1, 0, 0, 1, 0, 2, 0, 3, 0, 4, 0}}));
        // a backup brings the keyboard back, once
        wire.clear();
        CHECK(before && rockcat_profile_write(dev, before) == ROCKCAT_OK && rockcat_profile_write(dev, before) == ROCKCAT_OK);
        rockcat_profile_free(before);
        CHECK(sent_as(wire, 0x11).size() == 1 && sent_as(wire, 0x12).empty() && sent_as(wire, 0x13).size() == 1 && sent_as(wire, 0x14).size() == 1);
        CHECK(rockcat_device_get_int(dev, ROCKCAT_DEVICE_KEY_LIGHT, &v) == ROCKCAT_OK && v == 5);
        // what it says by itself
        rockcat_event ev{};
        const uint8_t typing[12] = {0, 0, 4}, profile[12] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 3, 0}, macro[12] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 3, 37, 0};
        CHECK(!dev->desc->family->decode_event(typing, 12, &ev));
        CHECK(dev->desc->family->decode_event(profile, 12, &ev) && ev.type == ROCKCAT_EVENT_CHANGED);
        CHECK(dev->desc->family->decode_event(macro, 12, &ev) && ev.type == ROCKCAT_EVENT_HOST_ACTION && ev.value == 37);

        // its macro keys: kept on the pc, the keyboard only gets told on which layers it should leave them alone
        rockcat_profile *p = nullptr;
        rockcat_assignment a{};
        CHECK(rockcat_profile_read(dev, 4, &p) == ROCKCAT_OK && p);
        CHECK(rockcat_profile_get_input(p, 0, 1, &a) == ROCKCAT_OK && a.type == ROCKCAT_KF_SHORTCUT && a.param1 == 2 && a.param2 == 0x1e);
        CHECK(rockcat_profile_get_input(p, 3, 19, &a) == ROCKCAT_OK && a.type == ROCKCAT_KF_SHORTCUT && a.param1 == 1 && a.param2 == 0x1e);
        CHECK(rockcat_profile_get_input(p, 0, 17, &a) == ROCKCAT_OK && a.type == ROCKCAT_KF_MUTE && rockcat_profile_get_input(p, 0, 40, &a) == ROCKCAT_OK && a.type == ROCKCAT_KF_DISABLED);
        CHECK(rockcat_profile_get_input(p, 4, 0, &a) != ROCKCAT_OK && rockcat_profile_get_input(p, 0, 41, &a) != ROCKCAT_OK);
        const rockcat_assignment easy{0xbf, 0, 0}, macro_key{ROCKCAT_KF_MACRO, 0, 0}, copy{ROCKCAT_KF_SHORTCUT, 1, 0x06}, f13{0x68, 0, 0}, second{ROCKCAT_KF_PROFILE_1 + 1, 0, 0};
        CHECK(rockcat_profile_set_input(p, 0, 0, &easy) == ROCKCAT_ERR_ARGUMENT);
        rockcat_macro m{};
        m.loop = 2;
        std::snprintf(m.name, sizeof m.name, "two; words");
        for (int i = 0; i < 2; ++i) {
            m.keys[m.count++] = rockcat_keystroke{static_cast<uint8_t>(0x04 + i), ROCKCAT_KEY_PRESS, 5};
            m.keys[m.count++] = rockcat_keystroke{static_cast<uint8_t>(0x04 + i), ROCKCAT_KEY_RELEASE, 5};
        }
        rockcat_macro forever = m;
        forever.mode = ROCKCAT_MACRO_INFINITE;
        forever.name[0] = 0;
        CHECK(rockcat_profile_set_macro(p, 1, 0, &m) == ROCKCAT_OK && rockcat_profile_set_input(p, 1, 0, &macro_key) == ROCKCAT_OK);
        CHECK(rockcat_profile_set_macro(p, 1, 2, &forever) == ROCKCAT_OK && rockcat_profile_set_input(p, 1, 2, &macro_key) == ROCKCAT_OK);
        CHECK(rockcat_profile_set_input(p, 1, 36, &copy) == ROCKCAT_OK && rockcat_profile_set_input(p, 1, 37, &f13) == ROCKCAT_OK && rockcat_profile_set_input(p, 1, 38, &second) == ROCKCAT_OK);
        wire.clear();
        CHECK(rockcat_profile_write(dev, p) == ROCKCAT_OK && rockcat_profile_write(dev, p) == ROCKCAT_OK);
        bytes where{0x15, 0x18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 1, 1, 0x1b, 0};
        CHECK(sent_as(wire, 0x15) == std::vector<bytes>{where} && wire.size() == 1);
        std::vector<uint8_t> saved(20000);
        const int size = rockcat_profile_export(p, saved.data(), saved.size());
        rockcat_profile_free(p);
        auto kept = [&](rockcat_profile *q) {
            rockcat_macro got{};
            CHECK(rockcat_profile_get_macro(dev, q, 1, 0, &got) == ROCKCAT_OK && got.count == 4 && got.loop == 2 && std::strcmp(got.name, "two; words") == 0 &&
                  got.keys[3].key == 5 && got.keys[3].action == ROCKCAT_KEY_RELEASE && got.keys[3].delay_ms == 5);
            CHECK(rockcat_profile_get_input(q, 1, 36, &a) == ROCKCAT_OK && a.type == copy.type && a.param1 == 1 && a.param2 == 0x06);
        };
        CHECK(rockcat_profile_read(dev, 4, &p) == ROCKCAT_OK && p);
        kept(p);
        // a backup carries them, one from before they existed leaves them alone, one with nonsense in it is refused
        CHECK(size > 19 && rockcat_profile_reset_inputs(p) == ROCKCAT_OK && rockcat_profile_write(dev, p) == ROCKCAT_OK && sent_as(wire, 0x15).size() == 2);
        where[20] = 1;
        where[23] = 0x1c;
        CHECK(sent_as(wire, 0x15).back() == where);
        rockcat_profile_free(p);
        p = nullptr;
        // (the header in front of what the family wrote is the same for every device)
        CHECK(rockcat_profile_import(dev, saved.data(), static_cast<size_t>(size), &p) == ROCKCAT_OK && p);
        if (p) {
            kept(p);
            CHECK(rockcat_profile_write(dev, p) == ROCKCAT_OK);
        }
        rockcat_profile_free(p);
        std::vector<uint8_t> payload;
        CHECK(rockcat_profile_read(dev, 4, &p) == ROCKCAT_OK);
        p->export_payload(payload);
        CHECK(payload.size() > 19 && p->import_payload(payload.data(), 19) == ROCKCAT_OK && rockcat_profile_write(dev, p) == ROCKCAT_OK);
        payload.push_back('!');
        CHECK(p->import_payload(payload.data(), payload.size()) == ROCKCAT_ERR_ARGUMENT);
        rockcat_profile_free(p);
        CHECK(rockcat_profile_read(dev, 4, &p) == ROCKCAT_OK);
        kept(p);
        rockcat_profile_free(p);

        // somebody presses them. nothing gets typed for real, what would have been lands in here
        std::mutex lock;
        std::vector<std::pair<int, bool>> typed;
        typist::listen = [&](int code, bool down) {
            std::lock_guard<std::mutex> g(lock);
            typed.push_back({code, down});
        };
        using strokes = std::vector<std::pair<int, bool>>;
        auto press = [&](int type, int value) {
            const uint8_t rep[3] = {0x1f, static_cast<uint8_t>(type), static_cast<uint8_t>(value)};
            CHECK(dev->io->set_feature(rep, sizeof rep) >= 0);
        };
        // waits until that is what was typed and a moment longer, so something too much is noticed as well
        auto expect = [&](const strokes &want) {
            strokes got;
            for (int i = 0; i < 400; ++i) {
                {
                    std::lock_guard<std::mutex> g(lock);
                    got = typed;
                }
                if (got.size() >= want.size())
                    break;
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(40));
            std::lock_guard<std::mutex> g(lock);
            const bool same = typed == want;
            typed.clear();
            return same;
        };
        CHECK(rockcat_set_active_profile(dev, 4) == ROCKCAT_OK);

        // the LCD. what a line turns into first
        char seen[ROCKCAT_LCD_WIDTH + 1], back[ROCKCAT_LCD_TEXT];
        auto looks = [&](const char *text, const char *want) {
            rockcat_lcd_preview(text, 0, 2, 1, seen);
            return std::strcmp(seen, want) == 0;
        };
        CHECK(looks("P{profile} L{layer}", "P3 L2           ") && looks("longer than sixteen", "longer than sixt") && looks("{what} {", "{what} {        "));
        CHECK(looks("gr\u00fc\u00dfe \u0416 21\u00b0C\n", "gruesse ? 21C   ") && looks("{%Y}{", "2") == false && std::isdigit(seen[3]) && seen[4] == '{');
        rockcat_lcd_preview("{time}", 0, 0, 0, seen);
        CHECK(seen[2] == ':' && seen[5] == ' ');
        rockcat_lcd_preview("{cpu} {ram}", 0, 0, 0, seen);
        int cpu = -1, ram = -1;
        CHECK(std::sscanf(seen, "%d%% %d%%", &cpu, &ram) == 2 && cpu >= 0 && cpu <= 100 && ram > 0 && ram <= 100);
        CHECK(rockcat_lcd_state(dev) == ROCKCAT_LCD_READY && rockcat_lcd_set_line(dev, 2, 0, "a") == ROCKCAT_ERR_ARGUMENT && rockcat_lcd_set_line(dev, 0, 3, "a") == ROCKCAT_ERR_ARGUMENT);
        CHECK(rockcat_lcd_set_line(dev, 0, 0, std::string(ROCKCAT_LCD_TEXT, 'a').c_str()) == ROCKCAT_ERR_ARGUMENT && rockcat_lcd_set_seconds(dev, 0, 0) == ROCKCAT_ERR_ARGUMENT);
        CHECK(rockcat_lcd_set_line(dev, 0, 0, "  P{profile} L{layer} = \"1\"\n;") == ROCKCAT_OK && rockcat_lcd_get_line(dev, 0, 0, back, sizeof back) == ROCKCAT_OK &&
              std::strcmp(back, "  P{profile} L{layer} = \"1\" ;") == 0);
        CHECK(rockcat_lcd_set_line(dev, 0, 0, "P{profile} L{layer}") == ROCKCAT_OK && rockcat_lcd_set_line(dev, 1, 0, "one") == ROCKCAT_OK && rockcat_lcd_set_line(dev, 1, 2, "two") == ROCKCAT_OK &&
              rockcat_lcd_set_seconds(dev, 1, 1) == ROCKCAT_OK);
        // too long ones. every 50 ms like a clock would, that is what gets written down when it changes: when and what
        auto played = [](std::vector<const char *> lines, int seconds, int scroll, int speed, int until, int centered = 0) {
            lines.resize(ROCKCAT_LCD_LINES);
            rockcat_lcd_player play{};
            std::vector<std::pair<int, std::string>> out;
            char now[ROCKCAT_LCD_WIDTH + 1];
            for (int ms = 0; ms <= until; ms += 50) {
                rockcat_lcd_play(&play, lines.data(), seconds, scroll, centered, speed, 1000000 + ms, 0, 0, now);
                if (out.empty() || out.back().second != now)
                    out.push_back({ms, now});
            }
            return out;
        };
        using film = std::vector<std::pair<int, std::string>>;
        const char *const wide = "0123456789abcdefXY"; // 18, so with the gap its 21 steps around
        film f = played({wide}, 5, ROCKCAT_LCD_SCROLL_LEFT, 4, 7000);
        CHECK(f.size() == 22 && f[0].second == "0123456789abcdef" && f[1] == std::make_pair(1250, std::string("123456789abcdefX")) && f[2].first == 1500 &&
              f[3].second == "3456789abcdefXY " && f[20].second == " 0123456789abcde" && f[21] == std::make_pair(6250, f[0].second));
        f = played({wide}, 5, ROCKCAT_LCD_SCROLL_RIGHT, 2, 2600);
        CHECK(f.size() == 4 && f[0].second == "0123456789abcdef" && f[1] == std::make_pair(1500, std::string(" 0123456789abcde")) && f[3] == std::make_pair(2500, std::string("   0123456789abc")));
        f = played({wide}, 5, ROCKCAT_LCD_SCROLL_BOUNCE, 4, 4000);
        CHECK(f.size() == 5 && f[2] == std::make_pair(1500, std::string("23456789abcdefXY")) && f[3] == std::make_pair(2750, std::string("123456789abcdefX")) && f[4].second == f[0].second);
        f = played({wide}, 5, ROCKCAT_LCD_SCROLL_OFF, 4, 9000);
        CHECK(f.size() == 1 && f[0].second == "0123456789abcdef");
        // one that fits exactly stands still. a long one gets to its end before its the next ones turn, however short its time is
        f = played({"0123456789abcdef"}, 1, ROCKCAT_LCD_SCROLL_LEFT, 4, 9000);
        CHECK(f.size() == 1);
        f = played({wide, nullptr, "short"}, 1, ROCKCAT_LCD_SCROLL_LEFT, 4, 7400);
        CHECK(f.size() == 23 && f[21] == std::make_pair(6250, std::string("short           ")) && f[22] == std::make_pair(7250, f[0].second));
        // in the middle: only what fits, a long one still starts at its start
        f = played({"even", "odd", wide}, 1, ROCKCAT_LCD_SCROLL_OFF, 4, 2500, 1);
        CHECK(f.size() == 3 && f[0].second == "      even      " && f[1].second == "      odd       " && f[2].second == "0123456789abcdef");
        f = played({wide}, 1, ROCKCAT_LCD_SCROLL_LEFT, 4, 1300, 1);
        CHECK(f.size() == 2 && f[0].second == "0123456789abcdef" && f[1].second == "123456789abcdefX");
        f = played({"0123456789abcdef"}, 1, ROCKCAT_LCD_SCROLL_LEFT, 4, 1300, 1);
        CHECK(f.size() == 1 && f[0].second == "0123456789abcdef");
        int way = -1;
        CHECK(rockcat_lcd_get_centered(dev, 0, &way) == ROCKCAT_OK && way == 0 && rockcat_lcd_set_centered(dev, 0, 1) == ROCKCAT_OK &&
              rockcat_lcd_get_centered(dev, 0, &way) == ROCKCAT_OK && way == 1 && rockcat_lcd_get_centered(dev, 1, &way) == ROCKCAT_OK && way == 0 &&
              rockcat_lcd_set_centered(dev, 0, 0) == ROCKCAT_OK && rockcat_lcd_set_centered(dev, 2, 1) == ROCKCAT_ERR_ARGUMENT);
        CHECK(rockcat_lcd_get_scroll(dev, 0, &way) == ROCKCAT_OK && way == ROCKCAT_LCD_SCROLL_LEFT && rockcat_lcd_set_scroll(dev, 1, ROCKCAT_LCD_SCROLL_BOUNCE) == ROCKCAT_OK &&
              rockcat_lcd_get_scroll(dev, 1, &way) == ROCKCAT_OK && way == ROCKCAT_LCD_SCROLL_BOUNCE && rockcat_lcd_set_scroll(dev, 0, 4) == ROCKCAT_ERR_ARGUMENT);
        CHECK(rockcat_lcd_get_speed(dev, &way) == ROCKCAT_OK && way == 3 && rockcat_lcd_set_speed(dev, 5) == ROCKCAT_ERR_ARGUMENT && rockcat_lcd_set_speed(dev, 4) == ROCKCAT_OK);
        std::mutex screen_lock;
        std::vector<lcd_rows> screens;
        char on[ROCKCAT_LCD_ROWS][ROCKCAT_LCD_WIDTH + 1];
        CHECK(rockcat_lcd_shown(dev, on) == ROCKCAT_ERR_BUSY); // nobody runs an engine yet
        lcd_show::listen = [&](const lcd_rows &r) {
            std::lock_guard<std::mutex> g(screen_lock);
            screens.push_back(r);
        };
        auto shows = [&](const char *first, const char *second, int from) {
            for (int i = 0; i < 600; ++i) {
                {
                    std::lock_guard<std::mutex> g(screen_lock);
                    for (size_t k = static_cast<size_t>(from); k < screens.size(); ++k)
                        if (screens[k][0].compare(0, std::strlen(first), first) == 0 && screens[k][1].compare(0, std::strlen(second), second) == 0)
                            return static_cast<int>(k);
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
            return -1;
        };
        setenv("ROCKCAT_SIM", "valo", 1);
        rockcat_engine *engine = nullptr;
        CHECK(rockcat_engine_start("sim:valo", ROCKCAT_ENGINE_AUTO, &engine) == ROCKCAT_OK && engine);
        if (!engine)
            return 1;
        rockcat_engine_status st{};
        for (int i = 0; i < 400 && st.profile != 4; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            rockcat_engine_get_status(engine, &st);
        }
        CHECK(st.profile == 4 && st.last_error == ROCKCAT_OK);
        const strokes ab{{30, true}, {30, false}, {48, true}, {48, false}};
        strokes twice = ab;
        twice.insert(twice.end(), ab.begin(), ab.end());
        // two lines take turns, over and over
        const int one = shows("P5 L1 ", "one ", 0), two = shows("P5 L1 ", "two ", one + 1), again = shows("P5 L1 ", "one ", two + 1);
        CHECK(one == 0 && two == 1 && again == 2);
        press(3, 2); // still on layer 1: shift + 1, like out of the box
        CHECK(expect({{42, true}, {2, true}, {2, false}, {42, false}}));
        size_t before_layer = 0;
        press(2, 2); // layer 2
        const auto pressed = std::chrono::steady_clock::now();
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        {
            std::lock_guard<std::mutex> g(screen_lock);
            before_layer = screens.size();
        }
        press(3, 1);
        CHECK(expect(twice));
        press(3, 37);
        CHECK(expect({{29, true}, {46, true}, {46, false}, {29, false}}));
        press(3, 38);
        CHECK(expect({{183, true}, {183, false}}));
        press(3, 18); // a key with no usage of its own
        CHECK(expect({{113, true}, {113, false}}));
        press(3, 41); // nothing on it
        CHECK(expect({}));
        // one that runs until its pressed again, and once more until the stop key. it never leaves a key down
        for (const auto &end : {std::make_pair(3, 3), std::make_pair(0x0d, 1)}) {
            press(3, 3);
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            press(end.first, end.second);
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
            size_t n = 0;
            {
                std::lock_guard<std::mutex> g(lock);
                n = typed.size();
                CHECK(n > ab.size() && n % 2 == 0 && !typed.back().second);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            std::lock_guard<std::mutex> g(lock);
            CHECK(typed.size() == n);
            typed.clear();
        }
        // a key that switches the profile, the keys count for the new one at once. and back from the pc
        press(3, 39);
        press(3, 1);
        CHECK(expect({{42, true}, {41, true}, {41, false}, {42, false}}));
        CHECK(rockcat_get_active_profile(dev, &active, nullptr) == ROCKCAT_OK && active == 1);
        CHECK(rockcat_set_active_profile(dev, 4) == ROCKCAT_OK);
        for (int i = 0; i < 400 && (st.profile != 4 || i < 1); ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            rockcat_engine_get_status(engine, &st);
            if (i == 0)
                st.profile = 1;
        }
        press(3, 38);
        CHECK(expect({{183, true}, {183, false}}));
        // the profile key on the keyboard
        press(1, 1);
        press(3, 36);
        CHECK(expect({{165, true}, {165, false}}));
        // saved while it runs: counts from the next press on
        CHECK(rockcat_profile_read(dev, 0, &p) == ROCKCAT_OK && rockcat_profile_set_input(p, 0, 36, &f13) == ROCKCAT_OK && rockcat_profile_write(dev, p) == ROCKCAT_OK);
        rockcat_profile_free(p);
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        press(3, 37);
        CHECK(expect({{183, true}, {183, false}}));
        // a key that makes it save: nothing may be sent for 4 seconds, that would break what it saves. then its the new layer
        CHECK(rockcat_lcd_set_line(dev, 1, 2, "") == ROCKCAT_OK);
        press(2, 3);
        const auto last_key = std::chrono::steady_clock::now();
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        {
            std::lock_guard<std::mutex> g(screen_lock);
            if (last_key - pressed < std::chrono::milliseconds(3900))
                CHECK(screens.size() == before_layer);
            before_layer = screens.size();
        }
        for (int i = 0; i < 700; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            std::lock_guard<std::mutex> g(screen_lock);
            if (screens.size() > before_layer)
                break;
        }
        CHECK(std::chrono::steady_clock::now() - last_key > std::chrono::milliseconds(3900));
        CHECK(shows("P1 L3 ", "one ", static_cast<int>(before_layer)) == static_cast<int>(before_layer));
        // both rows scroll at once: they step together, so its never more than 4 texts a second
        CHECK(rockcat_lcd_set_line(dev, 0, 0, wide) == ROCKCAT_OK && rockcat_lcd_set_line(dev, 1, 0, "another one thats too long") == ROCKCAT_OK);
        std::this_thread::sleep_for(std::chrono::milliseconds(1600));
        size_t some = 0;
        {
            std::lock_guard<std::mutex> g(screen_lock);
            some = screens.size();
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1000));
        {
            std::lock_guard<std::mutex> g(screen_lock);
            // (or the one before, the next one may be on its way this very moment)
            const lcd_rows &last = screens.back(), &before = screens[screens.size() - 2];
            CHECK(rockcat_lcd_shown(dev, on) == ROCKCAT_OK && ((last[0] == on[0] && last[1] == on[1]) || (before[0] == on[0] && before[1] == on[1])));
            CHECK(screens.size() - some >= 3 && screens.size() - some <= 5 && screens.back()[0] != screens[some][0] && screens.back()[1] != screens[some][1]);
        }
        // closing: a profile number that never changes again is worse than none
        rockcat_engine_stop(engine);
        CHECK(rockcat_lcd_shown(dev, on) == ROCKCAT_ERR_BUSY);
        CHECK(screens.back()[0] == "     ROCCAT     " && screens.back()[1] == " SET THE RULES  ");
        lcd_show::listen = nullptr;
        typist::listen = nullptr;
        unsetenv("ROCKCAT_SIM");
        rockcat_close(dev);
    }

    // the ones that cant be read: set, then opened again
    for (const char *name : {"elo-usb", "burst-pro-air", "kone-pro-air", "kp7", "torch"}) {
        std::fprintf(stderr, "%s\n", name);
        std::vector<bytes> wire;
        rockcat_device *dev = open_tapped(name, wire);
        CHECK(dev && dev->desc);
        if (!dev || !dev->desc)
            return 1;
        const int leds = dev->desc->caps.led_count;
        // nobody took the light, so giving it back must not touch what the device shows
        CHECK(rockcat_direct_end(dev) == ROCKCAT_OK && wire.empty());
        rockcat_profile *p = nullptr;
        CHECK(rockcat_profile_read(dev, 0, &p) == ROCKCAT_OK && p);
        if (!p)
            return 1;
        CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_EFFECT, ROCKCAT_EFFECT_FULLY_LIT) == ROCKCAT_OK);
        CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_EFFECT, ROCKCAT_EFFECT_FIRE) == ROCKCAT_ERR_UNSUPPORTED);
        CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_EFFECT_SPEED, 4) == ROCKCAT_OK && rockcat_profile_set_led(p, 0, rockcat_color{255, 0x11, 0x22, 0x33}, 1) == ROCKCAT_OK);
        CHECK(rockcat_profile_write(dev, p) == ROCKCAT_OK);
        rockcat_profile_free(p);
        const std::vector<bytes> stored = wire;
        rockcat_close(dev);
        wire.clear();
        dev = open_tapped(name, wire);
        rockcat_color c{};
        int v = 0;
        CHECK(rockcat_profile_read(dev, 0, &p) == ROCKCAT_OK && rockcat_profile_get_led(p, 0, &c, nullptr) == ROCKCAT_OK && c.r == 0x11 && c.g == 0x22 && c.b == 0x33);
        CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_EFFECT_SPEED, &v) == ROCKCAT_OK && v == 4);
        rockcat_profile_free(p);
        CHECK(wire.empty());
        // freshly plugged in and nothing to draw: the one that forgets its colour gets it back, once. the others are left alone
        CHECK(rockcat_direct_end(dev) == ROCKCAT_OK && rockcat_direct_end(dev) == ROCKCAT_OK);
        CHECK(wire == (std::strcmp(name, "torch") == 0 ? stored : std::vector<bytes>{}));
        wire.clear();
        std::vector<rockcat_color> frame(static_cast<size_t>(leds), red);
        CHECK(rockcat_direct_begin(dev) == ROCKCAT_OK && rockcat_direct_frame(dev, frame.data(), leds) == ROCKCAT_OK);
        if (std::strcmp(name, "elo-usb") == 0) {
            CHECK(stored.size() == 6 && wire.size() == 6);
            CHECK(stored.back() == (bytes{0xff, 4, 0, 0, 0x11, 0x22, 0x33, 0, 0, 0, 0, 0, 0, 0, 0, 0}));
            CHECK(wire.back() == (bytes{0xff, 4, 0, 0, 0xff, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}));
        } else if (std::strcmp(name, "burst-pro-air") == 0) {
            CHECK(stored.size() == 2 && stored[0].size() == 30 && stored[1].size() == 30);
            CHECK(bytes(stored[0].begin(), stored[0].begin() + 9) == (bytes{6, 1, 0x4c, 6, 6, 1, 4, 255, 0x0f}));
            CHECK(bytes(wire.back().begin(), wire.back().begin() + 15) == (bytes{6, 1, 0x4c, 6, 0x14, 1, 0xff, 0xff, 0, 0, 2, 0xff, 0xff, 0, 0}));
        } else if (std::strcmp(name, "kone-pro-air") == 0) {
            CHECK(stored.size() == 3 && stored[0] == (bytes{0, 0x90, 0, 4, 0, 0x18, 0x25, 0x51, 0x32}));
            // the pretend one answers 0 1 2 3 ..: bytes 10 to 28 come back and then byte 41
            CHECK(stored.size() == 3 && stored[1].size() == 25 && stored[1][2] == 0x50 && stored[1][5] == 10 && stored[1][23] == 28 && stored[1][24] == 41);
            CHECK(stored.size() == 3 && stored[2] == (bytes{0, 0x10, 0x50, 0x0b, 1, 1, 100, 100, 100, 4, 0x11, 0x22, 0x33, 0, 0x48, 0xff}));
            CHECK(wire == (std::vector<bytes>{{0, 0x10, 0x10, 0x0b, 0, 9, 100, 100, 100, 11, 0xff, 0, 0, 0xff, 0, 0}}));
        } else if (std::strcmp(name, "torch") == 0) {
            // green 0x22 is 17 in 7 bits and loses its lowest one, that would start an eeprom access
            CHECK(stored == (std::vector<bytes>{{0, 0x80, 0x80, 0, 0}, {0, 0x80, 0x02, 0x08, 0x19}, {0, 0, 0, 0, 0}}));
            CHECK(wire == (std::vector<bytes>{{0, 0x80, 0x80, 0, 0}, {0, 0x80, 0x5f, 0xc0, 0}, {0, 0, 0, 0, 0}}));
            // the pretend one refuses a set top bit in the last byte, so every green and blue has to get past it
            const rockcat_color picky[] = {{255, 0xff, 0xff, 0xff}, {255, 0, 0x02, 0xff}, {255, 0, 0x03, 0x80}, {200, 0x55, 0xab, 0xcd}};
            for (const rockcat_color &pick : picky)
                CHECK(rockcat_direct_frame(dev, &pick, 1) == ROCKCAT_OK);
            // it lets go after every frame, or the mute button is dead
            CHECK(wire.size() == 11 && wire[3] == (bytes{0, 0x80, 0x5f, 0xff, 0x7f}));
            for (size_t i = 2; i < wire.size(); i += 2)
                CHECK(wire[i] == (bytes{0, 0, 0, 0, 0}));
        } else {
            // the last frame has to go out again and again, or the keypad takes its lights back
            CHECK(stored.empty());
            std::this_thread::sleep_for(std::chrono::milliseconds(400));
            CHECK(rockcat_direct_end(dev) == ROCKCAT_OK);
            const size_t sent = wire.size();
            CHECK(wire[0] == (bytes{0x0e, 0, 1, 0, 0}) && sent >= 7 && sent % 2 == 1);
            for (size_t i = 1; i < sent; ++i)
                CHECK(wire[i].size() == 64 && wire[i][0] == 0xef && wire[i][1] == (i + 1) % 2);
            CHECK(wire[1][2] == 0xff && wire[1][3] == 0 && wire[2][2 + 36] == 0 && wire[2][2 + 34] == 0xff);
            std::this_thread::sleep_for(std::chrono::milliseconds(150));
            CHECK(wire.size() == sent);
        }
        CHECK(rockcat_direct_end(dev) == ROCKCAT_OK);
        if (!stored.empty())
            CHECK(wire.back() == stored.back());
        rockcat_close(dev);
    }
    return failures ? 1 : 0;
}

// the Kain 120: a real one read out (firmware 1.15), the button slots both ways, and the events it sent while its buttons
// got pressed one by one (docs/protocol/kain.md)
static int kain_checks(const char *file)
{
    int failures = 0;
    rockcat_device_info info;
    std::unique_ptr<transport> rep = transport_replay(file, &info);
    if (!rep)
        return fail("cant read the recording");
    rockcat_device *dev = device_from_transport(std::move(rep), info);
    rockcat_profile *real[5] = {};
    for (int i = 0; i < 5; ++i)
        CHECK(rockcat_profile_read(dev, i, &real[i]) == ROCKCAT_OK && real[i]);
    CHECK(rockcat_replay_verdict(dev, 1) == ROCKCAT_OK);
    rockcat_close(dev);
    int x = 0, y = 0, v = -1;
    rockcat_assignment a{};
    rockcat_color c{};
    if (real[0]) {
        // the profile somebody had changed: 1500 5400 2650 2650 3700, blue lights, fully lit
        CHECK(rockcat_profile_get_dpi(real[0], 1, &x, &y, nullptr) == ROCKCAT_OK && x == 5400 && y == 5400);
        CHECK(rockcat_profile_get_int(real[0], ROCKCAT_SET_EFFECT, &v) == ROCKCAT_OK && v == ROCKCAT_EFFECT_FULLY_LIT);
        CHECK(rockcat_profile_get_led(real[0], 1, &c, nullptr) == ROCKCAT_OK && c.a == 255 && c.r == 0x00 && c.g == 0x0b && c.b == 0xff);
    }
    if (real[1]) {
        // factory: 400 800 1200 1600 3200, 800 picked, 1000 Hz, roccat blue, colour wave
        CHECK(rockcat_profile_get_dpi(real[1], 4, &x, &y, nullptr) == ROCKCAT_OK && x == 3200);
        CHECK(rockcat_profile_get_int(real[1], ROCKCAT_SET_DPI_ACTIVE, &v) == ROCKCAT_OK && v == 1);
        CHECK(rockcat_profile_get_int(real[1], ROCKCAT_SET_POLLING_HZ, &v) == ROCKCAT_OK && v == 1000);
        CHECK(rockcat_profile_get_int(real[1], ROCKCAT_SET_EFFECT, &v) == ROCKCAT_OK && v == ROCKCAT_EFFECT_COLORWAVE);
        CHECK(rockcat_profile_get_led(real[1], 0, &c, nullptr) == ROCKCAT_OK && c.r == 0x00 && c.g == 0x48 && c.b == 0xff);
        CHECK(rockcat_profile_get_input(real[1], 0, 5, &a) == ROCKCAT_OK && a.type == ROCKCAT_BT_BROWSER_FORWARD);
        CHECK(rockcat_profile_get_input(real[1], 0, 7, &a) == ROCKCAT_OK && a.type == ROCKCAT_BT_DPI_CYCLE);
        CHECK(rockcat_profile_get_input(real[1], 1, 0, &a) == ROCKCAT_OK && a.type == ROCKCAT_BT_UNUSED);
        // a shortcut goes in as [00 key hid-modifiers 06], the media keys only tell the pc and get refused
        const rockcat_assignment copy{ROCKCAT_BT_SHORTCUT, ROCKCAT_MOD_CTRL | ROCKCAT_MOD_SHIFT, 0x06};
        CHECK(rockcat_profile_set_input(real[1], 0, 5, &copy) == ROCKCAT_OK);
        CHECK(rockcat_profile_get_input(real[1], 0, 5, &a) == ROCKCAT_OK && a.type == ROCKCAT_BT_SHORTCUT &&
              a.param1 == (ROCKCAT_MOD_CTRL | ROCKCAT_MOD_SHIFT) && a.param2 == 0x06);
        const rockcat_assignment play{ROCKCAT_BT_PLAY_PAUSE, 0, 0};
        CHECK(rockcat_profile_set_input(real[1], 0, 5, &play) != ROCKCAT_OK);
        const rockcat_assignment shift{ROCKCAT_BT_EASYSHIFT, 0, 0};
        CHECK(rockcat_profile_set_input(real[1], 0, 6, &shift) == ROCKCAT_OK);
        // the blob is a little header and then settings and buttons, so the buttons are the last 0x45 bytes
        std::vector<uint8_t> raw(512);
        const int n = rockcat_profile_export(real[1], raw.data(), raw.size());
        CHECK(n > 0x3f + 0x45 && n <= static_cast<int>(raw.size()));
        if (n > 0x3f + 0x45 && n <= static_cast<int>(raw.size())) {
            const uint8_t *b = raw.data() + n - 0x45;
            CHECK(b[3 + 4 * 5] == 0x00 && b[4 + 4 * 5] == 0x06 && b[5 + 4 * 5] == 0x03 && b[6 + 4 * 5] == 0x06);
            CHECK(b[5 + 4 * 6] == 0x01 && b[6 + 4 * 6] == 0x0a);
        }
    }
    for (rockcat_profile *p : real)
        rockcat_profile_free(p);

    const device_desc *desc = device_find(ROCKCAT_VID, 0x2d5c);
    CHECK(desc && desc->event_interface == 2);
    if (desc) {
        struct seen {
            std::vector<uint8_t> in;
            rockcat_event_type type;
            int value, pressed;
        };
        const seen events[] = {
            {{0x03, 0x00, 0xb0, 0x03, 0x00, 0x00, 0x00, 0x00}, ROCKCAT_EVENT_CHANGED, 3, 0},
            {{0x03, 0x00, 0x20, 0x04, 0x00, 0x00, 0x00, 0x00}, ROCKCAT_EVENT_CHANGED, 4, 0},
            {{0x03, 0x00, 0xee, 0x00, 0xc7, 0x00, 0x00, 0x00}, ROCKCAT_EVENT_EASYSHIFT, 0, 1},
            {{0x03, 0x00, 0xee, 0x00, 0xe7, 0x00, 0x00, 0x00}, ROCKCAT_EVENT_EASYSHIFT, 0, 0},
            {{0x03, 0x00, 0xf0, 0x04, 0x06, 0x01, 0x00, 0x00}, ROCKCAT_EVENT_HOST_ACTION, 0x04, 1},
            {{0x03, 0x00, 0xf1, 0x02, 0x06, 0x00, 0x00, 0x00}, ROCKCAT_EVENT_HOST_ACTION, 0x102, 0},
        };
        for (const seen &e : events) {
            rockcat_event ev{};
            CHECK(desc->family->decode_event(e.in.data(), static_cast<int>(e.in.size()), &ev) && ev.type == e.type &&
                  ev.value == e.value && ev.pressed == e.pressed);
        }
    }
    // the Kain 100 counts its dpi through a table, 200 to 8500 in steps of 100
    const device_desc *hundred = device_find(ROCKCAT_VID, 0x2d00);
    CHECK(hundred && hundred->caps.dpi_min == 200 && hundred->caps.dpi_max == 8500 && hundred->caps.input_count == 8);
    return failures ? 1 : 0;
}

// the Kone XP Air: everything in pieces of 25 bytes through one report, then its dock. a real one read out, then writes against the pretend one
static int kone_xp_air_checks(const char *mouse, const char *dock, const char *cable, const char *bluetooth)
{
    int failures = 0;
    own_config_dir();
    using bytes = std::vector<uint8_t>;
    rockcat_device_info info;
    int x = 0, v = -1, on = 0;
    rockcat_assignment a{};
    rockcat_color c{};
    // the same mouse three times. on bluetooth it has the id of the cable and no usb interface
    for (const char *file : {mouse, cable, bluetooth}) {
        std::unique_ptr<transport> rep = transport_replay(file, &info);
        if (!rep)
            return fail("cant read the recording of the mouse");
        CHECK(info.product_id == (file == mouse ? 0x2cb6 : 0x2cb2) && (info.interface_number < 0) == (file == bluetooth));
        rockcat_device *dev = device_from_transport(std::move(rep), info);
        rockcat_profile *real[5] = {};
        for (int i = 0; i < 5; ++i)
            CHECK(rockcat_profile_read(dev, i, &real[i]) == ROCKCAT_OK && real[i]);
        CHECK(rockcat_replay_verdict(dev, 1) == ROCKCAT_OK);
        rockcat_close(dev);
        if (rockcat_profile *p = real[1]) {
            CHECK(rockcat_profile_get_dpi(p, 4, &x, nullptr, &on) == ROCKCAT_OK && x == 3200 && on);
            CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_POLLING_HZ, &v) == ROCKCAT_OK && v == 1000);
            CHECK(rockcat_profile_get_led(p, 0, &c, nullptr) == ROCKCAT_OK && c.a == 255);
            // the order Swarm numbers the buttons in, not the one of the mouse
            const uint8_t want[15] = {ROCKCAT_BT_CLICK, ROCKCAT_BT_MENU, ROCKCAT_BT_UNIVERSAL_SCROLL, ROCKCAT_BT_TILT_LEFT, ROCKCAT_BT_TILT_RIGHT,
                                      ROCKCAT_BT_SCROLL_UP, ROCKCAT_BT_SCROLL_DOWN, ROCKCAT_BT_DPI_UP, ROCKCAT_BT_DPI_DOWN, ROCKCAT_BT_BROWSER_FORWARD,
                                      ROCKCAT_BT_BROWSER_BACKWARD, ROCKCAT_BT_SHORTCUT, ROCKCAT_BT_SHORTCUT, ROCKCAT_BT_EASYSHIFT, ROCKCAT_BT_PROFILE_CYCLE};
            for (int i = 0; i < 15; ++i)
                CHECK(rockcat_profile_get_input(p, 0, i, &a) == ROCKCAT_OK && a.type == want[i]);
            // nobody had changed anything on that one: what counts as factory here is what it had
            for (int layer = 0; layer < 2; ++layer)
                for (int i = 0; i < 15; ++i) {
                    rockcat_assignment f{};
                    CHECK(rockcat_profile_get_input(p, layer, i, &a) == ROCKCAT_OK && p->factory_input(layer, i, &f) == ROCKCAT_OK && a.type == f.type &&
                          a.param1 == f.param1 && a.param2 == f.param2);
                }
        }
        for (rockcat_profile *p : real)
            rockcat_profile_free(p);
    }
    {
        std::unique_ptr<transport> rep = transport_replay(dock, &info);
        if (!rep)
            return fail("cant read the recording of the dock");
        rockcat_device *dev = device_from_transport(std::move(rep), info);
        rockcat_profile *p = nullptr;
        CHECK(rockcat_profile_read(dev, 0, &p) == ROCKCAT_OK && p);
        if (p) {
            CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_EFFECT, &v) == ROCKCAT_OK && v == ROCKCAT_EFFECT_AIMO);
            CHECK(rockcat_profile_get_led(p, 1, &c, nullptr) == ROCKCAT_OK && c.r == 0xff && c.g == 0x7d && c.b == 0);
        }
        CHECK(rockcat_replay_verdict(dev, 1) == ROCKCAT_OK);
        rockcat_profile_free(p);
        rockcat_close(dev);
    }

    // the pretend mouse. only what is a write (op 6) with its data, by command
    std::vector<bytes> wire;
    auto told = [&](uint8_t cmd) {
        std::vector<bytes> out;
        for (const bytes &w : wire)
            if (w.size() == 30 && w[0] == 6 && w[1] == 1 && w[2] == cmd && w[3] == 6)
                out.emplace_back(w.begin() + 5, w.begin() + 5 + w[4]);
        return out;
    };
    rockcat_device *dev = open_tapped("kone-xp-air", wire);
    CHECK(dev && dev->desc);
    if (!dev || !dev->desc)
        return 1;
    char fw[16] = "";
    int percent = 0, charging = -1;
    uint8_t active = 9, count = 0;
    CHECK(rockcat_get_firmware_version(dev, fw, sizeof fw) == ROCKCAT_OK && std::strcmp(fw, "0.030") == 0);
    CHECK(rockcat_get_battery(dev, &percent, &charging) == ROCKCAT_OK && percent == 80 && charging == 0);
    // 49 with anything but the 08 in front is another command, 01 resets the whole mouse
    wire.clear();
    CHECK(rockcat_get_energy_saving(dev, &on) == ROCKCAT_OK && on == 1 && rockcat_set_energy_saving(dev, 0) == ROCKCAT_OK);
    CHECK(rockcat_get_energy_saving(dev, &on) == ROCKCAT_OK && on == 0 && told(0x49) == (std::vector<bytes>{{8, 0}}));
    CHECK(rockcat_set_energy_saving(dev, 1) == ROCKCAT_OK && rockcat_get_energy_saving(dev, &on) == ROCKCAT_OK && on == 1);
    // the debounce: only left and right change, the rest of the record stays. a wrong one never gets that far
    wire.clear();
    CHECK(rockcat_device_get_int(dev, ROCKCAT_DEVICE_CLICK_DEBOUNCE, &v) == ROCKCAT_OK && v == 10);
    CHECK(rockcat_device_set_int(dev, ROCKCAT_DEVICE_CLICK_DEBOUNCE, 11) == ROCKCAT_ERR_ARGUMENT && told(0x43).empty());
    CHECK(rockcat_device_set_int(dev, ROCKCAT_DEVICE_CLICK_DEBOUNCE, 4) == ROCKCAT_OK);
    CHECK(told(0x43) == (std::vector<bytes>{{0x11, 0x0d, 0, 4, 4, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 0x62, 0}}));
    CHECK(rockcat_device_get_int(dev, ROCKCAT_DEVICE_CLICK_DEBOUNCE, &v) == ROCKCAT_OK && v == 4);
    // the battery lights go out as three, changing one keeps the other two
    wire.clear();
    CHECK(rockcat_device_get_int(dev, ROCKCAT_DEVICE_BATTERY_WARNING, &v) == ROCKCAT_OK && v == 10);
    CHECK(rockcat_device_set_int(dev, ROCKCAT_DEVICE_BATTERY_WARNING, 20) == ROCKCAT_OK && rockcat_device_set_int(dev, ROCKCAT_DEVICE_CHARGE_LIGHT, 0) == ROCKCAT_OK);
    CHECK(rockcat_device_set_int(dev, ROCKCAT_DEVICE_BATTERY_WARNING, 25) == ROCKCAT_ERR_ARGUMENT && rockcat_device_set_int(dev, ROCKCAT_DEVICE_BATTERY_WARNING, 0) == ROCKCAT_OK);
    CHECK(told(0x49) == (std::vector<bytes>{{9, 0xff, 0xff, 20}, {9, 0xff, 0, 20}, {9, 0, 0, 20}}));
    CHECK(rockcat_device_get_int(dev, ROCKCAT_DEVICE_BATTERY_WARNING, &v) == ROCKCAT_OK && v == 0);
    CHECK(rockcat_device_get_int(dev, ROCKCAT_DEVICE_SETTING_COUNT, &v) == ROCKCAT_ERR_UNSUPPORTED);
    // the sensor has two of the four distances, and a calibration instead of one
    rockcat_tdcu cal{};
    int level = -1, done = 0;
    wire.clear();
    CHECK(rockcat_lift_off_levels(dev) == 6u && rockcat_set_lift_off(dev, ROCKCAT_LIFT_OFF_NORMAL) == ROCKCAT_ERR_ARGUMENT && told(0x4f).empty());
    CHECK(rockcat_get_lift_off(dev, &level) == ROCKCAT_OK && level == ROCKCAT_LIFT_OFF_EXTRA_LOW);
    CHECK(rockcat_set_lift_off(dev, ROCKCAT_LIFT_OFF_LOW) == ROCKCAT_OK && rockcat_get_lift_off(dev, &level) == ROCKCAT_OK && level == ROCKCAT_LIFT_OFF_LOW);
    CHECK(rockcat_calibration_start(dev) == ROCKCAT_OK && rockcat_calibration_poll(dev, &done) == ROCKCAT_OK && done == 1);
    CHECK(rockcat_calibration_finish(dev, 0) == ROCKCAT_OK && rockcat_get_lift_off(dev, &level) == ROCKCAT_OK && level == ROCKCAT_LIFT_OFF_LOW);
    CHECK(rockcat_calibration_start(dev) == ROCKCAT_OK && rockcat_calibration_poll(dev, &done) == ROCKCAT_OK && done == 1);
    CHECK(rockcat_calibration_finish(dev, 1) == ROCKCAT_OK && rockcat_read_tdcu(dev, &cal) == ROCKCAT_OK && cal.mode == 2 && cal.value == 0x4321);
    CHECK(rockcat_get_lift_off(dev, &level) == ROCKCAT_OK && level == ROCKCAT_LIFT_OFF_CALIBRATED);
    CHECK(rockcat_calibration_off(dev) == ROCKCAT_OK && rockcat_read_tdcu(dev, &cal) == ROCKCAT_OK && cal.mode == 0);
    CHECK(told(0x4f) == (std::vector<bytes>{{1, 0}, {2, 0xff}, {2, 0}, {2, 0xff}, {2, 1}, {0, 0}}));
    // the signal and pairing are between rockcat and the dongle, thats a 0 where the mouse has its 1
    wire.clear();
    CHECK(rockcat_get_signal(dev, &percent) == ROCKCAT_OK && percent == 97 && rockcat_pair(dev) == ROCKCAT_OK);
    int pairs = 0;
    for (const bytes &w : wire) {
        CHECK(w.size() == 30 && w[0] == 6 && w[1] == 0);
        pairs += w[2] == 1;
    }
    CHECK(pairs == 1 && wire.back() == (bytes{6, 0, 1, 6, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}));
    CHECK(rockcat_set_active_profile(dev, 3) == ROCKCAT_OK && rockcat_get_active_profile(dev, &active, &count) == ROCKCAT_OK && active == 3 && count == 5);
    CHECK(rockcat_set_active_profile(dev, 5) == ROCKCAT_ERR_ARGUMENT);
    rockcat_profile *p = nullptr;
    CHECK(rockcat_profile_read(dev, 2, &p) == ROCKCAT_OK && p);
    if (!p)
        return 1;
    wire.clear();
    CHECK(rockcat_profile_write(dev, p) == ROCKCAT_OK && wire.empty()); // nothing changed, nothing sent
    CHECK(rockcat_profile_set_dpi(p, 0, 19000, 19000, 0) == ROCKCAT_OK && rockcat_profile_set_dpi(p, 0, 19050, 19050, 1) == ROCKCAT_ERR_ARGUMENT);
    CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_EFFECT, ROCKCAT_EFFECT_FIRE) == ROCKCAT_ERR_UNSUPPORTED);
    CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_IDLE_MINUTES, &v) == ROCKCAT_OK && v == 5 && rockcat_profile_set_int(p, ROCKCAT_SET_IDLE_MINUTES, 0) == ROCKCAT_ERR_ARGUMENT);
    CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_IDLE_MINUTES, 20) == ROCKCAT_OK);
    CHECK(rockcat_profile_set_led(p, 0, rockcat_color{200, 1, 2, 3}, 1) == ROCKCAT_OK && rockcat_profile_set_led(p, 5, c, 1) == ROCKCAT_ERR_ARGUMENT);
    CHECK(rockcat_profile_write(dev, p) == ROCKCAT_OK);
    std::vector<bytes> out = told(0x46);
    CHECK(told(0x47).empty() && out.size() == 8);
    if (out.size() == 8) {
        bytes whole;
        for (size_t i = 0; i < out.size(); i += 2) {
            CHECK((out[i] == bytes{static_cast<uint8_t>(i / 2), 2}));
            whole.insert(whole.end(), out[i + 1].begin(), out[i + 1].end());
        }
        CHECK(whole.size() == 0x4e && checksum_ok(whole.data(), whole.size()));
        // plain dpi, x and y the same, level 0 off. the wheel is the second of the seven lights
        CHECK(whole.size() == 0x4e && get16(&whole[7]) == 19000 && get16(&whole[17]) == 19000 && whole[5] == 0x1e && whole[0x21] == 20);
        CHECK(whole.size() == 0x4e && (bytes(whole.begin() + 0x29, whole.begin() + 0x2e) == bytes{2, 200, 1, 2, 3}));
    }
    // a shortcut has a 1 in front like Swarm does it, tilt left sits in slot 11, and a media key only goes back where it came from
    wire.clear();
    const rockcat_assignment copy{ROCKCAT_BT_SHORTCUT, ROCKCAT_MOD_CTRL, 0x06}, play{ROCKCAT_BT_PLAY_PAUSE, 0, 0};
    CHECK(rockcat_profile_set_input(p, 0, 3, &copy) == ROCKCAT_OK && rockcat_profile_set_input(p, 0, 4, &play) == ROCKCAT_ERR_UNSUPPORTED);
    CHECK(rockcat_profile_set_input(p, 1, 2, &copy) == ROCKCAT_OK && rockcat_profile_set_input(p, 1, 2, &play) == ROCKCAT_OK);
    CHECK(rockcat_profile_write(dev, p) == ROCKCAT_OK);
    out = told(0x47);
    CHECK(told(0x46).empty() && out.size() == 10);
    if (out.size() == 10) {
        bytes whole;
        for (size_t i = 1; i < out.size(); i += 2)
            whole.insert(whole.end(), out[i].begin(), out[i].end());
        CHECK(whole.size() == 0x7d && (bytes(whole.begin() + 3 + 44, whole.begin() + 3 + 48) == bytes{1, 0x06, 0x01, 0x06}));
        CHECK(whole.size() == 0x7d && (bytes(whole.begin() + 3 + 68, whole.begin() + 3 + 72) == bytes{0, 0, 0x04, 0x03}));
    }
    rockcat_profile_free(p);
    CHECK(rockcat_profile_read(dev, 2, &p) == ROCKCAT_OK && rockcat_profile_get_dpi(p, 0, &x, nullptr, &on) == ROCKCAT_OK && x == 19000 && !on);
    rockcat_profile_free(p);
    // macros: the waits that need a pause pair and the ones that just fit, all three modes
    rockcat_macro m{}, back{};
    std::strcpy(m.set_name, "set");
    std::strcpy(m.name, "waits");
    m.loop = 3;
    for (int wait : {0, 1, 127, 130, 300, 2600, 40}) {
        m.keys[m.count++] = rockcat_keystroke{4, ROCKCAT_KEY_PRESS, static_cast<uint16_t>(wait)};
        m.keys[m.count++] = rockcat_keystroke{4, ROCKCAT_KEY_RELEASE, 20};
    }
    m.keys[m.count - 1].delay_ms = 0;
    CHECK(rockcat_profile_read(dev, 1, &p) == ROCKCAT_OK && p);
    const rockcat_assignment as_macro{ROCKCAT_BT_MACRO, 0, 0};
    auto bind = [&](int layer, int input) {
        const int was = rockcat_profile_set_input(p, layer, input, &as_macro);
        return was == ROCKCAT_OK ? rockcat_profile_set_macro(p, layer, input, &m) : was;
    };
    CHECK(bind(0, 7) == ROCKCAT_OK);
    m.mode = ROCKCAT_MACRO_WHILE_PRESSED;
    CHECK(bind(1, 0) == ROCKCAT_OK);
    // the wheel cant have one
    CHECK(bind(0, 5) == ROCKCAT_ERR_UNSUPPORTED && rockcat_profile_set_macro(p, 1, 6, &m) == ROCKCAT_ERR_UNSUPPORTED);
    wire.clear();
    CHECK(rockcat_profile_write(dev, p) == ROCKCAT_OK);
    // the button first: a macro for a button that isnt one gets dropped by the mouse
    size_t last_button = 0, first_macro = wire.size();
    for (size_t i = 0; i < wire.size(); ++i) {
        if (wire[i][2] == 0x47 && wire[i][3] == 6)
            last_button = i;
        if (wire[i][2] == 0x48 && i < first_macro)
            first_macro = i;
    }
    CHECK(last_button > 0 && last_button < first_macro && first_macro < wire.size());
    CHECK(rockcat_profile_get_macro(dev, p, 0, 7, &back) == ROCKCAT_OK && back.mode == ROCKCAT_MACRO_ON_PRESS && back.loop == 3 && back.count == m.count);
    CHECK(std::strcmp(back.name, "waits") == 0 && std::strcmp(back.set_name, "set") == 0);
    for (int i = 0; i < m.count; ++i) {
        // a wait of nothing is one of 1 ms for the mouse, and a pause goes in steps of 20
        const int want = m.keys[i].delay_ms, got = back.keys[i].delay_ms;
        CHECK(back.keys[i].key == 4 && back.keys[i].action == m.keys[i].action && (got == want || (want == 0 && got <= 1)));
    }
    CHECK(rockcat_profile_get_macro(dev, p, 1, 0, &back) == ROCKCAT_OK && back.mode == ROCKCAT_MACRO_WHILE_PRESSED);
    rockcat_profile_free(p);
    // 0.030 puts profile 5 behind the end of its flash and the last two of profile 4 on top of its own settings. not one byte may go out
    for (const auto &where : {std::array<int, 3>{4, 0, 0}, std::array<int, 3>{3, 1, 13}, std::array<int, 3>{3, 1, 14}}) {
        CHECK(rockcat_profile_read(dev, where[0], &p) == ROCKCAT_OK && bind(where[1], where[2]) == ROCKCAT_OK);
        wire.clear();
        CHECK(rockcat_profile_write(dev, p) == ROCKCAT_ERR_FIRMWARE && told(0x46).empty() && told(0x47).empty() && told(0x48).empty());
        CHECK(rockcat_profile_get_macro(dev, p, where[1], where[2], &back) == ROCKCAT_ERR_FIRMWARE);
        rockcat_profile_free(p);
    }
    // full is full: every wait over 127 takes the room of two
    m.count = ROCKCAT_MACRO_KEYSTROKES;
    for (rockcat_keystroke &k : m.keys)
        k = rockcat_keystroke{4, ROCKCAT_KEY_PRESS, 500};
    CHECK(rockcat_profile_read(dev, 0, &p) == ROCKCAT_OK && (bind(0, 7) != ROCKCAT_OK || rockcat_profile_write(dev, p) != ROCKCAT_OK));
    rockcat_profile_free(p);
    wire.clear();
    std::vector<rockcat_color> five(5, rockcat_color{255, 0, 0, 0});
    five[0] = rockcat_color{128, 0xff, 0, 0};
    five[4] = rockcat_color{255, 7, 8, 9};
    CHECK(rockcat_direct_begin(dev) == ROCKCAT_OK && rockcat_direct_frame(dev, five.data(), 5) == ROCKCAT_OK && rockcat_direct_end(dev) == ROCKCAT_OK);
    CHECK(told(0x4e) == (std::vector<bytes>{{1, 1, 1, 0xff}, {0, 0, 0, 0xff}}));
    CHECK(told(0x4d) == (std::vector<bytes>{{128, 0, 0, 128, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 7, 8, 9, 128, 0, 0}}));
    rockcat_event ev{};
    const uint8_t dpi[30] = {8, 0, 0xb0, 3}, profile[30] = {8, 0, 1, 2}, other[30] = {8, 0, 0x53, 0xd9};
    CHECK(dev->desc->family->decode_event(dpi, 30, &ev) && ev.type == ROCKCAT_EVENT_CHANGED && ev.value == 3);
    CHECK(dev->desc->family->decode_event(profile, 30, &ev) && ev.type == ROCKCAT_EVENT_CHANGED && ev.value == 3);
    CHECK(!dev->desc->family->decode_event(other, 30, &ev));
    rockcat_close(dev);

    // a dongle whose mouse is somewhere else: nothing it asks the mouse ever gets an answer, the dongle itself still talks
    struct lonely final : transport {
        uint8_t in[30] = {};
        bool shut = false; // 0c until somebody did the 04 and 05 thing, like a dongle that was just plugged in
        int lost; // how many questions the dongle says it couldnt deliver, -1 = it says nothing at all
        explicit lonely(int n) : lost(n) {}
        int get_feature(uint8_t *buf, size_t len) override
        {
            std::memcpy(buf, in, std::min(len, sizeof in));
            return static_cast<int>(len);
        }
        int set_feature(const uint8_t *buf, size_t) override
        {
            if (!buf[1] && shut) {
                const uint8_t here[30] = {6, 0, 0, 8, 9, 0, 0, 0, 0, 0, 0, 0, 0, 1};
                std::memcpy(in, here, sizeof in);
                lost = buf[3] == 5 ? 0 : lost;
                return ROCKCAT_OK;
            }
            if (buf[1] && lost >= 0) {
                const uint8_t no[30] = {6, 1, buf[2], 0x0c}, here[30] = {6, 1, buf[2], 8, 2, 4, 5};
                std::memcpy(in, lost ? no : here, sizeof in);
                lost -= lost > 0;
                return ROCKCAT_OK;
            }
            const uint8_t yes[30] = {6, 0, 0, 8}, wait[30] = {6};
            std::memcpy(in, buf[1] ? wait : yes, sizeof in);
            return ROCKCAT_OK;
        }
        int read(uint8_t *, size_t, int) override { return 0; }
        void sleep_ms(int) override {}
    };
    transport_sim("kone-xp-air", &info);
    dev = device_from_transport(std::unique_ptr<transport>(new lonely(-1)), info);
    CHECK(rockcat_get_active_profile(dev, &active, &count) == ROCKCAT_ERR_ASLEEP && rockcat_get_signal(dev, &percent) == ROCKCAT_ERR_ASLEEP);
    rockcat_close(dev);
    // 0c is "couldnt deliver that" and not a no: asleep if it stays that way, and fine if the mouse wakes up meanwhile
    dev = device_from_transport(std::unique_ptr<transport>(new lonely(1000)), info);
    CHECK(rockcat_get_active_profile(dev, &active, &count) == ROCKCAT_ERR_ASLEEP);
    rockcat_close(dev);
    lonely *fresh = new lonely(1000);
    fresh->shut = true;
    dev = device_from_transport(std::unique_ptr<transport>(fresh), info);
    CHECK(rockcat_get_active_profile(dev, &active, &count) == ROCKCAT_OK && active == 4 && count == 5);
    rockcat_close(dev);
    dev = device_from_transport(std::unique_ptr<transport>(new lonely(3)), info);
    CHECK(rockcat_get_active_profile(dev, &active, &count) == ROCKCAT_OK && active == 4 && count == 5);
    rockcat_close(dev);

    // the dock: effect and speed for all four at once, its odd factory speed stays until somebody picks one
    wire.clear();
    dev = open_tapped("kone-xp-air-dock", wire);
    CHECK(dev && dev->desc && rockcat_get_firmware_version(dev, fw, sizeof fw) == ROCKCAT_OK && std::strcmp(fw, "1.09") == 0);
    if (!dev)
        return 1;
    CHECK(rockcat_get_battery(dev, &percent, &charging) == ROCKCAT_ERR_UNSUPPORTED);
    CHECK(rockcat_profile_read(dev, 0, &p) == ROCKCAT_OK && rockcat_profile_get_int(p, ROCKCAT_SET_EFFECT_SPEED, &v) == ROCKCAT_OK && v == 9);
    CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_EFFECT_SPEED, 9) == ROCKCAT_OK && rockcat_profile_set_int(p, ROCKCAT_SET_EFFECT, ROCKCAT_EFFECT_BREATHING) == ROCKCAT_OK);
    CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_BRIGHTNESS, 50) == ROCKCAT_OK && rockcat_profile_set_led(p, 3, rockcat_color{255, 1, 2, 3}, 1) == ROCKCAT_OK);
    wire.clear();
    CHECK(rockcat_profile_write(dev, p) == ROCKCAT_OK);
    CHECK(sent_as(wire, 2) == (std::vector<bytes>{{2, 0, 3, 0x12, 0xfa, 0, 0xff, 0, 0, 50, 3, 0x12, 0xfa, 0, 0xff, 0x7d, 0, 50, 3, 0x12, 0xfa, 0, 0xff, 0xff, 0, 50,
                                                   3, 0x12, 0xfa, 0, 1, 2, 3, 50, 0, 0, 0, 0, 0}}));
    rockcat_profile_free(p);
    wire.clear();
    const std::vector<rockcat_color> four(4, rockcat_color{255, 1, 2, 3});
    CHECK(rockcat_direct_begin(dev) == ROCKCAT_OK && rockcat_direct_frame(dev, four.data(), 4) == ROCKCAT_OK && rockcat_direct_end(dev) == ROCKCAT_OK);
    // it only shows frames with AIMO stored, and gets its own effect back afterwards
    auto effects = [&] {
        bytes e;
        for (const bytes &b : sent_as(wire, 2))
            e.push_back(b[2]);
        return e;
    };
    CHECK(sent_as(wire, 1) == (std::vector<bytes>{{1, 0xff, 0, 0, 0}, {1, 0xff, 0, 0, 0}}));
    CHECK((effects() == bytes{9, 3}));
    CHECK(sent_as(wire, 3) == (std::vector<bytes>{{3, 1, 2, 3, 0xff, 1, 2, 3, 0xff, 1, 2, 3, 0xff, 1, 2, 3, 0xff}}));
    // after replugging it its empty. an effect picked then has to be one you can see
    const uint8_t nothing[39] = {2};
    CHECK(config_set(0x2cb8, 0, "dock_light", ""));
    CHECK(dev->io->set_feature(nothing, sizeof nothing) == ROCKCAT_OK && rockcat_profile_read(dev, 0, &p) == ROCKCAT_OK);
    CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_BRIGHTNESS, &v) == ROCKCAT_OK && v == 255);
    CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_EFFECT, ROCKCAT_EFFECT_FULLY_LIT) == ROCKCAT_OK);
    wire.clear();
    CHECK(rockcat_profile_write(dev, p) == ROCKCAT_OK);
    CHECK(sent_as(wire, 1) == (std::vector<bytes>{{1, 0xff, 0, 0, 0}})); // its own lights need somebody to say hello first
    CHECK(sent_as(wire, 2) == (std::vector<bytes>{{2, 0, 1, 30, 0xfa, 0, 0xff, 0, 0, 0xff, 1, 30, 0xfa, 0, 0xff, 0x7d, 0, 0xff, 1, 30, 0xfa, 0, 0xff, 0xff, 0, 0xff,
                                                   1, 30, 0xfa, 0, 0x7d, 0xff, 0, 0xff, 0, 0, 0, 0, 0}}));
    rockcat_profile_free(p);
    // black on purpose stays black
    CHECK(rockcat_profile_read(dev, 0, &p) == ROCKCAT_OK && rockcat_profile_set_led(p, 1, rockcat_color{255, 0, 0, 0}, 1) == ROCKCAT_OK);
    CHECK(rockcat_profile_write(dev, p) == ROCKCAT_OK);
    rockcat_profile_free(p);
    CHECK(rockcat_profile_read(dev, 0, &p) == ROCKCAT_OK && rockcat_profile_get_led(p, 1, &c, &on) == ROCKCAT_OK && !c.r && !c.g && !c.b);
    rockcat_profile_free(p);
    // and once more without power: this time there is something to give back, black light included
    CHECK(dev->io->set_feature(nothing, sizeof nothing) == ROCKCAT_OK);
    wire.clear();
    CHECK(rockcat_profile_read(dev, 0, &p) == ROCKCAT_OK && rockcat_profile_get_int(p, ROCKCAT_SET_EFFECT, &v) == ROCKCAT_OK && v == ROCKCAT_EFFECT_FULLY_LIT);
    CHECK(rockcat_profile_get_led(p, 1, &c, &on) == ROCKCAT_OK && !c.r && !c.g && !c.b);
    CHECK(sent_as(wire, 2).size() == 1 && sent_as(wire, 1) == (std::vector<bytes>{{1, 0xff, 0, 0, 0}}));
    // the byte is a delay: 11 is 5 and 1 is 55. blinking is up to the pc
    CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_EFFECT, ROCKCAT_EFFECT_BLINKING) == ROCKCAT_ERR_UNSUPPORTED);
    CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_EFFECT_SPEED, 11) == ROCKCAT_OK && rockcat_profile_set_int(p, ROCKCAT_SET_EFFECT, ROCKCAT_EFFECT_COLORWAVE) == ROCKCAT_OK);
    CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_EFFECT_SPEED, &v) == ROCKCAT_OK && v == 11);
    // saving something while the engine draws doesnt take the lights away from it
    CHECK(rockcat_direct_begin(dev) == ROCKCAT_OK);
    wire.clear();
    CHECK(rockcat_profile_write(dev, p) == ROCKCAT_OK);
    CHECK((effects() == bytes{9}) && sent_as(wire, 2).size() == 1 && sent_as(wire, 2)[0][3] == 5);
    rockcat_profile_free(p);
    CHECK(rockcat_profile_read(dev, 0, &p) == ROCKCAT_OK && rockcat_profile_get_int(p, ROCKCAT_SET_EFFECT, &v) == ROCKCAT_OK && v == ROCKCAT_EFFECT_COLORWAVE);
    CHECK(rockcat_profile_set_int(p, ROCKCAT_SET_EFFECT, ROCKCAT_EFFECT_BREATHING) == ROCKCAT_OK && rockcat_profile_set_int(p, ROCKCAT_SET_EFFECT_SPEED, 1) == ROCKCAT_OK);
    CHECK(rockcat_profile_write(dev, p) == ROCKCAT_OK);
    wire.clear();
    CHECK(rockcat_direct_end(dev) == ROCKCAT_OK && (effects() == bytes{3}) && sent_as(wire, 2)[0][3] == 55);
    rockcat_profile_free(p);
    // one that still has blinking from Swarm in it: the dock does nothing with that, so its fully lit. speed 6 there is 30 + 40
    uint8_t blinks[39] = {2, 0};
    for (int i = 0; i < 4; ++i) {
        const uint8_t l[8] = {2, 70, 0xfa, 0, 1, 2, 3, 0xff};
        std::memcpy(blinks + 2 + 8 * i, l, sizeof l);
    }
    CHECK(dev->io->set_feature(blinks, sizeof blinks) == ROCKCAT_OK && rockcat_profile_read(dev, 0, &p) == ROCKCAT_OK);
    CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_EFFECT, &v) == ROCKCAT_OK && v == ROCKCAT_EFFECT_FULLY_LIT);
    CHECK(rockcat_profile_get_int(p, ROCKCAT_SET_EFFECT_SPEED, &v) == ROCKCAT_OK && v == 6);
    rockcat_profile_free(p);
    // 1 left back, 2 left front, 3 right front, 4 right back
    const led_geo *at = dev->desc->leds;
    CHECK(at && at[0].side < 0 && at[1].side < 0 && at[2].side > 0 && at[3].side > 0 && at[0].depth < at[1].depth && at[3].depth < at[2].depth);
    rockcat_close(dev);
    // the cable and the dongle are the same mouse and share what is kept on the pc
    CHECK(config_set(0x2cb6, 1, "engine_effect", "12") && config_get(0x2cb2, 1, "engine_effect") == "12");
    return failures ? 1 : 0;
}

int main(int argc, char **argv)
{
    own_config config;
    std::string mode = argc > 1 ? argv[1] : "";
    if (mode == "profile")
        return profile_checks();
    if (mode == "effects")
        return effects_checks(config.dir);
    if (mode == "effects-look")
        return effects_look(argc > 2 ? std::atoi(argv[2]) : ROCKCAT_EFFECT_WATER, argc > 3 ? std::atoi(argv[3]) != 0 : true);
    if (mode == "render")
        return render_check(argc > 2 ? argv[2] : nullptr);
    if (mode == "events")
        return event_checks() + ryos_event_checks() ? 1 : 0;
    if (mode == "keyboard")
        return keyboard_checks();
    if (mode == "kova")
        return argc > 2 ? kova_checks(argv[2]) : fail("kova needs the recording");
    if (mode == "kb-engine")
        return keyboard_engine_checks();
    if (mode == "ryos-mk-pro")
        return argc > 2 ? ryos_mk_pro_checks(argv[2]) : fail("ryos-mk-pro needs the recording");
    if (mode == "sova")
        return argc > 2 ? sova_checks(argv[2]) : fail("sova needs the recording");
    if (mode == "isku-plus")
        return isku_plus_checks();
    if (mode == "vulcan")
        return vulcan_checks();
    if (mode == "vulcan-pro")
        return vulcan_pro_checks();
    if (mode == "light")
        return light_checks();
    if (mode == "suora")
        return suora_checks();
    if (mode == "suora-fx")
        return argc > 2 ? suora_fx_checks(argv[2]) : fail("suora-fx needs the recording");
    if (mode == "horde-aimo")
        return argc > 2 ? horde_aimo_checks(argv[2]) : fail("horde-aimo needs the recording");
    if (mode == "skeltr")
        return argc > 2 ? skeltr_checks(argv[2]) : fail("skeltr needs the recording");
    if (mode == "isku")
        return isku_checks();
    if (mode == "kain")
        return argc > 2 ? kain_checks(argv[2]) : fail("kain needs the recording");
    if (mode == "kone-xp-air")
        return argc > 5 ? kone_xp_air_checks(argv[2], argv[3], argv[4], argv[5]) : fail("kone-xp-air needs the recordings of the mouse, the dock and the mouse on the cable and on bluetooth");
    if (mode == "kone-og")
        return kone_og_checks();
    if (mode == "kone-og-real")
        return argc > 2 ? kone_og_real_checks(argv[2]) : fail("kone-og-real needs the recording");
    if (mode == "classic")
        return classic_checks();
    if (mode == "real-mice")
        return argc > 3 ? real_mouse_checks(argv[2], argv[3]) : fail("real-mice needs the Kone and the Tyon recording");
    if (mode == "kone-emp")
        return argc > 2 ? emp_checks(argv[2]) : fail("kone-emp needs the recording");
    if (mode == "lua")
        return lua_checks();
    if (mode == "ryos-mk")
        return ryos_mk_checks();
    if (mode == "ryos")
        return argc > 2 ? ryos_checks(argv[2]) : fail("ryos needs the recording");
    if (argc != 3)
        return fail("usage: rockcat-test-replay check|parse|diverge|regen FILE, or rockcat-test-replay profile");
    std::string file = argv[2];

    if (mode == "regen") {
        std::remove(file.c_str());
        rockcat_device *dev = device_from_transport(transport_record(std::unique_ptr<transport>(new kone_sim), file, sim_info()), sim_info());
        session_old(dev);
        rockcat_close(dev);
        std::printf("wrote %s\n", file.c_str());
        return 0;
    }

    rockcat_device_info info;
    std::unique_ptr<transport> rep = transport_replay(file, &info);
    if (!rep)
        return fail("cant read the recording");
    // enough for the recordings of devices the library cant talk to yet, they only have to stay readable
    if (mode == "parse")
        return info.vendor_id == ROCKCAT_VID ? 0 : fail("recording has no sane device line");
    if (info.product_id != ROCKCAT_PID_KONE_AIMO_REMASTERED)
        return fail("thats a recording of some other device");
    rockcat_device *replayed = device_from_transport(std::move(rep), info);

    if (mode == "diverge") {
        // the recording starts with a firmware version read, a profile switch is not what it expects
        int r = rockcat_set_active_profile(replayed, 3);
        int v = rockcat_replay_verdict(replayed, 0);
        rockcat_close(replayed);
        return r != ROCKCAT_OK && v != ROCKCAT_OK ? 0 : fail("the replay let wrong traffic through");
    }
    if (mode != "check")
        return fail("usage: rockcat-test-replay check|parse|diverge|regen FILE, or rockcat-test-replay profile");

    struct {
        const char *name;
        std::string (*run)(rockcat_device *);
    } sessions[] = {{"old api", session_old}, {"profile api", session_new}};
    for (auto &s : sessions) {
        rockcat_device *sim = device_from_transport(std::unique_ptr<transport>(new kone_sim), sim_info());
        std::string want = s.run(sim);
        rockcat_close(sim);
        if (!replayed)
            replayed = device_from_transport(transport_replay(file, &info), info);
        std::string got = s.run(replayed);
        int verdict = rockcat_replay_verdict(replayed, 1);
        rockcat_close(replayed);
        replayed = nullptr;

        std::fprintf(stderr, "%s:\n", s.name);
        if (want.find("=-") != std::string::npos)
            return fail("the session against the simulated mouse had errors, fix that first");
        if (verdict != ROCKCAT_OK)
            return fail("traffic no longer matches the recording");
        if (want != got)
            return fail("same traffic but different results, the decoding changed");
    }
    return 0;
}
