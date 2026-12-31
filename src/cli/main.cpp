// rockcat-cli - command line front end for librockcat.

#include "rockcat/rockcat.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <csignal>
#include <thread>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include <unistd.h>

namespace {

const char *g_prog = "rockcat-cli";

void usage(FILE *f)
{
    std::fprintf(f,
        "Usage: %s [--device WHICH] <command> [options]\n"
        "\n"
        "WHICH is the number 'list' prints, a product id like 2e2c, a serial or a hidraw path.\n"
        "Without it you get the first supported device.\n"
        "\n"
        "Commands:\n"
        "  list                         what is plugged in, and how much we trust our support for it\n"
        "  udev-rules                   print the udev rule file for every supported device\n"
        "  info                         device, firmware and active profile\n"
        "  profile [N]                  show or switch the active profile (1-5)\n"
        "  show [-p N]                  show settings of a profile (default: active)\n"
        "  set [-p N] KEY=VALUE...      change settings, keys:\n"
        "        dpiN=DPI | dpiN=XxY    DPI level N, how many levels and which range depends on the device\n"
        "        dpi-active=N           selected DPI level (1-5)\n"
        "        dpi-enabled=1,2,3      enabled DPI levels\n"
        "        polling=125|250|500|1000\n"
        "        angle-snapping=on|off  debounce=MS\n"
        "        color-flow=on|off  left-handed=on|off   (Kova)\n"
        "        color-flow=off|on|up|down|left|right  led=keys|top-left|bottom-left|top-right|bottom-right:#RRGGBB   (Skeltr)\n"
        "        led=strip-1..strip-6:#RRGGBB   from left to right (Horde AIMO)\n"
        "        light-movement=none|clockwise|counterclockwise|vertical|horizontal  random-colors=on|off   (the first Kone)\n"
        "        sensitivity=N | sensitivity=XxY   -5 to 5 on top of the dpi (Tyon, Kone EMP)\n"
        "        effect=NAME|NUM        off, fully-lit, blinking, breathing, heartbeat, color-cycle,\n"
        "                               snake, breathing-2, heartbeat-2, aimo, colorwave\n"
        "        render=engine|mouse    who draws the effect; heartbeat, *-2 and aimo are always\n"
        "                               engine-rendered. Engine rendering is needed for a custom\n"
        "                               Easy-Shift colour (the mouse's own one is fixed #059cfa)\n"
        "        theme=1-10             AIMO colour theme\n"
        "        speed=N  brightness=0-255\n"
        "        led=all|wheel|left|right|N[,N..]:#RRGGBB[@ALPHA]\n"
        "        led-enable=all|none|MASK\n"
        "     keyboards:\n"
        "        effect=off|fully-lit|blinking|breathing|heartbeat|fade   speed=1-3   brightness=0-255\n"
        "        effect=wave|ripple|heatmap|equalizer|fire|drip|laser|ferrofluid|water|rain|crt|gif|lua|spotlight|strobe|banner\n"
        "                                     drawn by the pc (the effects engine): needs the gui open or\n"
        "                                     'rockcat-cli --device 2fda engine'. their settings are in the gui\n"
        "     Kova: effect=smooth-flow        the colours wander without steps, drawn by the pc the same way\n"
        "        led=all|KEY[,KEY..]:#RRGGBB   colour per key, e.g. led=w,a,s,d:#ff0000 led=esc:#000000\n"
        "        effect=fully-lit|breathing|wave|fade|snake|ripple|rain|color-cycle|snail|radar|scanning   speed=1-10\n"
        "        effect-color=red|green|yellow|blue|cyan|magenta|white|all  effect-direction=up|down|left|right   (Suora FX)\n"
        "        idle-minutes=N  idle-style=dim|starlit-sky|fall-asleep  idle-brightness=0-255\n"
        "        macro-feedback=on|off\n"
        "  buttons [-p N]               show button assignment (on a keyboard: what every key does)\n"
        "  bind [-p N] BUTTON TYPE [ARGS]  e.g. bind 9 shortcut ctrl+c\n"
        "                               BUTTON: 1-12 or shift+1..12, TYPE: name or number\n"
        "  bind [-p N] KEY WHAT         keyboards: bind m1 profile-up / bind esc a / bind shift+a ctrl+c\n"
        "                               KEY by name (esc, f1, m1, num_7), shift+KEY is its Easy-Shift side,\n"
        "                               fn+KEY what F1 to Pause do with Fn held (bind fn+f1 mute)\n"
        "                               Valo: the macro keys, layer2+m3 is M3 on layer 2 (1 when its left out). they need\n"
        "                               the gui open or 'rockcat-cli --device 3201 engine', the pc does the typing\n"
        "  reset-buttons [-p N]         restore the factory button layout\n"
        "  types                        list button function names (with --device on a keyboard: its key functions)\n"
        "  macro [-p N] -b BUTTON                 show the macro stored for a button\n"
        "  macro [-p N] -b BUTTON --text TEXT [--delay MS] [--name NAME] [--mode once|hold|toggle] [--loop N]\n"
        "                               store TEXT as a macro and bind it to BUTTON\n"
        "                               once: plays N times, hold: while the button is down, toggle: until you press again\n"
        "                               (a Valo never says when a key is let go, so no hold there)\n"
        "  direct off|#RRGGBB|C1,..,C11 host-controlled LED colours (\"off\" restores effect)\n"
        "  direct demo [SECONDS]        a rainbow across all leds, says how many frames a second got through\n"
        "  direct only LED:#RRGGBB...   light just these leds (numbers, or key names on a keyboard), the rest goes dark\n"
        "  dump [-p N]                  hex dump of the raw settings and button reports\n"
        "  shift-light [-p N] [on|off] [#RRGGBB[@ALPHA]] [solid|pulse]\n"
        "                               lighting while Easy-Shift[+] is held (needs the engine)\n"
        "  energy-saving [on|off]       the switch from Swarm, for the whole mouse and not per profile (Kone XP Air)\n"
        "  click-debounce [0-10]        ms, for the left and right button. too low and one click becomes two (Kone XP Air)\n"
        "  battery-warning [off|10|20|30]\n"
        "                               blink red below that many percent (Kone XP Air)\n"
        "  charge-light [on|off]        the lights show how full it is while it charges (Kone XP Air)\n"
        "  signal                       how well the dongle hears the mouse (Kone XP Air)\n"
        "  pair                         pair the dongle with a mouse (Kone XP Air)\n"
        "  board [NAME VALUE]           what the whole keyboard goes by, not a profile (Valo): key-light, logo-light, lcd-light and\n"
        "                               lcd-contrast 0-5, dim-after and off-after in minutes, esc-swap on|off,\n"
        "                               locked-keys none|left-win,right-win,menu,caps-lock,tab\n"
        "  lcd                          what is on the LCD (Valo). needs the kernel driver in driver/valo-lcd, and the gui or 'engine' running\n"
        "  lcd ROW[.LINE] TEXT          row 1 or 2, up to 3 lines each that take turns: lcd 1 {time}, lcd 1.2 \"CPU {cpu}\". \"\" takes it off\n"
        "                               {time} {date} {cpu} {ram} {profile} {layer} get filled in, {%%H:%%M:%%S} is anything 'date' knows\n"
        "  lcd ROW every SECONDS        how long every line of a row stays\n"
        "  lcd ROW scroll HOW           what a line does that is too long: left, right, bounce or off (cut off)\n"
        "  lcd ROW center on|off        puts what fits in the middle of the row\n"
        "  lcd speed N                  how fast, 1 to 4 characters per second for both rows\n"
        "  tuning [NAME N]              how often the pc talks to the device: fps, profile-check, signal-check, frame-gap\n"
        "  bluetooth [pair|stop]        is a phone connected to the keyboard, start or stop pairing (Skeltr)\n"
        "  calibrate                    TDCU sensor calibration for your mousepad\n"
        "  calibrate off                forget it, back to the factory tracking (Nyth, Tyon, Kone XP Air, the first Kone)\n"
        "  tdcu                         show the stored sensor calibration\n"
        "  lift-off [off|extra-low|low|normal]\n"
        "                               show or set how high the mouse can be lifted before it stops tracking (Nyth, Tyon, Kone XP Air)\n"
        "  paddle                       calibrate the analog thumb paddle (Tyon)\n"
        "  fx [-p N] EFFECT             list the settings of an effect the pc draws (EFFECT by number, see 'show')\n"
        "  fx [-p N] EFFECT KEY VALUE   change one, it counts at once. a file (gif, lua) goes in as its path\n"
        "  fx [-p N] EFFECT reset       all settings of that effect back to how they come\n"
        "  engine [--mode auto|aimo|heartbeat]\n"
        "                               run the lighting engine (AIMO, Heartbeat, Breathing/Heartbeat 2.0)\n"
        "                               in the foreground until Ctrl+C. on a Valo it plays the macro keys instead\n"
        "  backup FILE                  save settings + buttons of all 5 profiles\n"
        "  restore [-p N] FILE          write a backup back to the device, with -p only that profile\n"
        "\n"
        "For devices that arent supported yet, and for finding out how they talk:\n"
        "  raw list                     every ROCCAT hidraw node with the report ids it declares\n"
        "  raw get ID LEN               read feature report ID (hex), LEN bytes (needs --device)\n"
        "  raw set BYTES...             send a feature report (hex bytes), then wait for the ready status\n"
        "  raw send BYTES...            same but without asking the device how it feels about it\n"
        "  raw wait                     poll the status report (04) until the device stops being busy\n"
        "  raw read [MS]                print input reports for MS milliseconds (default 1000)\n"
        "  capture FILE COMMAND...      run COMMAND and append everything that went over the wire to FILE\n"
        "\n"
        "ROCKCAT_REPLAY=FILE makes every command talk to a recording instead of hardware.\n"
        "\n"
        "Profiles, DPI levels and buttons are numbered from 1.\n",
        g_prog);
}

[[noreturn]] void die(const char *what, int err)
{
    std::fprintf(stderr, "%s: %s: %s\n", g_prog, what, rockcat_strerror(err));
    std::exit(1);
}

[[noreturn]] void fail(const char *fmt, const char *arg = "")
{
    std::fprintf(stderr, "%s: ", g_prog);
    std::fprintf(stderr, fmt, arg);
    std::fputc('\n', stderr);
    std::exit(2);
}

void check(int r, const char *what)
{
    if (r != ROCKCAT_OK)
        die(what, r);
}

long parse_long(const std::string &s, const char *what)
{
    char *end = nullptr;
    long v = std::strtol(s.c_str(), &end, 0);
    if (s.empty() || *end)
        fail("invalid number for %s", what);
    return v;
}

bool parse_bool(const std::string &s)
{
    if (s == "on" || s == "1" || s == "true" || s == "yes")
        return true;
    if (s == "off" || s == "0" || s == "false" || s == "no")
        return false;
    fail("expected on/off, got '%s'", s.c_str());
}

bool parse_color(const std::string &s, rockcat_color *c)
{
    std::string hex = s, alpha;
    auto at = s.find('@');
    if (at != std::string::npos) {
        hex = s.substr(0, at);
        alpha = s.substr(at + 1);
    }
    if (!hex.empty() && hex[0] == '#')
        hex.erase(0, 1);
    if (hex.size() != 6)
        return false;
    for (char ch : hex)
        if (!std::isxdigit(static_cast<unsigned char>(ch)))
            return false;
    unsigned long v = std::strtoul(hex.c_str(), nullptr, 16);
    c->r = (v >> 16) & 0xff;
    c->g = (v >> 8) & 0xff;
    c->b = v & 0xff;
    c->a = alpha.empty() ? 255 : static_cast<uint8_t>(parse_long(alpha, "alpha") & 0xff);
    return true;
}

bool is_keyboard(const rockcat_caps *caps)
{
    return caps && caps->kind == ROCKCAT_KIND_KEYBOARD;
}

bool same_text(const std::string &a, const char *b)
{
    if (!b || a.size() != std::strlen(b))
        return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i])))
            return false;
    return true;
}

// a key by the name the key table has for it ("esc", "f1", "m1", "num_7"). -1 = no such key
int key_by_name(const rockcat_caps *caps, const std::string &name, int limit)
{
    for (int i = 0; i < limit; ++i)
        if (same_text(name, rockcat_input_label(caps, i)))
            return i;
    return -1;
}

// the keyboard counts modifiers its own way (bit 0 ctrl, 1 shift, 2 alt, 3 win), rockcat_parse_shortcut speaks mouse
uint8_t keyboard_mods(uint8_t m)
{
    return static_cast<uint8_t>((m & ROCKCAT_MOD_CTRL ? 1 : 0) | (m & ROCKCAT_MOD_SHIFT ? 2 : 0) | (m & ROCKCAT_MOD_ALT ? 4 : 0) | (m & ROCKCAT_MOD_WIN ? 8 : 0));
}

uint8_t mouse_mods(uint8_t k)
{
    return static_cast<uint8_t>((k & 1 ? ROCKCAT_MOD_CTRL : 0) | (k & 2 ? ROCKCAT_MOD_SHIFT : 0) | (k & 4 ? ROCKCAT_MOD_ALT : 0) | (k & 8 ? ROCKCAT_MOD_WIN : 0));
}

std::vector<int> led_selection(const std::string &s, const rockcat_caps *caps)
{
    int led_count = caps->led_count;
    if (s == "all") {
        std::vector<int> v;
        for (int i = 0; i < led_count; ++i)
            v.push_back(i);
        return v;
    }
    // these three only mean something on the Kone AIMO with its two led strips
    if (led_count == 11) {
        if (s == "wheel")
            return {0};
        if (s == "left")
            return {1, 2, 3, 4, 9};
        if (s == "right")
            return {5, 6, 7, 8, 10};
    }
    std::vector<int> v;
    size_t pos = 0;
    while (pos <= s.size()) {
        size_t comma = s.find(',', pos);
        std::string part = s.substr(pos, comma == std::string::npos ? std::string::npos : comma - pos);
        // on a keyboard a led is a key, and nobody knows that Esc is number 2
        // (unless it has a few big lights, those have names of their own: top-left)
        const bool zones = rockcat_keyboard_light_outline(caps, 0, nullptr, 0) >= 0;
        int key = is_keyboard(caps) && !zones ? key_by_name(caps, part, led_count) : -1;
        if (zones || caps->kind == ROCKCAT_KIND_PAD) {
            std::string name = part;
            std::replace(name.begin(), name.end(), '-', ' ');
            for (int i = 0; i < led_count; ++i)
                if (same_text(name, rockcat_led_label(caps, i)))
                    key = i;
        }
        if (key >= 0) {
            v.push_back(key);
        } else {
            long n = parse_long(part, is_keyboard(caps) ? "key" : "LED index");
            if (n < 1 || n > led_count)
                fail("%s", ("LED index must be 1-" + std::to_string(led_count)).c_str());
            v.push_back(static_cast<int>(n - 1));
        }
        if (comma == std::string::npos)
            break;
        pos = comma + 1;
    }
    return v;
}

// rockcat_light_movement, the way the cli spells it
const char *const MOVEMENTS[5] = {"none", "clockwise", "counterclockwise", "vertical", "horizontal"};

void print_color(const rockcat_color &c)
{
    std::printf("#%02x%02x%02x@%d", c.r, c.g, c.b, c.a);
}


void print_profile(rockcat_device *dev, const rockcat_profile *p)
{
    const rockcat_caps *caps = rockcat_get_caps(dev);
    std::printf("Profile %d\n", rockcat_profile_index(p) + 1);
    int v = 0;
    if (caps->features & ROCKCAT_HAS_DPI) {
        int active = 0;
        rockcat_profile_get_int(p, ROCKCAT_SET_DPI_ACTIVE, &active);
        std::printf("  DPI levels:\n");
        for (int i = 0; i < caps->dpi_levels; ++i) {
            int x = 0, y = 0, en = 0;
            rockcat_profile_get_dpi(p, i, &x, &y, &en);
            std::printf("    %c %d: ", i == active ? '*' : ' ', i + 1);
            if (x == y)
                std::printf("%5d", x);
            else
                std::printf("%5dx%d", x, y);
            std::printf("%s\n", en ? "" : "  (disabled)");
        }
    }
    // whatever the device doesnt have simply doesnt get a line
    if (rockcat_profile_get_int(p, ROCKCAT_SET_POLLING_HZ, &v) == ROCKCAT_OK)
        std::printf("  Polling rate:    %d Hz\n", v);
    if (rockcat_profile_get_int(p, ROCKCAT_SET_ANGLE_SNAPPING, &v) == ROCKCAT_OK)
        std::printf("  Angle snapping:  %s\n", v ? "on" : "off");
    if (rockcat_profile_get_int(p, ROCKCAT_SET_DEBOUNCE_MS, &v) == ROCKCAT_OK)
        std::printf("  Debounce time:   %d ms\n", v);
    int eff = 0, by_engine = 0;
    if (rockcat_profile_get_effect(p, &eff, &by_engine) == ROCKCAT_OK) {
        const char *ename = rockcat_effect_name(static_cast<uint8_t>(eff));
        // who draws it only is a question on devices where the pc can take over the leds, and where there is an engine for it
        if (caps->carrier_effect == ROCKCAT_EFFECT_AIMO)
            std::printf("  Lighting effect: %s (%d), %s\n", ename ? ename : "unknown", eff,
                        by_engine ? "rendered by the rockcat engine (custom Easy-Shift colour possible)"
                                  : "rendered by the mouse (Easy-Shift shows the built-in light blue)");
        else
            std::printf("  Lighting effect: %s (%d)%s\n", ename ? ename : "unknown", eff,
                        by_engine ? ", drawn by the pc (needs the gui or 'rockcat-cli engine' running)" : "");
    }
    if (rockcat_profile_get_int(p, ROCKCAT_SET_COLOR_FLOW, &v) == ROCKCAT_OK)
    {
        const char *const ways[] = {"off", "on", "up", "down", "left", "right"};
        std::printf("  Colour flow:     %s\n", v >= 0 && v < 6 ? ways[v] : "on");
    }
    if (rockcat_profile_get_int(p, ROCKCAT_SET_LEFT_HANDED, &v) == ROCKCAT_OK)
        std::printf("  Left handed:     %s\n", v ? "yes" : "no");
    int sy = 0;
    if (rockcat_profile_get_int(p, ROCKCAT_SET_SENSITIVITY_X, &v) == ROCKCAT_OK &&
        rockcat_profile_get_int(p, ROCKCAT_SET_SENSITIVITY_Y, &sy) == ROCKCAT_OK) {
        if (v == sy)
            std::printf("  Sensitivity:     %+d\n", v);
        else
            std::printf("  Sensitivity:     x %+d, y %+d\n", v, sy);
    }
    if (rockcat_profile_get_int(p, ROCKCAT_SET_COLOR_THEME, &v) == ROCKCAT_OK)
        std::printf("  AIMO theme:      %d\n", v + 1);
    if (rockcat_profile_get_int(p, ROCKCAT_SET_EFFECT_SPEED, &v) == ROCKCAT_OK)
        std::printf("  Effect speed:    %d\n", v);
    if (rockcat_profile_get_int(p, ROCKCAT_SET_EFFECT_COLOR, &v) == ROCKCAT_OK)
        std::printf("  Effect colour:   %s\n", rockcat_effect_color(v, nullptr));
    if (rockcat_profile_get_int(p, ROCKCAT_SET_EFFECT_DIRECTION, &v) == ROCKCAT_OK) {
        const char *const ways[] = {"up", "down", "left", "right"};
        std::printf("  Direction:       %s\n", v >= ROCKCAT_FLOW_UP && v <= ROCKCAT_FLOW_RIGHT ? ways[v - ROCKCAT_FLOW_UP] : "?");
    }
    if (rockcat_profile_get_int(p, ROCKCAT_SET_LIGHT_MOVEMENT, &v) == ROCKCAT_OK)
        std::printf("  Light movement:  %s\n", v >= 0 && v < 5 ? MOVEMENTS[v] : "?");
    if (rockcat_profile_get_int(p, ROCKCAT_SET_RANDOM_COLORS, &v) == ROCKCAT_OK)
        std::printf("  Random colours:  %s\n", v ? "on" : "off");
    if (rockcat_profile_get_int(p, ROCKCAT_SET_BRIGHTNESS, &v) == ROCKCAT_OK)
        std::printf("  Brightness:      %d\n", v);
    if (rockcat_profile_get_int(p, ROCKCAT_SET_IDLE_MINUTES, &v) == ROCKCAT_OK) {
        int style = 0, dim = 0;
        rockcat_profile_get_int(p, ROCKCAT_SET_IDLE_STYLE, &style);
        // (the Sova just goes to sleep, it has no idle brightness to dim to)
        const bool dims = rockcat_profile_get_int(p, ROCKCAT_SET_IDLE_BRIGHTNESS, &dim) == ROCKCAT_OK;
        if (v == 0)
            std::printf("  When idle:       lights stay as they are\n");
        else if (!dims)
            std::printf("  When idle:       lights go to sleep after %d min\n", v);
        else
            std::printf("  When idle:       after %d min %s\n", v,
                        style == ROCKCAT_IDLE_STARLIT_SKY ? "starlit sky" : style == ROCKCAT_IDLE_FALL_ASLEEP ? "fall asleep"
                                                                                                           : ("dim to " + std::to_string(dim)).c_str());
    }
    if (rockcat_profile_get_int(p, ROCKCAT_SET_MACRO_FEEDBACK, &v) == ROCKCAT_OK)
        std::printf("  Macro feedback:  %s\n", v ? "on" : "off");
    // a board without a single led has nothing to say here
    if (caps->led_count == 0)
        return;
    if (is_keyboard(caps)) {
        // 120 lines of the same red help nobody: one line per colour with the keys that have it
        std::vector<std::pair<std::string, std::vector<int>>> groups;
        for (int i = 0; i < caps->led_count; ++i) {
            rockcat_color c{};
            int en = 0;
            rockcat_profile_get_led(p, i, &c, &en);
            char text[16];
            std::snprintf(text, sizeof text, "#%02x%02x%02x", c.r, c.g, c.b);
            std::string what = en ? text : "off";
            // slots of the key matrix that have no key under them dont count
            if (std::strcmp(rockcat_led_label(caps, i), "?") == 0)
                continue;
            auto g = groups.begin();
            while (g != groups.end() && g->first != what)
                ++g;
            if (g == groups.end())
                g = groups.insert(groups.end(), {what, {}});
            g->second.push_back(i);
        }
        const bool zones = rockcat_keyboard_light_outline(caps, 0, nullptr, 0) >= 0;
        std::printf(zones ? "  Light colours:\n" : "  Key colours:\n");
        for (const auto &g : groups) {
            std::printf("    %-8s %3zu %s", g.first.c_str(), g.second.size(), zones ? "lights" : "keys");
            if (groups.size() > 1) {
                std::printf(": ");
                for (int i : g.second)
                    std::printf(zones && i != g.second.front() ? ", %s" : " %s", rockcat_led_label(caps, i));
            }
            std::printf("\n");
        }
        return;
    }
    unsigned mask = 0;
    for (int i = 0; i < caps->led_count; ++i) {
        int en = 0;
        rockcat_profile_get_led(p, i, nullptr, &en);
        mask |= static_cast<unsigned>(en) << i;
    }
    std::printf("  LEDs (enable mask 0x%03x):\n", mask);
    for (int i = 0; i < caps->led_count; ++i) {
        rockcat_color c{};
        rockcat_profile_get_led(p, i, &c, nullptr);
        std::printf("    %2d %-12s ", i + 1, rockcat_led_label(caps, i));
        print_color(c);
        std::printf("%s\n", mask & (1u << i) ? "" : "  (off)");
    }
}

// a button on a layer. layer 1 is Easy-Shift[+], written "shift+N" on the command line
// on a keyboard its a key, by name ("esc", "shift+a"). the name gets looked up once we know which device it is
struct slot {
    int layer = 0, input = 0;
    std::string name;
    bool by_number = false; // written as layerN+
};

std::string slot_key(slot sl)
{
    return (sl.layer ? "shift+" : "") + std::to_string(sl.input + 1);
}

// layers that get switched and not held, and their keys only do something while rockcat runs (Valo)
bool switched_layers(const rockcat_caps *caps) { return caps->features & ROCKCAT_HAS_HOST_KEYS; }

std::string slot_name(rockcat_device *dev, slot sl)
{
    const rockcat_caps *caps = rockcat_get_caps(dev);
    if (switched_layers(caps))
        return "layer" + std::to_string(sl.layer + 1) + "+" + rockcat_input_label(caps, sl.input);
    return (sl.layer ? "Easy-Shift + " : "") + std::string(rockcat_input_label(rockcat_get_caps(dev), sl.input));
}

// true for the keys whose second function is reached with Fn
bool place_is_fn(const rockcat_caps *caps, const rockcat_profile *p, int input)
{
    rockcat_assignment a{};
    return caps->layer_count > 2 && rockcat_profile_get_input(p, 2, input, &a) == ROCKCAT_OK;
}

// what a key of a keyboard is set to, in the words 'bind' takes back
std::string key_assignment(const rockcat_caps *caps, const rockcat_assignment &a)
{
    std::string text = rockcat_assignment_name(caps, a.type);
    if (a.type == ROCKCAT_KF_SHORTCUT) {
        char sc[64];
        rockcat_format_shortcut(mouse_mods(a.param1), a.param2, sc, sizeof sc);
        return text + " " + sc;
    }
    if (a.param1 || a.param2) {
        char raw[32];
        std::snprintf(raw, sizeof raw, " [0x%02x, 0x%02x]", a.param1, a.param2);
        text += raw;
    }
    return text;
}

void print_keys(const rockcat_caps *caps, const rockcat_profile *p)
{
    if (switched_layers(caps)) {
        std::printf("Profile %d macro keys, on layer 1 to %d\n", rockcat_profile_index(p) + 1, caps->layer_count);
        for (int input = 0; input < caps->input_count; ++input) {
            std::printf("  %-10s", rockcat_input_label(caps, input));
            for (int layer = 0; layer < caps->layer_count; ++layer) {
                rockcat_assignment a{};
                rockcat_profile_get_input(p, layer, input, &a);
                std::printf(" %-*s", layer + 1 < caps->layer_count ? 20 : 0, key_assignment(caps, a).c_str());
            }
            std::printf("\n");
        }
        return;
    }
    if (caps->layer_count > 1)
        std::printf("Profile %d keys (second column: with Easy-Shift[+] held, or with Fn where it says so)\n", rockcat_profile_index(p) + 1);
    else
        std::printf("Profile %d keys (%s)\n", rockcat_profile_index(p) + 1, rockcat_layer_label(caps, 0));
    for (int input = 0; input < caps->input_count; ++input) {
        rockcat_assignment a{}, b{};
        // the Isku's Easy-Shift zone (1 to 5, Q to T, A to G, Z to B) can only be set with Easy-Shift held
        const bool normal = rockcat_profile_get_input(p, 0, input, &a) == ROCKCAT_OK;
        if (!normal && rockcat_profile_get_input(p, 1, input, &b) != ROCKCAT_OK)
            continue; // no key in that slot
        std::string first = normal ? key_assignment(caps, a) : "(fixed)", second;
        if (rockcat_profile_get_input(p, 1, input, &b) == ROCKCAT_OK)
            second = key_assignment(caps, b);
        else if (caps->layer_count > 2 && rockcat_profile_get_input(p, 2, input, &b) == ROCKCAT_OK)
            second = "fn: " + key_assignment(caps, b);
        std::printf("  %-10s %-24s %s\n", rockcat_input_label(caps, input), first.c_str(), second.c_str());
    }
}

// true for a mouse that brings its own list of what a button can be (the Lua) instead of the shared Swarm one
bool own_types(const rockcat_caps *caps)
{
    for (int t = 0; t < 256; ++t) {
        const char *shared = rockcat_button_type_name(static_cast<uint8_t>(t));
        if (std::strcmp(rockcat_assignment_name(caps, static_cast<uint8_t>(t)), shared ? shared : "?") != 0)
            return true;
    }
    return false;
}

// the type byte of an own list by its name, -1 if there is no such name
int own_type_from(const rockcat_caps *caps, const std::string &name)
{
    for (int t = 0; t < 256; ++t)
        if (name == rockcat_assignment_name(caps, static_cast<uint8_t>(t)) && name != "?")
            return t;
    // a list that is mostly the shared one (the Tyon): the short names of the shared list work where the two agree
    int t = rockcat_button_type_from_string(name.c_str());
    if (t >= 0) {
        const char *shared = rockcat_button_type_name(static_cast<uint8_t>(t));
        if (shared && std::strcmp(shared, rockcat_assignment_name(caps, static_cast<uint8_t>(t))) == 0)
            return t;
    }
    return -1;
}

void print_buttons(rockcat_device *dev, const rockcat_profile *p)
{
    const rockcat_caps *caps = rockcat_get_caps(dev);
    if (is_keyboard(caps)) {
        print_keys(caps, p);
        return;
    }
    std::printf("Profile %d buttons\n", rockcat_profile_index(p) + 1);
    for (int layer = 0; layer < caps->layer_count; ++layer)
        for (int input = 0; input < caps->input_count; ++input) {
            slot sl{layer, input, ""};
            rockcat_assignment bt{};
            rockcat_profile_get_input(p, layer, input, &bt);
            const char *tn = own_types(caps) ? rockcat_assignment_name(caps, bt.type) : rockcat_button_type_name(bt.type);
            if (tn && std::strcmp(tn, "?") == 0)
                tn = nullptr;
            std::printf("  %-9s %-34s %s", slot_key(sl).c_str(), slot_name(dev, sl).c_str(), tn ? tn : "unknown");
            if (bt.type == ROCKCAT_BT_SHORTCUT) {
                char sc[64];
                rockcat_format_shortcut(bt.param1, bt.param2, sc, sizeof sc);
                std::printf(" %s", sc);
            } else if (!tn || bt.param1 || bt.param2) {
                std::printf(" [type 0x%02x, 0x%02x, 0x%02x]", bt.type, bt.param1, bt.param2);
            }
            std::printf("\n");
        }
}

// only the syntax, whether the device has that many buttons gets checked once we know which device it is
slot parse_button(const std::string &s)
{
    slot sl;
    std::string t = s;
    if (t.rfind("shift+", 0) == 0) {
        sl.layer = 1;
        t = t.substr(6);
    } else if (t.rfind("fn+", 0) == 0) {
        sl.layer = 2;
        t = t.substr(3);
    } else if (t.size() > 7 && t.rfind("layer", 0) == 0 && t[5] >= '1' && t[5] <= '9' && t[6] == '+') {
        sl.layer = t[5] - '1';
        sl.by_number = true;
        t = t.substr(7);
    }
    sl.name = t;
    return sl;
}

void check_slot(rockcat_device *dev, slot &sl)
{
    const rockcat_caps *caps = rockcat_get_caps(dev);
    if (sl.by_number && !switched_layers(caps))
        fail("layerN+ is for the macro keys of a Valo, here its shift+ or fn+");
    if (switched_layers(caps) && !sl.by_number && sl.layer)
        fail("the layers of this keyboard have numbers: layer2+%s", sl.name.c_str());
    if (switched_layers(caps) && sl.layer >= caps->layer_count)
        fail("this keyboard has %s layers", std::to_string(caps->layer_count).c_str());
    if (is_keyboard(caps)) {
        sl.input = key_by_name(caps, sl.name, caps->input_count);
        if (sl.layer >= caps->layer_count)
            fail("this keyboard has no Fn layer");
        if (sl.input < 0)
            fail("no key called '%s' (the names are the ones 'buttons' prints, like esc, f1, m1, num_7)", sl.name.c_str());
        return;
    }
    if (sl.layer > 1)
        fail("fn+ is for keys of a keyboard");
    sl.input = static_cast<int>(parse_long(sl.name, "button")) - 1;
    if (sl.input < 0 || sl.input >= caps->input_count || sl.layer >= caps->layer_count) {
        std::string n = std::to_string(caps->input_count);
        fail("%s", ("button must be 1-" + n + (caps->layer_count > 1 ? " or shift+1.." + n : "")).c_str());
    }
}

void hexdump(const char *title, const uint8_t *buf, size_t len)
{
    std::printf("%s (%zu bytes)\n", title, len);
    for (size_t i = 0; i < len; i += 16) {
        std::printf("  %04zx:", i);
        for (size_t j = i; j < i + 16 && j < len; ++j)
            std::printf(" %02x", buf[j]);
        std::printf("\n");
    }
}

// US layout ASCII -> HID usage (+ shift flag).
bool ascii_to_hid(char ch, uint8_t *usage, bool *shift)
{
    static const char *row_lower = "1234567890";
    *shift = false;
    if (ch >= 'a' && ch <= 'z') { *usage = static_cast<uint8_t>(0x04 + ch - 'a'); return true; }
    if (ch >= 'A' && ch <= 'Z') { *usage = static_cast<uint8_t>(0x04 + ch - 'A'); *shift = true; return true; }
    if (const char *p = std::strchr(row_lower, ch); p && ch) { *usage = static_cast<uint8_t>(0x1e + (p - row_lower)); return true; }
    struct { char c; uint8_t u; bool s; } map[] = {
        {'\n', 0x28, false}, {'\t', 0x2b, false}, {' ', 0x2c, false}, {'-', 0x2d, false},
        {'=', 0x2e, false}, {'[', 0x2f, false}, {']', 0x30, false}, {'\\', 0x31, false},
        {';', 0x33, false}, {'\'', 0x34, false}, {'`', 0x35, false}, {',', 0x36, false},
        {'.', 0x37, false}, {'/', 0x38, false},
        {'!', 0x1e, true}, {'@', 0x1f, true}, {'#', 0x20, true}, {'$', 0x21, true},
        {'%', 0x22, true}, {'^', 0x23, true}, {'&', 0x24, true}, {'*', 0x25, true},
        {'(', 0x26, true}, {')', 0x27, true}, {'_', 0x2d, true}, {'+', 0x2e, true},
        {'{', 0x2f, true}, {'}', 0x30, true}, {'|', 0x31, true}, {':', 0x33, true},
        {'"', 0x34, true}, {'~', 0x35, true}, {'<', 0x36, true}, {'>', 0x37, true},
        {'?', 0x38, true},
    };
    for (const auto &m : map)
        if (m.c == ch) { *usage = m.u; *shift = m.s; return true; }
    return false;
}

struct options {
    const char *device = nullptr;
    int profile = -1; // 0-based, -1 = active
    std::vector<std::string> args;
};

// --device takes a path, the number 'list' prints, a product id (2e2c or 1e7d:2e2c) or a serial
std::string resolve_device(const char *spec)
{
    std::string s = spec;
    if (s.find('/') != std::string::npos || s.rfind("sim:", 0) == 0 || s.rfind("replay:", 0) == 0)
        return s;
    rockcat_device_info infos[16];
    int n = std::min(rockcat_enumerate(infos, 16), 16);
    if (n < 0)
        die("enumerate", n);
    std::string hex = s.rfind("1e7d:", 0) == 0 || s.rfind("10f5:", 0) == 0 ? s.substr(5) : s;
    bool digits = !s.empty() && s.find_first_not_of("0123456789") == std::string::npos;
    bool is_pid = hex.size() == 4 && hex.find_first_not_of("0123456789abcdefABCDEF") == std::string::npos;
    if (digits && s.size() <= 2) {
        long i = std::strtol(s.c_str(), nullptr, 10);
        if (i < 1 || i > n)
            fail("there is no device number %s, see 'list'", spec);
        return infos[i - 1].path;
    }
    for (int i = 0; i < n; ++i)
        if ((is_pid && infos[i].product_id == std::strtol(hex.c_str(), nullptr, 16)) || s == infos[i].serial)
            return infos[i].path;
    fail("no supported device matches '%s', see 'list'", spec);
}

rockcat_device *open_device(const options &o)
{
    rockcat_device *dev = nullptr;
    std::string path = o.device ? resolve_device(o.device) : "";
    check(rockcat_open(o.device ? path.c_str() : nullptr, &dev), "open");
    return dev;
}

int resolve_profile(rockcat_device *dev, const options &o)
{
    if (o.profile >= 0) {
        int count = rockcat_get_caps(dev)->profile_count;
        if (o.profile >= count)
            fail("%s", ("profile must be 1-" + std::to_string(count)).c_str());
        return o.profile;
    }
    uint8_t p = 0;
    check(rockcat_get_active_profile(dev, &p, nullptr), "read active profile");
    return p;
}

rockcat_profile *read_profile(rockcat_device *dev, const options &o)
{
    rockcat_profile *p = nullptr;
    check(rockcat_profile_read(dev, resolve_profile(dev, o), &p), "read profile");
    return p;
}

void print_hex(const uint8_t *buf, size_t len)
{
    for (size_t i = 0; i < len; ++i)
        std::printf("%s%02x", i ? " " : "", buf[i]);
    std::printf("\n");
}

std::vector<uint8_t> parse_bytes(const std::vector<std::string> &args, size_t from)
{
    std::vector<uint8_t> out;
    for (size_t i = from; i < args.size(); ++i) {
        char *end = nullptr;
        long v = std::strtol(args[i].c_str(), &end, 16);
        if (args[i].empty() || *end || v < 0 || v > 255)
            fail("'%s' is not a hex byte", args[i].c_str());
        out.push_back(static_cast<uint8_t>(v));
    }
    if (out.empty())
        fail("need at least the report id");
    return out;
}

// straight to the reports, no model check and no safety net. this is how devices get figured out before they are supported
int cmd_raw(const options &o)
{
    std::string sub = o.args.empty() ? "" : o.args[0];
    if (sub == "list") {
        rockcat_device_info infos[32];
        int n = rockcat_enumerate_raw(infos, 32);
        if (n < 0)
            die("enumerate", n);
        for (int i = 0; i < n && i < 32; ++i) {
            std::printf("%s  %04x:%04x  if%d  %s\n   reports:", infos[i].path, infos[i].vendor_id, infos[i].product_id,
                        infos[i].interface_number, infos[i].name);
            uint8_t ids[64];
            int k = rockcat_report_ids(infos[i].path, ids, 64);
            for (int j = 0; j < k && j < 64; ++j)
                std::printf(" %02x", ids[j]);
            std::printf(k > 0 ? "\n" : " (none declared or not readable)\n");
        }
        if (n == 0)
            std::printf("no ROCCAT hidraw nodes around. plugged in? udev rule installed?\n");
        return n > 0 ? 0 : 1;
    }
    if (sub != "get" && sub != "set" && sub != "send" && sub != "wait" && sub != "read")
        fail("raw wants one of: list, get, set, send, wait, read");
    if (!o.device && !std::getenv("ROCKCAT_REPLAY") && !std::getenv("ROCKCAT_SIM"))
        fail("raw %s needs --device (a /dev/hidrawN from 'raw list', or a supported device the way 'list' names it), guessing which node you meant is how keyboards get bricked", sub.c_str());
    rockcat_device *dev = nullptr;
    // a path is taken as it is. a product id or the number from 'list' means the control node of a device we know,
    // thats looked up in the table and not guessed
    std::string node = o.device ? resolve_device(o.device) : std::string();
    check(rockcat_open_raw(o.device ? node.c_str() : nullptr, &dev), "open");
    int rc = 0;
    if (sub == "get") {
        if (o.args.size() != 3)
            fail("usage: raw get ID LEN");
        long id = std::strtol(o.args[1].c_str(), nullptr, 16), len = parse_long(o.args[2], "length");
        if (id < 0 || id > 255 || len < 1 || len > 4096)
            fail("id is one hex byte, length 1-4096");
        std::vector<uint8_t> buf(static_cast<size_t>(len), 0);
        buf[0] = static_cast<uint8_t>(id);
        int n = rockcat_feature_read(dev, buf.data(), buf.size());
        if (n < 0)
            die("get feature", n);
        print_hex(buf.data(), static_cast<size_t>(n));
        // a keyboard that cant answer a report sends whatever is left in its buffer instead (a Sova MK asked for 17 said
        // 13 ...). the id in front gives that away
        if (n > 0 && buf[0] != id)
            std::fprintf(stderr, "rockcat-cli: asked for report %02lx, the answer is %02x: not that report (the device sent its "
                                 "last buffer, probably wrong select or no such report)\n",
                         id, buf[0]);
    } else if (sub == "set" || sub == "send") {
        std::vector<uint8_t> buf = parse_bytes(o.args, 1);
        check(sub == "set" ? rockcat_feature_set(dev, buf.data(), buf.size()) : rockcat_feature_send(dev, buf.data(), buf.size()), "set feature");
    } else if (sub == "wait") {
        // same loop the library runs after a write: 1 = ready, 2 = didnt like it, 3 = busy
        for (int i = 0;; ++i) {
            uint8_t st[3] = {0x04, 0, 0};
            int n = rockcat_feature_read(dev, st, sizeof st);
            if (n < 0)
                die("status", n);
            if (st[1] != 3 || i >= 100) {
                print_hex(st, static_cast<size_t>(n));
                rc = st[1] == 1 ? 0 : 1;
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
    } else {
        long ms = o.args.size() > 1 ? parse_long(o.args[1], "milliseconds") : 1000;
        auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
        for (;;) {
            long left = static_cast<long>(std::chrono::duration_cast<std::chrono::milliseconds>(end - std::chrono::steady_clock::now()).count());
            if (left <= 0)
                break;
            uint8_t buf[256];
            int n = rockcat_read(dev, buf, sizeof buf, static_cast<int>(left));
            if (n < 0)
                die("read", n);
            if (n > 0)
                print_hex(buf, static_cast<size_t>(n));
        }
    }
    rockcat_close(dev);
    return rc;
}

const rockcat_caps *caps_of_pid(uint16_t pid)
{
    const rockcat_caps *caps = nullptr;
    uint16_t p = 0;
    for (int i = 0; rockcat_model_at(i, &p, nullptr, &caps) == ROCKCAT_OK; ++i)
        if (p == pid)
            return caps;
    return nullptr;
}

int cmd_list()
{
    rockcat_device_info infos[16], raw[32];
    int n = rockcat_enumerate(infos, 16);
    if (n < 0)
        die("enumerate", n);
    n = std::min(n, 16);
    for (int i = 0; i < n; ++i) {
        const rockcat_caps *caps = caps_of_pid(infos[i].product_id);
        std::string tested = !caps || caps->tested == ROCKCAT_TESTED_NO ? "untested, be careful"
                             : caps->tested == ROCKCAT_TESTED_HARDWARE ? std::string("tested on hardware, firmware ") + caps->tested_firmware
                                                                       : "not tested on real hardware since the fork";
        // the number in front is what --device takes
        std::printf("%d  %s  %04x:%04x  if%d  %s%s%s  [%s]\n", i + 1, infos[i].path, infos[i].vendor_id, infos[i].product_id,
                    infos[i].interface_number, infos[i].name, infos[i].serial[0] ? "  serial " : "", infos[i].serial, tested.c_str());
    }
    if (n == 0)
        std::printf("No supported devices found.\n");
    // ROCCAT stuff thats plugged in but we cant do anything with yet, once per device and not once per hidraw node
    int r = std::min(rockcat_enumerate_raw(raw, 32), 32);
    bool header = false;
    for (int i = 0; i < r; ++i) {
        bool dup = caps_of_pid(raw[i].product_id) != nullptr;
        for (int j = 0; j < i; ++j)
            dup = dup || raw[j].product_id == raw[i].product_id;
        if (dup)
            continue;
        if (!header)
            std::printf("Plugged in but not supported yet (only the raw commands work on these):\n");
        header = true;
        std::printf("   %04x:%04x  %s\n", raw[i].vendor_id, raw[i].product_id, raw[i].name);
    }
    return n > 0 ? 0 : 1;
}

int cmd_lcd(const options &o)
{
    int row = 0, line = 0;
    const std::string where = o.args.empty() ? "" : o.args[0];
    static const char *const scrolls[] = {"left", "right", "bounce", "off"};
    const bool speed = where == "speed" && o.args.size() == 2;
    if (!where.empty() && !speed) {
        const bool ok = (where.size() == 1 || (where.size() == 3 && where[1] == '.' && where[2] >= '1' && where[2] <= '3')) && (where[0] == '1' || where[0] == '2');
        if (!ok || o.args.size() < 2 || o.args.size() > 3 || (o.args.size() == 3 && o.args[1] != "every" && o.args[1] != "scroll" && o.args[1] != "center"))
            fail("its lcd ROW[.LINE] TEXT, lcd ROW every SECONDS, lcd ROW scroll HOW, lcd ROW center on|off or lcd speed N. row 1 or 2, line 1 to 3. text with spaces in it goes in quotes");
        row = where[0] - '1';
        line = where.size() == 3 ? where[2] - '1' : 0;
    }
    rockcat_device *dev = open_device(o);
    if (!(rockcat_get_caps(dev)->features & ROCKCAT_HAS_LCD))
        fail("this one has no LCD");
    if (speed) {
        const long n = parse_long(o.args[1], "speed");
        if (n < 1 || n > ROCKCAT_LCD_SPEED_MAX)
            fail("the speed goes from 1 to 4 characters per second, the keyboard cant do more");
        check(rockcat_lcd_set_speed(dev, static_cast<int>(n)), "store speed");
    } else if (o.args.size() == 3 && o.args[1] == "scroll") {
        int how = -1;
        for (int i = 0; i < 4; ++i)
            if (o.args[2] == scrolls[i])
                how = i;
        if (how < 0)
            fail("scroll takes left, right, bounce or off");
        check(rockcat_lcd_set_scroll(dev, row, how), "store scroll");
    } else if (o.args.size() == 3 && o.args[1] == "center") {
        if (o.args[2] != "on" && o.args[2] != "off")
            fail("center takes on or off");
        check(rockcat_lcd_set_centered(dev, row, o.args[2] == "on"), "store center");
    } else if (o.args.size() == 3) {
        const long s = parse_long(o.args[2], "seconds");
        if (s < 1 || s > 255)
            fail("seconds go from 1 to 255");
        check(rockcat_lcd_set_seconds(dev, row, static_cast<int>(s)), "store seconds");
    } else if (o.args.size() == 2) {
        if (o.args[1].size() >= ROCKCAT_LCD_TEXT)
            fail("thats too long, %s bytes is the most", std::to_string(ROCKCAT_LCD_TEXT - 1).c_str());
        check(rockcat_lcd_set_line(dev, row, line, o.args[1].c_str()), "store text");
    }
    uint8_t active = 0;
    rockcat_get_active_profile(dev, &active, nullptr);
    for (int r = 0; r < ROCKCAT_LCD_ROWS; ++r) {
        int s = 0;
        check(rockcat_lcd_get_seconds(dev, r, &s), "read seconds");
        int how = 0, centered = 0;
        check(rockcat_lcd_get_scroll(dev, r, &how), "read scroll");
        check(rockcat_lcd_get_centered(dev, r, &centered), "read center");
        std::printf("Row %d, every %d s, scroll %s%s\n", r + 1, s, scrolls[how], centered ? ", centered" : "");
        for (int l = 0; l < ROCKCAT_LCD_LINES; ++l) {
            char text[ROCKCAT_LCD_TEXT], now[ROCKCAT_LCD_WIDTH + 1];
            check(rockcat_lcd_get_line(dev, r, l, text, sizeof text), "read text");
            if (!text[0])
                continue;
            rockcat_lcd_preview(text, centered, active, 0, now);
            std::printf("  %d.%d  [%s]  %s\n", r + 1, l + 1, now, text);
        }
    }
    int fast = 0;
    check(rockcat_lcd_get_speed(dev, &fast), "read speed");
    std::printf("Scrolls %d characters per second\n", fast);
    const int state = rockcat_lcd_state(dev);
    if (state != ROCKCAT_LCD_READY)
        std::printf("\nthe text cant get to the keyboard yet: %s\n",
                    state == ROCKCAT_LCD_NO_DRIVER    ? "it needs a small kernel driver and thats not installed, see driver/valo-lcd"
                    : state == ROCKCAT_LCD_NOT_BUILT  ? "its kernel driver is installed but not built for the kernel that runs. are its headers installed? then: sudo dkms autoinstall"
                    : state == ROCKCAT_LCD_NOT_LOADED ? "its kernel driver is installed but doesnt run: sudo modprobe rockcat_valo, or plug the keyboard in again"
                    : state == ROCKCAT_LCD_NO_ACCESS  ? "im not allowed to use its kernel driver. udev rules up to date?"
                                                      : rockcat_strerror(state));
    rockcat_close(dev);
    return 0;
}

// the rule file, straight from the device table so the two cant drift apart
int cmd_udev_rules()
{
    std::printf("# rockcat-swarm: lets whoever is logged in talk to their ROCCAT devices without being root\n"
                "# generated from the device table with 'rockcat-cli udev-rules', dont edit this by hand\n");
    const char *name = nullptr;
    uint16_t pid = 0;
    for (int i = 0; rockcat_model_at(i, &pid, &name, nullptr) == ROCKCAT_OK; ++i)
        std::printf("# %s\nKERNEL==\"hidraw*\", ATTRS{idVendor}==\"%04x\", ATTRS{idProduct}==\"%04x\", MODE=\"0660\", TAG+=\"uaccess\"\n",
                    name, rockcat_model_vendor(i), pid);
    // over bluetooth there is no usb device above the node to match. bus 0005, and it comes with the id of the cable
    std::printf("# ROCCAT Kone XP Air over bluetooth\n"
                "KERNEL==\"hidraw*\", KERNELS==\"0005:1E7D:2CB2.*\", MODE=\"0660\", TAG+=\"uaccess\"\n");
    // hidraw cant say what the Valo wants to hear, that goes through the usb device itself
    std::printf("# ROCCAT Valo, the usb device next to its hidraw nodes\n"
                "SUBSYSTEM==\"usb\", ENV{DEVTYPE}==\"usb_device\", ATTR{idVendor}==\"1e7d\", ATTR{idProduct}==\"3201\", MODE=\"0660\", TAG+=\"uaccess\"\n");
    // its macro keys only say which one they are, the pc types what they mean. a pretend keyboard comes out of uinput
    std::printf("# to play the macro keys of the Valo\n"
                "KERNEL==\"uinput\", SUBSYSTEM==\"misc\", MODE=\"0660\", TAG+=\"uaccess\", OPTIONS+=\"static_node=uinput\"\n"
                "# the LCD of the Valo, from driver/valo-lcd\n"
                "KERNEL==\"valo_lcd*\", SUBSYSTEM==\"misc\", MODE=\"0660\", TAG+=\"uaccess\"\n");
    // the first Kone gets talked to through the sysfs files of the kernels hid-roccat-kone, and uaccess only does device nodes.
    // they come as root:root with the group allowed in already, so handing them to the input group is all it takes
    std::printf("# ROCCAT Kone, the files of hid-roccat-kone. whoever is in the input group gets to use them\n"
                "ACTION==\"add\", SUBSYSTEM==\"kone\", KERNEL==\"roccatkone*\", RUN+=\"/bin/sh -c 'cd /sys%%p && chgrp input profile1 profile2 "
                "profile3 profile4 profile5 settings startup_profile tcu actual_profile actual_dpi firmware_version weight'\"\n");
    return 0;
}

int cmd_info(const options &o)
{
    rockcat_device *dev = open_device(o);
    rockcat_device_info info;
    rockcat_get_info(dev, &info);
    char fw[16] = "";
    // some (the Lua) never say which firmware they run
    if (rockcat_get_firmware_version(dev, fw, sizeof fw) != ROCKCAT_OK)
        std::snprintf(fw, sizeof fw, "unknown");
    uint8_t p = 0, count = 0;
    int r = rockcat_get_active_profile(dev, &p, &count);
    // a device we only know by name says so instead of dying halfway through
    if (r != ROCKCAT_ERR_UNSUPPORTED)
        check(r, "read active profile");
    std::printf("Device:         %s\n", info.name);
    if (info.interface_number < 0)
        std::printf("Bluetooth ID:   %04x:%04x\n", info.vendor_id, info.product_id);
    else
        std::printf("USB ID:         %04x:%04x (interface %d)\n", info.vendor_id, info.product_id, info.interface_number);
    std::printf("Path:           %s\n", info.path);
    int grams = 0;
    if (rockcat_get_weight(dev, &grams) == ROCKCAT_OK)
        std::printf(grams ? "Weight:         %d g\n" : "Weight:         none in it\n", grams);
    int percent = 0, charging = 0;
    if (rockcat_get_battery(dev, &percent, &charging) == ROCKCAT_OK)
        std::printf("Battery:        %d %%%s\n", percent, charging ? ", charging" : "");
    int saving = 0;
    if (rockcat_get_energy_saving(dev, &saving) == ROCKCAT_OK)
        std::printf("Energy saving:  %s\n", saving ? "on" : "off");
    int own = 0;
    if (rockcat_device_get_int(dev, ROCKCAT_DEVICE_BATTERY_WARNING, &own) == ROCKCAT_OK)
        std::printf(own ? "Low battery:    blinks below %d %%\n" : "Low battery:    no warning\n", own);
    if (rockcat_device_get_int(dev, ROCKCAT_DEVICE_CHARGE_LIGHT, &own) == ROCKCAT_OK)
        std::printf("Charge light:   %s\n", own ? "on" : "off");
    if (rockcat_device_get_int(dev, ROCKCAT_DEVICE_CLICK_DEBOUNCE, &own) == ROCKCAT_OK)
        std::printf("Click debounce: %d ms\n", own);
    int heard = 0;
    if (rockcat_get_signal(dev, &heard) == ROCKCAT_OK)
        std::printf("Signal:         %d %%\n", heard);
    std::printf("Firmware:       %s\n", fw);
    if (r == ROCKCAT_OK)
        std::printf("Active profile: %d of %d\n", p + 1, count);
    else
        std::printf("Support:        known by name only, nothing gets sent to it yet\n");
    rockcat_close(dev);
    return 0;
}

int cmd_profile(const options &o)
{
    rockcat_device *dev = open_device(o);
    if (o.args.empty()) {
        uint8_t p = 0, count = 0;
        check(rockcat_get_active_profile(dev, &p, &count), "read active profile");
        std::printf("%d\n", p + 1);
    } else {
        long n = parse_long(o.args[0], "profile");
        int count = rockcat_get_caps(dev)->profile_count;
        if (n < 1 || n > count)
            fail("%s", ("profile must be 1-" + std::to_string(count)).c_str());
        // a keyboard forgets which keys are down when it switches profile. the Enter that started this command is still on its
        // way up at that point, its release never gets sent and the pc sees Enter held down until the next key press
        // (seen on a Ryos MK FX). so give the finger time to leave the key first
        if (is_keyboard(rockcat_get_caps(dev)) && isatty(STDIN_FILENO))
            std::this_thread::sleep_for(std::chrono::milliseconds(400));
        check(rockcat_set_active_profile(dev, static_cast<uint8_t>(n - 1)), "set active profile");
    }
    rockcat_close(dev);
    return 0;
}

int cmd_show(const options &o)
{
    rockcat_device *dev = open_device(o);
    rockcat_profile *p = read_profile(dev, o);
    print_profile(dev, p);
    rockcat_profile_free(p);
    rockcat_close(dev);
    return 0;
}

// effect/render are applied after all keys, see cmd_set
int g_new_effect = -1, g_new_render = -1;

void apply_setting(rockcat_device *dev, rockcat_profile *p, const std::string &kv)
{
    const rockcat_caps *caps = rockcat_get_caps(dev);
    auto eq = kv.find('=');
    if (eq == std::string::npos)
        fail("expected KEY=VALUE, got '%s'", kv.c_str());
    std::string key = kv.substr(0, eq), val = kv.substr(eq + 1);
    // the cli already said what was wrong in its own words wherever it can, this is for whatever slips through
    auto set_int = [&](rockcat_setting which, long v) {
        int r = rockcat_profile_set_int(p, which, static_cast<int>(v));
        if (r == ROCKCAT_ERR_UNSUPPORTED)
            fail("this device has no '%s' setting", key.c_str());
        if (r != ROCKCAT_OK)
            fail("value out of range for '%s'", key.c_str());
    };

    if (key.rfind("dpi", 0) == 0 && !(caps->features & ROCKCAT_HAS_DPI))
        fail("this device has no dpi to set");
    if (key.size() == 4 && key.rfind("dpi", 0) == 0 && key[3] >= '1' && key[3] < '1' + caps->dpi_levels) {
        int lvl = key[3] - '1';
        long x, y;
        auto sep = val.find_first_of("xX");
        if (sep != std::string::npos) {
            x = parse_long(val.substr(0, sep), "DPI");
            y = parse_long(val.substr(sep + 1), "DPI");
        } else {
            x = y = parse_long(val, "DPI");
        }
        for (long v : {x, y})
            if (v < caps->dpi_min || v > caps->dpi_max || v % caps->dpi_step)
                fail("%s", ("DPI must be " + std::to_string(caps->dpi_min) + "-" + std::to_string(caps->dpi_max) + " in steps of " +
                            std::to_string(caps->dpi_step)).c_str());
        if (x != y && !(caps->features & ROCKCAT_HAS_DPI_XY))
            fail("this device cant do different DPI for x and y");
        int en = 1;
        rockcat_profile_get_dpi(p, lvl, nullptr, nullptr, &en);
        check(rockcat_profile_set_dpi(p, lvl, static_cast<int>(x), static_cast<int>(y), en), "set dpi");
    } else if (key == "dpi-active") {
        long n = parse_long(val, key.c_str());
        if (n < 1 || n > caps->dpi_levels)
            fail("%s", ("dpi-active must be 1-" + std::to_string(caps->dpi_levels)).c_str());
        set_int(ROCKCAT_SET_DPI_ACTIVE, n - 1);
        int x = 0, y = 0;
        rockcat_profile_get_dpi(p, static_cast<int>(n - 1), &x, &y, nullptr);
        check(rockcat_profile_set_dpi(p, static_cast<int>(n - 1), x, y, 1), "set dpi");
    } else if (key == "dpi-enabled") {
        unsigned mask = 0;
        size_t pos = 0;
        while (pos <= val.size()) {
            size_t c = val.find(',', pos);
            long n = parse_long(val.substr(pos, c == std::string::npos ? std::string::npos : c - pos), key.c_str());
            if (n < 1 || n > caps->dpi_levels)
                fail("%s", ("DPI levels are 1-" + std::to_string(caps->dpi_levels)).c_str());
            mask |= 1u << (n - 1);
            if (c == std::string::npos)
                break;
            pos = c + 1;
        }
        int active = 0;
        rockcat_profile_get_int(p, ROCKCAT_SET_DPI_ACTIVE, &active);
        if (!(mask & (1u << active)))
            fail("the active DPI level must stay enabled");
        for (int i = 0; i < caps->dpi_levels; ++i) {
            int x = 0, y = 0;
            rockcat_profile_get_dpi(p, i, &x, &y, nullptr);
            check(rockcat_profile_set_dpi(p, i, x, y, (mask >> i) & 1), "set dpi");
        }
    } else if (key == "polling") {
        long hz = parse_long(val, key.c_str());
        if (rockcat_profile_set_int(p, ROCKCAT_SET_POLLING_HZ, static_cast<int>(hz)) != ROCKCAT_OK) {
            std::string rates;
            for (int i = 0; i < 8 && caps->polling_hz[i]; ++i)
                rates += (i == 0 ? "" : caps->polling_hz[i + 1] && i < 7 ? ", " : " or ") + std::to_string(caps->polling_hz[i]);
            fail("polling must be %s", rates.c_str());
        }
    } else if (key == "angle-snapping") {
        set_int(ROCKCAT_SET_ANGLE_SNAPPING, parse_bool(val) ? 1 : 0);
    } else if (key == "color-flow") {
        const char *const ways[] = {"up", "down", "left", "right"};
        int way = -1;
        for (int i = 0; i < 4; ++i)
            if (val == ways[i])
                way = ROCKCAT_FLOW_UP + i;
        set_int(ROCKCAT_SET_COLOR_FLOW, way >= 0 ? way : parse_bool(val) ? 1 : 0);
    } else if (key == "effect-color") {
        int color = -1;
        for (int i = 0; const char *name = rockcat_effect_color(i, nullptr); ++i)
            if (same_text(val, name) || (val == "all" && i == ROCKCAT_EFFECT_COLORS - 1))
                color = i;
        if (color < 0)
            fail("effect-color must be red, green, yellow, blue, cyan, magenta, white or all");
        set_int(ROCKCAT_SET_EFFECT_COLOR, color);
    } else if (key == "effect-direction") {
        const char *const ways[] = {"up", "down", "left", "right"};
        int way = -1;
        for (int i = 0; i < 4; ++i)
            if (val == ways[i])
                way = ROCKCAT_FLOW_UP + i;
        if (way < 0)
            fail("effect-direction must be up, down, left or right");
        set_int(ROCKCAT_SET_EFFECT_DIRECTION, way);
    } else if (key == "light-movement") {
        int way = -1;
        for (int i = 0; i < 5; ++i)
            if (val == MOVEMENTS[i])
                way = i;
        if (way < 0)
            fail("light-movement must be none, clockwise, counterclockwise, vertical or horizontal");
        set_int(ROCKCAT_SET_LIGHT_MOVEMENT, way);
    } else if (key == "random-colors") {
        set_int(ROCKCAT_SET_RANDOM_COLORS, parse_bool(val) ? 1 : 0);
    } else if (key == "left-handed") {
        set_int(ROCKCAT_SET_LEFT_HANDED, parse_bool(val) ? 1 : 0);
    } else if (key == "sensitivity") {
        // one number for both axes, or XxY
        const size_t x = val.find('x');
        long sx = parse_long(val.substr(0, x), key.c_str());
        long sy = x == std::string::npos ? sx : parse_long(val.substr(x + 1), key.c_str());
        if (sx < -5 || sx > 5 || sy < -5 || sy > 5)
            fail("sensitivity must be -5 to 5");
        set_int(ROCKCAT_SET_SENSITIVITY_X, sx);
        set_int(ROCKCAT_SET_SENSITIVITY_Y, sy);
    } else if (key == "debounce") {
        long ms = parse_long(val, key.c_str());
        if (ms < 0 || ms > 255)
            fail("debounce must be 0-255 ms");
        set_int(ROCKCAT_SET_DEBOUNCE_MS, ms);
    } else if (key == "effect") {
        struct { const char *n; uint8_t v; } names[] = {
            {"off", ROCKCAT_EFFECT_OFF}, {"fully-lit", ROCKCAT_EFFECT_FULLY_LIT},
            {"static", ROCKCAT_EFFECT_FULLY_LIT},
            {"blinking", ROCKCAT_EFFECT_BLINKING}, {"breathing", ROCKCAT_EFFECT_BREATHING},
            {"heartbeat", ROCKCAT_EFFECT_HEARTBEAT}, {"color-cycle", ROCKCAT_EFFECT_COLOR_CYCLE},
            {"snake", ROCKCAT_EFFECT_SNAKE}, {"breathing-2", ROCKCAT_EFFECT_BREATHING_2},
            {"heartbeat-2", ROCKCAT_EFFECT_HEARTBEAT_2}, {"aimo", ROCKCAT_EFFECT_AIMO},
            {"colorwave", ROCKCAT_EFFECT_COLORWAVE}, {"fade", ROCKCAT_EFFECT_FADE},
            {"equalizer", ROCKCAT_EFFECT_EQUALIZER}, {"ripple", ROCKCAT_EFFECT_RIPPLE}, {"wave", ROCKCAT_EFFECT_WAVE},
            {"heatmap", ROCKCAT_EFFECT_HEATMAP}, {"game-preset", ROCKCAT_EFFECT_GAME_PRESET},
            {"fire", ROCKCAT_EFFECT_FIRE}, {"drip", ROCKCAT_EFFECT_DRIP}, {"smooth-flow", ROCKCAT_EFFECT_COLOR_FLOW},
            {"impulse", ROCKCAT_EFFECT_IMPULSE}, {"laser", ROCKCAT_EFFECT_LASER}, {"ferrofluid", ROCKCAT_EFFECT_FERROFLUID},
            {"water", ROCKCAT_EFFECT_WATER}, {"rain", ROCKCAT_EFFECT_RAIN}, {"crt", ROCKCAT_EFFECT_CRT},
            {"gif", ROCKCAT_EFFECT_GIF}, {"lua", ROCKCAT_EFFECT_LUA}, {"spotlight", ROCKCAT_EFFECT_SPOTLIGHT},
            {"strobe", ROCKCAT_EFFECT_STROBE}, {"banner", ROCKCAT_EFFECT_BANNER}, {"snail", ROCKCAT_EFFECT_SNAIL},
            {"radar", ROCKCAT_EFFECT_RADAR}, {"scanning", ROCKCAT_EFFECT_SCANNING}};
        bool found = false;
        for (const auto &n : names)
            if (val == n.n) {
                g_new_effect = n.v;
                found = true;
            }
        if (!found)
            g_new_effect = static_cast<int>(parse_long(val, key.c_str()) & 0xff);
    } else if (key == "render") {
        if (val != "engine" && val != "mouse")
            fail("render must be engine or mouse");
        g_new_render = val == "engine";
    } else if (key == "theme") {
        long th = parse_long(val, key.c_str());
        if (th < 1 || th > ROCKCAT_AIMO_THEMES)
            fail("theme must be 1-10");
        set_int(ROCKCAT_SET_COLOR_THEME, th - 1);
    } else if (key == "speed") {
        set_int(ROCKCAT_SET_EFFECT_SPEED, parse_long(val, key.c_str()) & 0xff);
    } else if (key == "brightness") {
        long b = parse_long(val, key.c_str());
        if (b < 0 || b > 255)
            fail("brightness must be 0-255");
        set_int(ROCKCAT_SET_BRIGHTNESS, b);
    } else if (key == "led") {
        auto colon = val.rfind(':');
        if (colon == std::string::npos)
            fail("led expects SELECTION:#RRGGBB");
        rockcat_color c;
        if (!parse_color(val.substr(colon + 1), &c))
            fail("invalid colour '%s'", val.substr(colon + 1).c_str());
        for (int i : led_selection(val.substr(0, colon), caps)) {
            int en = 1;
            rockcat_profile_get_led(p, i, nullptr, &en);
            rockcat_profile_set_led(p, i, c, en);
        }
    } else if (key == "idle-minutes") {
        long m = parse_long(val, key.c_str());
        if (m < 0 || m > 255)
            fail("idle-minutes must be 0-255, 0 = never");
        set_int(ROCKCAT_SET_IDLE_MINUTES, m);
    } else if (key == "idle-brightness") {
        long b = parse_long(val, key.c_str());
        if (b < 0 || b > 255)
            fail("idle-brightness must be 0-255");
        set_int(ROCKCAT_SET_IDLE_BRIGHTNESS, b);
    } else if (key == "idle-style") {
        if (val != "dim" && val != "starlit-sky" && val != "fall-asleep")
            fail("idle-style must be dim, starlit-sky or fall-asleep");
        set_int(ROCKCAT_SET_IDLE_STYLE, val == "dim" ? ROCKCAT_IDLE_DIM : val == "starlit-sky" ? ROCKCAT_IDLE_STARLIT_SKY : ROCKCAT_IDLE_FALL_ASLEEP);
    } else if (key == "macro-feedback") {
        set_int(ROCKCAT_SET_MACRO_FEEDBACK, parse_bool(val) ? 1 : 0);
    } else if (key == "led-enable" && caps->led_count > 31) {
        // too many for a bit mask. all or none here, single keys go dark with led=KEY:#000000
        if (val != "all" && val != "none")
            fail("led-enable takes all or none on this device");
        for (int i = 0; i < caps->led_count; ++i) {
            rockcat_color c{};
            rockcat_profile_get_led(p, i, &c, nullptr);
            rockcat_profile_set_led(p, i, c, val == "all");
        }
    } else if (key == "led-enable") {
        unsigned all = (1u << caps->led_count) - 1;
        unsigned mask = val == "all" ? all : val == "none" ? 0 : static_cast<unsigned>(parse_long(val, key.c_str())) & all;
        for (int i = 0; i < caps->led_count; ++i) {
            rockcat_color c{};
            rockcat_profile_get_led(p, i, &c, nullptr);
            rockcat_profile_set_led(p, i, c, (mask >> i) & 1);
        }
    } else {
        fail("unknown setting '%s'", key.c_str());
    }
}

int cmd_set(const options &o)
{
    if (o.args.empty())
        fail("set needs at least one KEY=VALUE");
    rockcat_device *dev = open_device(o);
    rockcat_profile *p = read_profile(dev, o);
    for (const auto &kv : o.args)
        apply_setting(dev, p, kv);
    if (g_new_effect >= 0 || g_new_render >= 0) {
        int eff = 0, engine = 0;
        check(rockcat_profile_get_effect(p, &eff, &engine), "read effect");
        if (g_new_effect >= 0)
            eff = g_new_effect;
        if (g_new_render >= 0)
            engine = g_new_render;
        const rockcat_caps *caps = rockcat_get_caps(dev);
        const char *ename = rockcat_effect_name(static_cast<uint8_t>(eff));
        // say it in words before the library says "parameter out of range"
        if (eff < 0 || eff >= ROCKCAT_EFFECT_COUNT || !((caps->effects >> eff) & 1))
            fail("this device cant show the effect '%s' (yet), see 'show' and the help for the ones it can", ename ? ename : "with that number");
        if (g_new_render == 0 && ((caps->software_effects >> eff) & 1))
            fail("%s can only be rendered by the engine", ename);
        check(rockcat_profile_select_effect(p, eff, engine), "select effect");
    }
    check(rockcat_profile_write(dev, p), "write profile");
    rockcat_profile_free(p);
    rockcat_close(dev);
    return 0;
}

int cmd_buttons(const options &o)
{
    rockcat_device *dev = open_device(o);
    rockcat_profile *p = read_profile(dev, o);
    print_buttons(dev, p);
    rockcat_profile_free(p);
    rockcat_close(dev);
    return 0;
}

int cmd_bind(const options &o)
{
    if (o.args.size() < 2)
        fail("bind needs BUTTON and TYPE");
    slot sl = parse_button(o.args[0]);
    rockcat_device *dev = open_device(o);
    const rockcat_caps *caps = rockcat_get_caps(dev);
    if (is_keyboard(caps)) {
        // a key can become another key ("bind esc a"), a combination ("bind shift+a ctrl+c") or a function of the keyboard
        // ("bind m1 profile-up", names as 'types' lists them). the last resort is the raw three bytes
        check_slot(dev, sl);
        rockcat_profile *p = read_profile(dev, o);
        rockcat_assignment a{};
        std::string what = o.args[1] == "shortcut" && o.args.size() > 2 ? o.args[2] : o.args[1];
        int code = -1;
        for (int c = 0; c < 256 && code < 0; ++c)
            if ((c == 0 || c >= 0x81) && same_text(what, rockcat_assignment_name(caps, static_cast<uint8_t>(c))))
                code = c;
        uint8_t mods = 0, key = 0;
        if (code >= 0) {
            a.type = static_cast<uint8_t>(code);
            a.param1 = o.args.size() > 2 ? static_cast<uint8_t>(parse_long(o.args[2], "P1")) : 0;
            a.param2 = o.args.size() > 3 ? static_cast<uint8_t>(parse_long(o.args[3], "P2")) : 0;
        } else if (rockcat_parse_shortcut(what.c_str(), &mods, &key) == ROCKCAT_OK) {
            a = mods ? rockcat_assignment{ROCKCAT_KF_SHORTCUT, keyboard_mods(mods), key} : rockcat_assignment{key, 0, 0};
        } else {
            a.type = static_cast<uint8_t>(parse_long(what, "what the key should do"));
            a.param1 = o.args.size() > 2 ? static_cast<uint8_t>(parse_long(o.args[2], "P1")) : 0;
            a.param2 = o.args.size() > 3 ? static_cast<uint8_t>(parse_long(o.args[3], "P2")) : 0;
        }
        int r = rockcat_profile_set_input(p, sl.layer, sl.input, &a);
        if (r == ROCKCAT_ERR_UNSUPPORTED)
            fail(sl.layer == 0 ? "%s stays what it is on this keyboard, only its other layers can be changed"
                 : sl.layer == 2 ? "%s has nothing on the Fn layer, only F1 to F12, Print, Scroll and Pause do"
                               : place_is_fn(caps, p, sl.input) ? "the second function of %s sits on Fn, not on Easy-Shift: use fn+KEY" : "%s has no second function",
                 rockcat_input_label(caps, sl.input));
        if (r == ROCKCAT_ERR_ARGUMENT && switched_layers(caps))
            fail("%s cant be that (see 'types')", rockcat_input_label(caps, sl.input));
        if (r == ROCKCAT_ERR_ARGUMENT)
            fail("%s can only be another key or a function without parameters, combinations go on its Easy-Shift side (shift+KEY)",
                 rockcat_input_label(caps, sl.input));
        check(r, "bind");
        check(rockcat_profile_write(dev, p), "write profile");
        rockcat_profile_free(p);
        rockcat_close(dev);
        return 0;
    }
    const rockcat_caps *mouse_caps = rockcat_get_caps(dev);
    int type = own_types(mouse_caps) ? own_type_from(mouse_caps, o.args[1]) : rockcat_button_type_from_string(o.args[1].c_str());
    if (type < 0)
        fail("unknown button type '%s' (see 'types')", o.args[1].c_str());
    check_slot(dev, sl);
    rockcat_profile *p = read_profile(dev, o);
    rockcat_assignment a{static_cast<uint8_t>(type), 0, 0};
    uint8_t mods = 0, key = 0;
    if (type == ROCKCAT_BT_SHORTCUT && o.args.size() == 3 &&
        rockcat_parse_shortcut(o.args[2].c_str(), &mods, &key) == ROCKCAT_OK) {
        a.param1 = mods;
        a.param2 = key;
    } else {
        if (type == ROCKCAT_BT_SHORTCUT && o.args.size() < 3)
            fail("shortcut needs a key combination, e.g. ctrl+c");
        a.param1 = o.args.size() > 2 ? static_cast<uint8_t>(parse_long(o.args[2], "P1")) : 0;
        a.param2 = o.args.size() > 3 ? static_cast<uint8_t>(parse_long(o.args[3], "P2")) : 0;
    }
    check(rockcat_profile_set_input(p, sl.layer, sl.input, &a), "bind");
    check(rockcat_profile_write(dev, p), "write profile");
    rockcat_profile_free(p);
    rockcat_close(dev);
    return 0;
}

int cmd_reset_buttons(const options &o)
{
    rockcat_device *dev = open_device(o);
    rockcat_profile *p = read_profile(dev, o);
    check(rockcat_profile_reset_inputs(p), "reset buttons");
    check(rockcat_profile_write(dev, p), "write profile");
    rockcat_profile_free(p);
    rockcat_close(dev);
    return 0;
}

int cmd_types(const options &o)
{
    // the key functions of a keyboard only get listed when one is asked for, the mouse table stays the default
    if (o.device || std::getenv("ROCKCAT_REPLAY") || std::getenv("ROCKCAT_SIM")) {
        rockcat_device *dev = open_device(o);
        const rockcat_caps *caps = rockcat_get_caps(dev);
        if (is_keyboard(caps)) {
            for (int c = 0; c < 256; ++c) {
                const char *name = rockcat_assignment_name(caps, static_cast<uint8_t>(c));
                if (rockcat_assignment_is_function(caps, static_cast<uint8_t>(c)) && std::strcmp(name, "?") != 0)
                    std::printf("  0x%02x  %s\n", c, name);
            }
            if (switched_layers(caps))
                std::printf("\na macro key can also be another key (bind m1 a) or a combination (bind layer2+m1 ctrl+c).\n"
                            "key names are the ones 'buttons' prints.\n");
            else
                std::printf("\na key can also be set to another key (bind esc a) or, on its Easy-Shift side, to a combination\n"
                            "(bind shift+a ctrl+c). key names are the ones 'buttons' prints.\n");
            rockcat_close(dev);
            return 0;
        }
        if (own_types(caps)) {
            for (int c = 0; c < 256; ++c) {
                const char *name = rockcat_assignment_name(caps, static_cast<uint8_t>(c));
                if (std::strcmp(name, "?") != 0 && rockcat_assignment_settable(caps, static_cast<uint8_t>(c)))
                    std::printf("  0x%02x  %s\n", c, name);
            }
            rockcat_close(dev);
            return 0;
        }
        rockcat_close(dev);
    }
    for (int i = 0; i < rockcat_button_type_count(); ++i) {
        uint8_t t = static_cast<uint8_t>(rockcat_button_type_at(i));
        std::printf("  0x%02x  %-20s %s\n", t, rockcat_button_type_key(t), rockcat_button_type_name(t));
    }
    std::printf("\nshortcut takes a key combination: bind 9 shortcut ctrl+c / alt+f4 / shift+win+s\n"
                "(raw form: bind 9 shortcut MODMASK USAGE, mod bits 2 shift, 4 ctrl, 8 alt, 16 win).\n");
    return 0;
}

int cmd_macro(const options &o)
{
    slot sl;
    bool have_button = false;
    int delay = 20, loop = 1, mode = ROCKCAT_MACRO_ON_PRESS;
    std::string text, name = "rockcat";
    bool have_text = false;
    for (size_t i = 0; i < o.args.size(); ++i) {
        const std::string &a = o.args[i];
        auto next = [&](const char *what) -> const std::string & {
            if (i + 1 >= o.args.size())
                fail("%s needs a value", what);
            return o.args[++i];
        };
        if (a == "-b" || a == "--button") {
            sl = parse_button(next("-b"));
            have_button = true;
        }
        else if (a == "--text") {
            text = next("--text");
            have_text = true;
        } else if (a == "--delay")
            delay = static_cast<int>(parse_long(next("--delay"), "delay"));
        else if (a == "--name")
            name = next("--name");
        else if (a == "--loop") {
            loop = static_cast<int>(parse_long(next("--loop"), "loop"));
            if (loop < 1 || loop > 255)
                fail("--loop goes from 1 to 255");
        } else if (a == "--mode") {
            const std::string &how = next("--mode");
            mode = how == "once" ? ROCKCAT_MACRO_ON_PRESS : how == "hold" ? ROCKCAT_MACRO_WHILE_PRESSED : how == "toggle" ? ROCKCAT_MACRO_INFINITE : -1;
            if (mode < 0)
                fail("--mode is once, hold or toggle and not '%s'", how.c_str());
        } else
            fail("unknown macro option '%s'", a.c_str());
    }
    if (!have_button)
        fail("macro needs -b BUTTON");

    rockcat_device *dev = open_device(o);
    check_slot(dev, sl);
    rockcat_profile *p = read_profile(dev, o);
    static rockcat_macro m;
    if (!have_text) {
        check(rockcat_profile_get_macro(dev, p, sl.layer, sl.input, &m), "read macro");
        std::printf("Macro '%s' / '%s' (profile %d, button %s), mode %d, loop %d, %d events\n",
                    m.set_name, m.name, rockcat_profile_index(p) + 1, slot_name(dev, sl).c_str(), m.mode, m.loop, m.count);
        for (int i = 0; i < m.count; ++i)
            std::printf("  key 0x%02x %-7s then wait %d ms\n", m.keys[i].key,
                        m.keys[i].action == ROCKCAT_KEY_PRESS ? "press" : "release", m.keys[i].delay_ms);
        rockcat_profile_free(p);
        rockcat_close(dev);
        return 0;
    }

    if (mode == ROCKCAT_MACRO_WHILE_PRESSED && switched_layers(rockcat_get_caps(dev)))
        fail("this keyboard never says when a macro key is let go, so only once and toggle work");
    std::memset(&m, 0, sizeof m);
    m.loop = static_cast<uint8_t>(loop);
    m.mode = static_cast<uint8_t>(mode);
    std::snprintf(m.set_name, sizeof m.set_name, "rockcat");
    std::snprintf(m.name, sizeof m.name, "%s", name.c_str());
    auto push = [&](uint8_t key, uint8_t action) {
        if (m.count >= ROCKCAT_MACRO_KEYSTROKES)
            fail("macro too long");
        m.keys[m.count++] = rockcat_keystroke{key, action, static_cast<uint16_t>(delay)};
    };
    for (char ch : text) {
        uint8_t usage;
        bool shift;
        if (!ascii_to_hid(ch, &usage, &shift))
            fail("cannot type character '%s'", std::string(1, ch).c_str());
        if (shift)
            push(0xe1, ROCKCAT_KEY_PRESS);
        push(usage, ROCKCAT_KEY_PRESS);
        push(usage, ROCKCAT_KEY_RELEASE);
        if (shift)
            push(0xe1, ROCKCAT_KEY_RELEASE);
    }
    rockcat_assignment bind{static_cast<uint8_t>(is_keyboard(rockcat_get_caps(dev)) ? static_cast<int>(ROCKCAT_KF_MACRO) : static_cast<int>(ROCKCAT_BT_MACRO)), 0, 0};
    check(rockcat_profile_set_macro(p, sl.layer, sl.input, &m), "store macro");
    check(rockcat_profile_set_input(p, sl.layer, sl.input, &bind), "bind macro");
    check(rockcat_profile_write(dev, p), "write profile");
    rockcat_profile_free(p);
    rockcat_close(dev);
    return 0;
}

volatile sig_atomic_t g_interrupted = 0;
void on_signal(int) { g_interrupted = 1; }

int cmd_direct(const options &o)
{
    if (o.args.empty())
        fail("direct needs off or colours");
    rockcat_device *dev = open_device(o);
    if (o.args[0] == "off") {
        check(rockcat_direct_end(dev), "leave direct mode");
    } else if (o.args[0] == "only") {
        // light just the leds named and leave everything else dark: direct only 33:#ff0000 72:#00ff00
        // for finding out which led is which, on a keyboard also by key name
        const rockcat_caps *caps = rockcat_get_caps(dev);
        if (caps->features & ROCKCAT_DIRECT_ONE_COLOUR)
            fail("this one only takes one colour for all its leds from the pc");
        std::vector<rockcat_color> colors(static_cast<size_t>(caps->led_count), rockcat_color{255, 0, 0, 0});
        if (o.args.size() < 2)
            fail("direct only needs LED:#RRGGBB, as many as you like");
        for (size_t i = 1; i < o.args.size(); ++i) {
            auto colon = o.args[i].rfind(':');
            rockcat_color c;
            if (colon == std::string::npos || !parse_color(o.args[i].substr(colon + 1), &c))
                fail("expected LED:#RRGGBB, got '%s'", o.args[i].c_str());
            for (int led : led_selection(o.args[i].substr(0, colon), caps))
                colors[static_cast<size_t>(led)] = c;
        }
        check(rockcat_direct_begin(dev), "enter direct mode");
        check(rockcat_direct_frame(dev, colors.data(), caps->led_count), "send colours");
        std::printf("the lights stay like this until 'rockcat-cli direct off', switching profiles does not bring them back\n");
    } else if (o.args[0] == "demo") {
        // a rainbow running over the leds for a few seconds, to see that every led answers and how many frames a second get through
        const rockcat_caps *caps = rockcat_get_caps(dev);
        int leds = caps->led_count;
        double seconds = o.args.size() > 1 ? std::strtod(o.args[1].c_str(), nullptr) : 5;
        if (seconds <= 0 || seconds > 600)
            fail("demo takes the number of seconds to run, up to 600");
        // on a keyboard the colour follows where the key sits, left to right. elsewhere its the order of the leds
        // (if it only takes one colour for all of them every led is in the same place, a rainbow on average is grey)
        std::vector<double> where(static_cast<size_t>(leds));
        const bool together = caps->features & ROCKCAT_DIRECT_ONE_COLOUR;
        const int paired = caps->features & ROCKCAT_DIRECT_PAIRS ? 2 : 1;
        for (int i = 0; i < leds && !together; ++i)
            where[static_cast<size_t>(i)] = leds > paired ? static_cast<double>(i / paired) / (leds / paired - 1) : 0;
        int ids[16], width = 0;
        const rockcat_key *keys = nullptr;
        if (!together && rockcat_keyboard_regions(caps, ids, 16) > 0 && rockcat_keyboard_size(caps, &width, nullptr) == ROCKCAT_OK && width > 0) {
            int n = rockcat_keyboard_keys(caps, ids[0], &keys);
            for (int i = 0; i < n; ++i)
                if (keys[i].led >= 0 && keys[i].led < leds)
                    where[static_cast<size_t>(keys[i].led)] = (keys[i].x + keys[i].w / 2.0) / width;
        }
        auto rainbow = [](double h) {
            h -= std::floor(h);
            double r = std::fabs(h * 6 - 3) - 1, g = 2 - std::fabs(h * 6 - 2), b = 2 - std::fabs(h * 6 - 4);
            auto clamp = [](double v) { return static_cast<uint8_t>(255 * std::min(1.0, std::max(0.0, v))); };
            return rockcat_color{255, clamp(r), clamp(g), clamp(b)};
        };
        std::signal(SIGINT, on_signal);
        std::signal(SIGTERM, on_signal);
        check(rockcat_direct_begin(dev), "enter direct mode");
        std::vector<rockcat_color> frame(static_cast<size_t>(leds));
        auto start = std::chrono::steady_clock::now();
        int frames = 0, r = ROCKCAT_OK;
        double t = 0;
        while (!g_interrupted && t < seconds && r == ROCKCAT_OK) {
            for (int i = 0; i < leds; ++i)
                frame[static_cast<size_t>(i)] = rainbow(where[static_cast<size_t>(i)] - t / 3);
            r = rockcat_direct_frame(dev, frame.data(), leds);
            ++frames;
            t = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        }
        // the leds go back to the profile whatever happened, a keyboard stuck in a half drawn rainbow is no way to leave
        int back = rockcat_direct_end(dev);
        check(r, "send colours");
        check(back, "leave direct mode");
        std::printf("%d frames in %.1f s, %.0f a second\n", frames, t, t > 0 ? frames / t : 0);
    } else {
        size_t leds = static_cast<size_t>(rockcat_get_caps(dev)->led_count);
        std::vector<rockcat_color> colors(leds);
        std::string spec = o.args[0];
        std::vector<std::string> parts;
        size_t pos = 0;
        while (true) {
            size_t c = spec.find(',', pos);
            parts.push_back(spec.substr(pos, c == std::string::npos ? std::string::npos : c - pos));
            if (c == std::string::npos)
                break;
            pos = c + 1;
        }
        if (parts.size() != 1 && parts.size() != leds)
            fail("%s", ("give one colour or " + std::to_string(leds) + " comma separated colours").c_str());
        for (size_t i = 0; i < leds; ++i)
            if (!parse_color(parts[parts.size() == 1 ? 0 : i], &colors[i]))
                fail("invalid colour '%s'", parts[parts.size() == 1 ? 0 : i].c_str());
        check(rockcat_direct_begin(dev), "enter direct mode");
        check(rockcat_direct_frame(dev, colors.data(), static_cast<int>(leds)), "send colours");
        std::printf("the lights stay like this until 'rockcat-cli direct off', switching profiles does not bring them back\n");
    }
    rockcat_close(dev);
    return 0;
}

std::vector<uint8_t> export_profile(const rockcat_profile *p)
{
    int n = rockcat_profile_export(p, nullptr, 0);
    if (n < 0)
        die("export profile", n);
    std::vector<uint8_t> blob(static_cast<size_t>(n));
    rockcat_profile_export(p, blob.data(), blob.size());
    return blob;
}

int cmd_dump(const options &o)
{
    rockcat_device *dev = open_device(o);
    rockcat_profile *p = read_profile(dev, o);
    std::vector<uint8_t> blob = export_profile(p);
    // 8 bytes of our own header (RCPF, version, product id, profile), after that its the reports as the device has them
    hexdump("Profile as it goes into a backup", blob.data(), blob.size());
    rockcat_profile_free(p);
    rockcat_close(dev);
    return 0;
}

int cmd_shift_light(const options &o)
{
    rockcat_device *dev = open_device(o);
    rockcat_device_info info;
    rockcat_get_info(dev, &info);
    rockcat_profile *p = read_profile(dev, o);
    uint8_t profile = static_cast<uint8_t>(rockcat_profile_index(p));
    int by_engine = 0;
    rockcat_profile_get_effect(p, nullptr, &by_engine);
    rockcat_profile_free(p);
    rockcat_close(dev);
    rockcat_shift_lighting sl;
    check(rockcat_shift_lighting_load(info.product_id, profile, &sl), "load");
    for (const auto &a : o.args) {
        rockcat_color c;
        if (a == "on") sl.enabled = 1;
        else if (a == "off") sl.enabled = 0;
        else if (a == "solid") sl.style = ROCKCAT_SHIFT_SOLID;
        else if (a == "pulse") sl.style = ROCKCAT_SHIFT_PULSE;
        else if (parse_color(a, &c)) { sl.color = c; sl.enabled = 1; }
        else fail("unknown shift-light argument '%s'", a.c_str());
    }
    if (!o.args.empty())
        check(rockcat_shift_lighting_save(info.product_id, profile, &sl), "save");
    std::printf("Profile %d Easy-Shift lighting: %s, %s, #%02x%02x%02x@%d\n", profile + 1,
                sl.enabled ? "on" : "off", sl.style == ROCKCAT_SHIFT_PULSE ? "pulse" : "solid",
                sl.color.r, sl.color.g, sl.color.b, sl.color.a);
    if (sl.enabled && !by_engine)
        std::printf("Note: this profile's effect is rendered by the mouse, which always shows its own\n"
                    "light blue on Easy-Shift. Use `rockcat-cli -p %d set render=engine` to use this colour.\n",
                    profile + 1);
    else if (sl.enabled)
        std::printf("Shown by the lighting engine (GUI switch, `rockcat-cli engine` or the service).\n");
    return 0;
}

int cmd_tdcu(const options &o)
{
    rockcat_device *dev = open_device(o);
    rockcat_tdcu t;
    check(rockcat_read_tdcu(dev, &t), "read TDCU");
    std::printf("TDCU mode %d (%s), state %d, value 0x%04x\n", t.mode,
                t.mode == 2 ? "custom calibration" : "factory", t.state, t.value);
    int stored = 0, in_use = 0;
    if (rockcat_get_laser_power(dev, &stored, &in_use) == ROCKCAT_OK)
        std::printf("Laser power 0x%02x, running with 0x%02x\n", stored, in_use);
    rockcat_close(dev);
    return 0;
}

// the Tyon measures the surface from pictures its sensor takes, it has to lie still for that. so does the first Kone. the others want to be moved
bool calibrates_still(const rockcat_caps *caps)
{
    return caps && (std::strcmp(caps->family, "tyon") == 0 || std::strcmp(caps->family, "kone") == 0);
}

int cmd_calibrate(const options &o)
{
    rockcat_device *dev = open_device(o);
    if (!o.args.empty()) {
        if (o.args[0] != "off")
            fail("calibrate takes nothing or 'off'");
        check(rockcat_calibration_off(dev), "calibration off");
        std::printf("The sensor tracks the way it came from the factory again.\n");
        rockcat_close(dev);
        return 0;
    }
    const bool still = calibrates_still(rockcat_get_caps(dev));
    std::printf(still ? "Sensor calibration\n"
                        "Put the mouse on the surface you use and take your hand off it.\n"
                        "Dont move it until calibration completes (a few seconds).\n"
                        "Press Enter to start..."
                      : "TDCU calibration\n"
                        "Put the mouse on the surface you use. After pressing Enter, keep moving\n"
                        "it in large circles and figure-eights until calibration completes.\n"
                        "Press Enter to start...");
    std::fflush(stdout);
    std::getchar();
    check(rockcat_calibration_start(dev), "start calibration");
    std::printf(still ? "Calibrating - dont move the mouse" : "Calibrating - keep moving the mouse");
    std::fflush(stdout);
    int finished = 0;
    for (int i = 0; i < 600 && !finished; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        if (i < 10)
            continue; // give the sensor time to enter calibration
        check(rockcat_calibration_poll(dev, &finished), "calibration");
        if (i % 10 == 0) {
            std::printf(".");
            std::fflush(stdout);
        }
    }
    std::printf("\n");
    if (!finished) {
        rockcat_calibration_finish(dev, 0);
        fail("calibration did not finish within 60 s, discarded");
    }
    rockcat_tdcu t;
    check(rockcat_read_tdcu(dev, &t), "read TDCU");
    // (the Tyon only has its number once the calibration is kept)
    if (still)
        std::printf("Calibration finished, the mouse is trying it out: move it around. Save it? [Y/n] ");
    else
        std::printf("Calibration finished (value 0x%04x). Save it? [Y/n] ", t.value);
    std::fflush(stdout);
    int c = std::getchar();
    if (c == '\n')
        c = std::getchar();
    bool save = !(c == 'n' || c == 'N');
    check(rockcat_calibration_finish(dev, save ? 1 : 0), "finish calibration");
    std::printf(save ? "Saved.\n" : "Discarded.\n");
    rockcat_close(dev);
    return 0;
}

// the settings of an effect the pc draws: kept on the pc per device and profile, the engine picks a change up by itself
int cmd_fx(const options &o)
{
    const bool reset = o.args.size() == 2 && o.args[1] == "reset";
    if (o.args.empty() || (o.args.size() == 2 && !reset) || o.args.size() > 3)
        fail("fx takes EFFECT, EFFECT reset, or EFFECT KEY VALUE");
    rockcat_device *dev = open_device(o);
    rockcat_device_info info;
    rockcat_get_info(dev, &info);
    uint8_t active = 0;
    if (o.profile < 0)
        check(rockcat_get_active_profile(dev, &active, nullptr), "active profile");
    const uint8_t profile = o.profile >= 0 ? static_cast<uint8_t>(o.profile) : active;
    const int effect = static_cast<int>(parse_long(o.args[0], "effect"));
    const rockcat_effect_option *list = nullptr;
    const int n = rockcat_effect_options(effect, &list);
    if (n <= 0)
        fail("effect %s has no settings", o.args[0].c_str());
    if (reset)
        check(rockcat_effect_options_reset(info.product_id, profile, effect), "reset");
    if (o.args.size() == 3) {
        const rockcat_effect_option *which = nullptr;
        for (int i = 0; i < n; ++i)
            if (o.args[1] == list[i].key)
                which = &list[i];
        if (!which)
            fail("this effect has no setting '%s'", o.args[1].c_str());
        if (which->kind == ROCKCAT_OPTION_FILE || which->kind == ROCKCAT_OPTION_TEXT)
            check(rockcat_effect_text_set(info.product_id, profile, effect, which->key, o.args[2].c_str()), "set");
        else
            check(rockcat_effect_option_set(info.product_id, profile, effect, which->key, static_cast<int>(parse_long(o.args[2], which->key))), "set");
    }
    const char *name = rockcat_effect_name(static_cast<uint8_t>(effect));
    std::printf("%s, profile %d\n", name ? name : "Idle animation", profile + 1);
    for (int i = 0; i < n; ++i) {
        const rockcat_effect_option &opt = list[i];
        char text[1024] = "";
        if (opt.kind == ROCKCAT_OPTION_FILE || opt.kind == ROCKCAT_OPTION_TEXT) {
            rockcat_effect_text_get(info.product_id, profile, effect, opt.key, text, sizeof text);
            std::printf("  %-14s %-34s %s\n", opt.key, opt.label, text[0] ? text : "(none)");
            continue;
        }
        const int v = rockcat_effect_option_get(info.product_id, profile, effect, opt.key);
        if (opt.kind == ROCKCAT_OPTION_COLOR)
            std::printf("  %-14s %-34s #%06x\n", opt.key, opt.label, v);
        else if (opt.kind == ROCKCAT_OPTION_CHOICE)
            std::printf("  %-14s %-34s %d  (%s)\n", opt.key, opt.label, v, opt.choices);
        else if (opt.kind == ROCKCAT_OPTION_TOGGLE)
            std::printf("  %-14s %-34s %s\n", opt.key, opt.label, v ? "on" : "off");
        else
            std::printf("  %-14s %-34s %d  (%d to %d)\n", opt.key, opt.label, v, opt.min, opt.max);
    }
    char why[512] = "";
    if (rockcat_effect_text_get(info.product_id, profile, effect, "error", why, sizeof why) > 0)
        std::printf("  the engine says: %s\n", why);
    rockcat_close(dev);
    return 0;
}

int cmd_lift_off(const options &o)
{
    static const char *const names[] = {"off", "extra-low", "low", "normal", "calibrated for your surface"};
    rockcat_device *dev = open_device(o);
    if (!o.args.empty()) {
        int level = -1;
        const unsigned levels = rockcat_lift_off_levels(dev);
        for (int i = 0; i < 4; ++i)
            if (o.args[0] == names[i])
                level = i;
        if (level < 0)
            fail("lift-off takes off, extra-low, low or normal");
        if (levels && !(levels >> level & 1)) {
            std::string can;
            for (int i = 0; i < 4; ++i)
                if (levels >> i & 1)
                    can += std::string(can.empty() ? "" : ", ") + names[i];
            fail(("this one only has " + can).c_str());
        }
        check(rockcat_set_lift_off(dev, level), "set lift-off distance");
    }
    int level = 0;
    check(rockcat_get_lift_off(dev, &level), "read lift-off distance");
    std::printf("Lift-off distance: %s\n", level >= 0 && level < 5 ? names[level] : "?");
    rockcat_close(dev);
    return 0;
}

int cmd_energy_saving(const options &o)
{
    rockcat_device *dev = open_device(o);
    if (!o.args.empty()) {
        if (o.args[0] != "on" && o.args[0] != "off")
            fail("energy-saving takes on or off");
        check(rockcat_set_energy_saving(dev, o.args[0] == "on"), "switch energy saving");
    }
    int on = 0;
    check(rockcat_get_energy_saving(dev, &on), "read energy saving");
    std::printf("%s\n", on ? "on" : "off");
    rockcat_close(dev);
    return 0;
}

// what a keyboard keeps for itself and not in a profile (Valo). without a name: all of it
int cmd_board(const options &o)
{
    enum how { LEVEL, MINUTES, KEYS, SWITCH };
    static const struct {
        const char *name;
        rockcat_device_setting which;
        how kind;
    } things[] = {
        {"key-light", ROCKCAT_DEVICE_KEY_LIGHT, LEVEL},     {"logo-light", ROCKCAT_DEVICE_LOGO_LIGHT, LEVEL},
        {"lcd-light", ROCKCAT_DEVICE_LCD_LIGHT, LEVEL},     {"lcd-contrast", ROCKCAT_DEVICE_LCD_CONTRAST, LEVEL},
        {"dim-after", ROCKCAT_DEVICE_DIM_AFTER, MINUTES},   {"off-after", ROCKCAT_DEVICE_OFF_AFTER, MINUTES},
        {"locked-keys", ROCKCAT_DEVICE_LOCKED_KEYS, KEYS}, {"esc-swap", ROCKCAT_DEVICE_ESC_SWAP, SWITCH},
    };
    static const char *const keys[] = {"left-win", "right-win", "menu", "caps-lock", "tab"};
    if (o.args.size() > 2)
        fail("board takes a name and a value, or nothing to show it all");
    rockcat_device *dev = open_device(o);
    bool found = false;
    for (const auto &t : things) {
        if (!o.args.empty() && o.args[0] != t.name)
            continue;
        found = true;
        if (o.args.size() == 2) {
            const std::string &v = o.args[1];
            int now = 0;
            if (t.kind == SWITCH) {
                if (v != "on" && v != "off")
                    fail("esc-swap takes on or off");
                now = v == "on";
            } else if (t.kind == MINUTES) {
                char *end = nullptr;
                const double m = std::strtod(v.c_str(), &end);
                if (end == v.c_str() || *end || !(m >= 0.1 && m <= 25.5))
                    fail("that takes minutes, 0.1 to 25.5");
                now = static_cast<int>(m * 10 + 0.5);
            } else if (t.kind == KEYS) {
                for (size_t at = 0; v != "none" && at <= v.size();) {
                    const size_t comma = std::min(v.find(',', at), v.size());
                    int bit = -1;
                    for (int i = 0; i < 5; ++i)
                        if (v.compare(at, comma - at, keys[i]) == 0)
                            bit = i;
                    if (bit < 0)
                        fail("locked-keys takes none, or some of left-win,right-win,menu,caps-lock,tab");
                    now |= 1 << bit;
                    at = comma + 1;
                }
            } else {
                const long n = parse_long(v, t.name);
                if (n < 0 || n > 5)
                    fail("%s goes from 0 to 5", t.name);
                now = static_cast<int>(n);
            }
            check(rockcat_device_set_int(dev, t.which, now), t.name);
        }
        int v = 0;
        check(rockcat_device_get_int(dev, t.which, &v), t.name);
        std::string text = t.kind == SWITCH ? (v ? "on" : "off") : std::to_string(v);
        if (t.kind == MINUTES) {
            char b[32];
            std::snprintf(b, sizeof b, "%.1f minutes", v / 10.0);
            text = b;
        } else if (t.kind == KEYS) {
            text = "";
            for (int i = 0; i < 5; ++i)
                if (v >> i & 1)
                    text += (text.empty() ? "" : ",") + std::string(keys[i]);
            if (text.empty())
                text = "none";
        }
        std::printf("%-13s %s\n", t.name, text.c_str());
    }
    if (!found)
        fail("board knows key-light, logo-light, lcd-light, lcd-contrast, dim-after, off-after, locked-keys and esc-swap");
    rockcat_close(dev);
    return 0;
}

// what a mouse keeps for itself and not in a profile
int cmd_device_int(const options &o, rockcat_device_setting which)
{
    rockcat_device *dev = open_device(o);
    const bool a_switch = which == ROCKCAT_DEVICE_CHARGE_LIGHT, off = which == ROCKCAT_DEVICE_BATTERY_WARNING;
    const char *name = a_switch ? "charge-light" : off ? "battery-warning" : "click-debounce";
    if (!o.args.empty()) {
        long v = o.args[0] == "off" && (a_switch || off) ? 0 : o.args[0] == "on" && a_switch ? 1 : -1;
        if (a_switch && v < 0)
            fail("charge-light takes on or off");
        if (v < 0)
            v = parse_long(o.args[0], name);
        check(rockcat_device_set_int(dev, which, static_cast<int>(v)), name);
    }
    int v = 0;
    check(rockcat_device_get_int(dev, which, &v), name);
    if (a_switch || (off && !v))
        std::printf("%s\n", v ? "on" : "off");
    else
        std::printf(off ? "below %d %%\n" : "%d ms\n", v);
    rockcat_close(dev);
    return 0;
}

int cmd_tuning(const options &o)
{
    static const char *const names[ROCKCAT_TUNING_COUNT] = {"fps", "profile-check", "signal-check", "frame-gap"};
    static const char *const units[ROCKCAT_TUNING_COUNT] = {"a second", "s", "s", "ms"};
    rockcat_device *dev = open_device(o);
    rockcat_device_info info;
    check(rockcat_get_info(dev, &info), "read the device info");
    rockcat_close(dev);
    if (o.args.size() == 1 || o.args.size() > 2)
        fail("tuning takes a name and a number, or nothing to show them all");
    bool found = o.args.empty();
    for (int i = 0; i < ROCKCAT_TUNING_COUNT; ++i) {
        const auto which = static_cast<rockcat_tuning>(i);
        int v = 0, min = 0, max = 0, factory = 0;
        if (!o.args.empty() && o.args[0] != names[i])
            continue;
        found = true;
        int r = rockcat_tuning_get(info.product_id, which, &v, &min, &max, &factory);
        if (r == ROCKCAT_ERR_UNSUPPORTED && o.args.empty())
            continue;
        check(r, names[i]);
        if (!o.args.empty()) {
            char *end = nullptr;
            v = static_cast<int>(std::strtol(o.args[1].c_str(), &end, 10));
            if (end == o.args[1].c_str() || *end || rockcat_tuning_set(info.product_id, which, v) != ROCKCAT_OK)
                fail((std::string(names[i]) + " goes from " + std::to_string(min) + " to " + std::to_string(max)).c_str());
        }
        std::printf("%-14s %d %s  (%d to %d, normally %d)\n", names[i], v, units[i], min, max, factory);
        if (which == ROCKCAT_TUNING_FPS && info.product_id == 0x3a56 && v > factory)
            std::printf("  careful, this fast the mute button can get slow or stop working while the pc draws\n");
    }
    if (!found)
        fail("tuning knows fps, profile-check, signal-check and frame-gap");
    return 0;
}

int cmd_signal(const options &o)
{
    rockcat_device *dev = open_device(o);
    int percent = 0;
    check(rockcat_get_signal(dev, &percent), "read the signal");
    std::printf("%d %%\n", percent);
    rockcat_close(dev);
    return 0;
}

int cmd_pair(const options &o)
{
    rockcat_device *dev = open_device(o);
    const int r = rockcat_pair(dev);
    if (r == ROCKCAT_ERR_ASLEEP)
        fail("the dongle found no mouse. slider underneath on 2.4GHz, hold the pairing button for 3 seconds, then try again");
    check(r, "pair");
    std::printf("paired\n");
    rockcat_close(dev);
    return 0;
}

int cmd_bluetooth(const options &o)
{
    static const char *const names[] = {"nobody connected", "pairing, look for the keyboard on the phone", "phone connected"};
    rockcat_device *dev = open_device(o);
    if (!o.args.empty()) {
        if (o.args[0] != "pair" && o.args[0] != "stop")
            fail("bluetooth takes pair or stop");
        check(rockcat_bluetooth_pair(dev, o.args[0] == "pair"), o.args[0] == "pair" ? "start pairing" : "stop pairing");
        // the keyboard passes it on to its bluetooth chip, that takes a moment to show
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
    }
    int state = 0;
    check(rockcat_bluetooth_get(dev, &state), "read the bluetooth state");
    std::printf("Bluetooth: %s\n", state >= 0 && state < 3 ? names[state] : "?");
    rockcat_close(dev);
    return 0;
}

int cmd_paddle(const options &o)
{
    rockcat_device *dev = open_device(o);
    std::printf("Paddle calibration\n"
                "The paddle does nothing else until this is over.\n"
                "Press Enter to start...");
    std::fflush(stdout);
    std::getchar();
    check(rockcat_paddle_calibration_start(dev), "start paddle calibration");
    static const char *const what[] = {"Take your thumb off the paddle", "Push the paddle all the way up and hold it",
                                       "Push the paddle all the way down and hold it"};
    rockcat_paddle pad{};
    int shown = -1, heard = 0;
    // a minute for all three steps
    for (int i = 0; i < 600 && pad.phase != ROCKCAT_PADDLE_DONE; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        int r = rockcat_paddle_calibration_poll(dev, &pad);
        if (r != ROCKCAT_OK) {
            rockcat_paddle_calibration_finish(dev, 0);
            check(r, "paddle calibration");
        }
        heard += pad.position >= 0;
        if (i == 30 && !heard) {
            rockcat_paddle_calibration_finish(dev, 0);
            fail("the mouse sends no paddle positions");
        }
        if (pad.phase != shown && pad.phase != ROCKCAT_PADDLE_DONE) {
            std::printf("%s%s...", shown >= 0 ? "\n" : "", what[pad.phase]);
            shown = pad.phase;
        }
        if (i % 5 == 0)
            std::printf(pad.progress ? "#" : ".");
        std::fflush(stdout);
    }
    std::printf("\n");
    if (pad.phase != ROCKCAT_PADDLE_DONE) {
        rockcat_paddle_calibration_finish(dev, 0);
        fail("paddle calibration did not finish within a minute, nothing changed");
    }
    std::printf("Rest %d, up %d, down %d. Save it? [Y/n] ", pad.rest, pad.up, pad.down);
    std::fflush(stdout);
    int c = std::getchar();
    bool save = !(c == 'n' || c == 'N');
    check(rockcat_paddle_calibration_finish(dev, save ? 1 : 0), "finish paddle calibration");
    std::printf(save ? "Saved.\n" : "Nothing changed.\n");
    rockcat_close(dev);
    return 0;
}

int cmd_engine(const options &o)
{
    rockcat_engine_mode mode = ROCKCAT_ENGINE_AUTO;
    for (size_t i = 0; i < o.args.size(); ++i) {
        if (o.args[i] == "--mode" && i + 1 < o.args.size()) {
            const std::string &m = o.args[++i];
            mode = m == "aimo" ? ROCKCAT_ENGINE_AIMO : m == "heartbeat" ? ROCKCAT_ENGINE_HEARTBEAT
                 : m == "auto" ? ROCKCAT_ENGINE_AUTO : (fail("unknown mode '%s'", m.c_str()), mode);
        } else {
            fail("unknown engine option '%s'", o.args[i].c_str());
        }
    }
    std::signal(SIGINT, on_signal);
    std::signal(SIGTERM, on_signal);
    rockcat_engine *e = nullptr;
    bool plays = false;
    // --device can be a product id or a number here like everywhere else, the engine wants the path
    std::string path = o.device ? resolve_device(o.device) : std::string();
    if (o.device) {
        rockcat_device_info infos[32];
        const int n = std::min(std::max(rockcat_enumerate(infos, 32), 0), 32);
        for (int i = 0; i < n; ++i) {
            uint16_t pid = 0;
            const rockcat_caps *caps = nullptr;
            for (int k = 0; path == infos[i].path && rockcat_model_at(k, &pid, nullptr, &caps) == ROCKCAT_OK; ++k)
                plays = plays || (pid == infos[i].product_id && switched_layers(caps));
        }
    }
    int r = rockcat_engine_start(o.device ? path.c_str() : nullptr, mode, &e);
    if (r == ROCKCAT_ERR_BUSY)
        fail("another lighting engine is already running for this device (GUI or service)");
    check(r, "start engine");
    if (plays) {
        std::printf("Playing the macro keys, Ctrl+C to stop.\n");
        std::fflush(stdout);
    } else
        std::printf("Lighting engine running (%s mode), Ctrl+C to stop.\n",
                mode == ROCKCAT_ENGINE_AUTO ? "auto" : mode == ROCKCAT_ENGINE_AIMO ? "aimo" : "heartbeat");
    int last_effect = -1, last_rendering = -1, last_error = 0;
    while (!g_interrupted) {
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
        rockcat_engine_status st;
        rockcat_engine_get_status(e, &st);
        if (st.last_error != last_error && st.last_error != ROCKCAT_OK)
            std::fprintf(stderr, "engine: %s (retrying)\n", rockcat_strerror(st.last_error));
        last_error = st.last_error;
        if (!plays && st.profile != 0xff && (st.effect != last_effect || st.rendering != last_rendering)) {
            const char *n = rockcat_effect_name(st.effect);
            std::printf("profile %d: %s - %s\n", st.profile + 1, n ? n : "unknown",
                        st.rendering ? "rendered by rockcat" : "rendered by the device");
            std::fflush(stdout);
            last_effect = st.effect;
            last_rendering = st.rendering;
        }
    }
    rockcat_engine_stop(e);
    if (!plays)
        std::printf("Lighting handed back to the device.\n");
    return 0;
}

// backup files: the format lives in the library (src/lib/backup.cpp)
int cmd_backup(const options &o)
{
    if (o.args.size() != 1)
        fail("backup needs a FILE");
    rockcat_device *dev = open_device(o);
    int n = rockcat_backup_save(dev, o.args[0].c_str());
    rockcat_close(dev);
    if (n == ROCKCAT_ERR_ACCESS)
        fail("cannot write '%s'", o.args[0].c_str());
    if (n < 0)
        die("backup", n);
    std::printf("Saved %d profiles to %s\n", n, o.args[0].c_str());
    return 0;
}

int cmd_restore(const options &o)
{
    if (o.args.size() != 1)
        fail("restore needs a FILE");
    // a file that isnt there is said before anybody talks to the device
    if (FILE *f = std::fopen(o.args[0].c_str(), "rb"))
        std::fclose(f);
    else
        fail("cannot open '%s'", o.args[0].c_str());
    rockcat_device *dev = open_device(o);
    int n = rockcat_backup_restore(dev, o.args[0].c_str(), o.profile);
    rockcat_close(dev);
    if (n == ROCKCAT_ERR_ACCESS)
        fail("cannot open '%s'", o.args[0].c_str());
    if (n == ROCKCAT_ERR_PROTOCOL)
        fail("'%s' is not a rockcat backup, or it is cut off", o.args[0].c_str());
    if (n == ROCKCAT_ERR_UNSUPPORTED)
        fail("'%s' was made with a different device, not restoring it onto this one", o.args[0].c_str());
    if (n == ROCKCAT_ERR_ARGUMENT)
        fail("'%s' has fewer profiles than that", o.args[0].c_str());
    if (n < 0)
        die("restore", n);
    std::printf("Restored %d profile%s from %s\n", n, n == 1 ? "" : "s", o.args[0].c_str());
    return 0;
}

} // namespace

int main(int argc, char **argv)
{
    g_prog = argv[0] && std::strrchr(argv[0], '/') ? std::strrchr(argv[0], '/') + 1 : "rockcat-cli";
    options o;
    std::string cmd;
    int first = 1;
    if (argc > 1 && std::strcmp(argv[1], "capture") == 0) {
        if (argc < 4)
            fail("usage: capture FILE COMMAND...");
        // the library appends, so several captures into the same file make one long recording
        setenv("ROCKCAT_CAPTURE", argv[2], 1);
        first = 3;
    }
    for (int i = first; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "-h" || a == "--help") {
            usage(stdout);
            return 0;
        } else if (a == "--version") {
            std::printf("rockcat-cli %s\n", rockcat_version());
            return 0;
        } else if (a == "-d" || a == "--device") {
            if (++i >= argc)
                fail("--device needs a path");
            o.device = argv[i];
        } else if (a == "-p" || a == "--profile") {
            if (++i >= argc)
                fail("--profile needs a number");
            long n = parse_long(argv[i], "profile");
            if (n < 1 || n > 255)
                fail("profile numbers start at 1");
            o.profile = static_cast<int>(n - 1);
        } else if (cmd.empty()) {
            cmd = a;
        } else {
            o.args.push_back(a);
        }
    }

    int rc;
    if (cmd.empty()) {
        usage(stderr);
        return 2;
    } else if (cmd == "list") rc = cmd_list();
    else if (cmd == "info") rc = cmd_info(o);
    else if (cmd == "profile") rc = cmd_profile(o);
    else if (cmd == "show") rc = cmd_show(o);
    else if (cmd == "set") rc = cmd_set(o);
    else if (cmd == "buttons") rc = cmd_buttons(o);
    else if (cmd == "bind") rc = cmd_bind(o);
    else if (cmd == "reset-buttons") rc = cmd_reset_buttons(o);
    else if (cmd == "types") rc = cmd_types(o);
    else if (cmd == "macro") rc = cmd_macro(o);
    else if (cmd == "direct") rc = cmd_direct(o);
    else if (cmd == "dump") rc = cmd_dump(o);
    else if (cmd == "backup") rc = cmd_backup(o);
    else if (cmd == "calibrate") rc = cmd_calibrate(o);
    else if (cmd == "tdcu") rc = cmd_tdcu(o);
    else if (cmd == "shift-light") rc = cmd_shift_light(o);
    else if (cmd == "lift-off") rc = cmd_lift_off(o);
    else if (cmd == "bluetooth") rc = cmd_bluetooth(o);
    else if (cmd == "energy-saving") rc = cmd_energy_saving(o);
    else if (cmd == "click-debounce") rc = cmd_device_int(o, ROCKCAT_DEVICE_CLICK_DEBOUNCE);
    else if (cmd == "battery-warning") rc = cmd_device_int(o, ROCKCAT_DEVICE_BATTERY_WARNING);
    else if (cmd == "charge-light") rc = cmd_device_int(o, ROCKCAT_DEVICE_CHARGE_LIGHT);
    else if (cmd == "board") rc = cmd_board(o);
    else if (cmd == "lcd") rc = cmd_lcd(o);
    else if (cmd == "tuning") rc = cmd_tuning(o);
    else if (cmd == "signal") rc = cmd_signal(o);
    else if (cmd == "pair") rc = cmd_pair(o);
    else if (cmd == "fx") rc = cmd_fx(o);
    else if (cmd == "paddle") rc = cmd_paddle(o);
    else if (cmd == "engine") rc = cmd_engine(o);
    else if (cmd == "restore") rc = cmd_restore(o);
    else if (cmd == "raw") rc = cmd_raw(o);
    else if (cmd == "udev-rules") rc = cmd_udev_rules();
    else {
        std::fprintf(stderr, "%s: unknown command '%s'\n\n", g_prog, cmd.c_str());
        usage(stderr);
        return 2;
    }
    rockcat_exit();
    return rc;
}
