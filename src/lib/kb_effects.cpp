// see kb_effects.h. wave, ripple and heatmap are our take on three effects Swarm had (nobody here ever saw the originals),
// fire, drip and the idle / wake animations are our own. the equalizer listens to what the computer plays

#include "internal.h"
#include "kb_effects.h"
#include "kb_font.h"
#include "kb_gif.h"
#include "kb_lua.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <functional>
#include <random>
#include <thread>

#include <dlfcn.h>

namespace {

const double PI = 3.14159265358979323846;

struct rgb {
    double r, g, b;
};
rgb mix(rgb a, rgb b, double t) { return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t}; }
rgb scaled(rgb a, double f) { return {a.r * f, a.g * f, a.b * f}; }
double clamp01(double v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
rgb from_int(int c) { return {((c >> 16) & 0xff) / 255.0, ((c >> 8) & 0xff) / 255.0, (c & 0xff) / 255.0}; }
rgb from_color(const rockcat_color &c) { return {c.r / 255.0, c.g / 255.0, c.b / 255.0}; }

rgb hue(double h)
{
    h = (h - std::floor(h)) * 6.0;
    double x = 1 - std::fabs(std::fmod(h, 2.0) - 1);
    switch (static_cast<int>(h)) {
    case 0: return {1, x, 0};
    case 1: return {x, 1, 0};
    case 2: return {0, 1, x};
    case 3: return {0, x, 1};
    case 4: return {x, 0, 1};
    default: return {1, 0, x};
    }
}

// a number between 0 and 1 for every whole number pair, always the same one
double hash2(int x, int y)
{
    unsigned h = static_cast<unsigned>(x) * 374761393u + static_cast<unsigned>(y) * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return ((h ^ (h >> 16)) & 0xffffff) / static_cast<double>(0xffffff);
}

// smooth noise, 0 to 1
double noise(double x, double y)
{
    int xi = static_cast<int>(std::floor(x)), yi = static_cast<int>(std::floor(y));
    double fx = x - xi, fy = y - yi;
    fx = fx * fx * (3 - 2 * fx);
    fy = fy * fy * (3 - 2 * fy);
    double a = hash2(xi, yi), b = hash2(xi + 1, yi), c = hash2(xi, yi + 1), d = hash2(xi + 1, yi + 1);
    return a + (b - a) * fx + (c - a) * fy + (a - b - c + d) * fx * fy;
}

/* ---- what the computer is playing ----------------------------------------- */

// the equalizer needs the sound that goes to the speakers. that comes from pulseaudio (or pipewire pretending to be it)
// through libpulse-simple, which gets loaded when the effect is first used and not before: no sound server, no library,
// no problem, the effect then just shows its base colour. nothing that gets heard is kept, only how loud each band is
constexpr int BANDS = 24, CHUNK = 1024, RATE = 44100;
// the frequencies the bars can start and end at, see "low" and "high" in EQUALIZER_OPTIONS (same order as the lists there)
const double EQ_LOW[] = {20, 30, 40, 50, 60, 80, 100, 150, 200, 300, 400, 600, 800, 1000, 1500, 2000, 3000, 4000, 6000, 8000};
const double EQ_HIGH[] = {100, 150, 200, 300, 400, 600, 800, 1000, 1500, 2000, 3000, 4000, 6000, 8000, 10000, 14000, 20000};

void fft(std::vector<double> &re, std::vector<double> &im)
{
    const size_t n = re.size();
    for (size_t i = 1, j = 0; i < n; ++i) {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1)
            j ^= bit;
        j ^= bit;
        if (i < j) {
            std::swap(re[i], re[j]);
            std::swap(im[i], im[j]);
        }
    }
    for (size_t len = 2; len <= n; len <<= 1) {
        double ang = -2 * PI / static_cast<double>(len);
        for (size_t i = 0; i < n; i += len)
            for (size_t k = 0; k < len / 2; ++k) {
                double wr = std::cos(ang * static_cast<double>(k)), wi = std::sin(ang * static_cast<double>(k));
                double xr = re[i + k + len / 2] * wr - im[i + k + len / 2] * wi, xi = re[i + k + len / 2] * wi + im[i + k + len / 2] * wr;
                re[i + k + len / 2] = re[i + k] - xr;
                im[i + k + len / 2] = im[i + k] - xi;
                re[i + k] += xr;
                im[i + k] += xi;
            }
    }
}


// what is being played, heard once for everybody: one recording of the monitor of the default output, however many
// effects listen (a keyboard, its Easy-Shift layer, a mouse, a lua script...). every bit of sound goes through one fft
// here and is then handed to each listener, which makes its own bands of it (its own frequencies, its own loudness)
struct listener;

struct audio_source {
    std::mutex lock;          // the list of listeners
    std::vector<listener *> ears;
    std::thread worker;
    std::atomic<bool> stop{false};
    std::atomic<bool> works{false};

    static audio_source &get()
    {
        static audio_source one;
        return one;
    }
    void join(listener *l);
    void leave(listener *l);
    void run();
    ~audio_source()
    {
        stop = true;
        if (worker.joinable())
            worker.join();
    }
};

// the quietest sound that counts (dBFS), the same for every effect: below it its silence. without that the bars make
// something of the hiss of an idle sound card, because their loudness sets itself to whatever is loudest lately
int quietest_db()
{
    static std::atomic<long long> stamp{-1};
    static std::atomic<int> db{-60};
    const long long now = config_stamp(0);
    if (now != stamp.exchange(now)) {
        const std::string v = config_get(0, 0, "audio_min_db");
        db = v.empty() ? -60 : std::min(-10, std::max(-100, static_cast<int>(std::strtol(v.c_str(), nullptr, 10))));
    }
    return db;
}

struct listener {
    std::atomic<bool> works{false};
    // what to listen for, whoever draws may change these any time: the bars spread from low to high (Hz), and tilt is
    // how much more every band counts than the one below it (on the 50 Hz to 14 kHz scale, wherever the bars sit on it)
    std::atomic<double> low{50}, high{14000}, tilt{0.18};
    // what counts as full and as nothing. adjust: the loudest thing lately is full, forgets is how many seconds it takes to get over
    // that, and depth how much of what never stops playing gets taken off at the bottom (0 to 1). without adjust full is always FULL.
    // fit_loud does the same to loud, a lua script (which never sets any of these) gets that one as it is
    std::atomic<bool> adjust{true}, fit_loud{false};
    std::atomic<double> forgets{4.6}, depth{0};
    std::mutex lock;
    double band[BANDS] = {}; // how loud each band was at its loudest since somebody last took them
    double loud = 0;
    bool taken = true;       // somebody took them, the next chunk starts over
    unsigned chunks = 0;     // counts up with every bit of sound that got looked at
    bool joined = false;
    // (only touched from the thread of the audio source)
    // a loud song that uses all there is gets about this far in its loudest band, and this far as a whole
    static constexpr double FULL = 60, FULL_RMS = 1 / 6.0;
    struct span {
        double top = 0, bottom = 0;
        // up at once and down slowly for the top, the other way around for the bottom. keep is what is left of it after one chunk
        void see_top(double v, double keep) { top = std::max(v, top * keep); }
        void see_bottom(double v, double keep, bool silent)
        {
            // a pause says nothing about how quiet the music gets
            if (silent)
                bottom *= keep;
            else
                bottom += (v - bottom) * (v < bottom ? 0.5 : 1 - keep);
        }
    };
    span whole, each[BANDS];
    double peak = 1e-3, had_low = 0, had_high = 0;

    static double fit(double v, double top, double bottom) { return clamp01((v - bottom) / std::max(top - bottom, 1e-6)); }

    // one chunk of sound: its spectrum (CHUNK / 2 steps), how loud it was (root of the mean square, 0 to 1) and whether
    // that is under the quietest that counts
    void feed(const std::vector<double> &mag, double rms, bool silent)
    {
        // how loud it is at a frequency that sits between two of the steps the fft has (43 Hz apart). there is
        // nothing below the first step, so everything under 43 Hz counts as that one
        auto at = [&](double step) {
            step = std::min(std::max(step, 1.0), CHUNK / 2 - 1.0);
            size_t i = static_cast<size_t>(step), j = std::min<size_t>(i + 1, CHUNK / 2 - 1);
            return mag[i] + (mag[j] - mag[i]) * (step - static_cast<double>(i));
        };
        // bands from low to high (50 Hz to 14 kHz unless told otherwise), each as wide again as the one before by
        // the same factor (the way ears hear it). the top stays clear of the bottom, whatever was asked for
        const double low_hz = low, high_hz = std::max<double>(high, low_hz * 1.25), lift = tilt;
        double now[BANDS];
        double top = 0;
        for (int b = 0; b < BANDS; ++b) {
            double lo = low_hz * std::pow(high_hz / low_hz, b / static_cast<double>(BANDS)),
                   hi = low_hz * std::pow(high_hz / low_hz, (b + 1) / static_cast<double>(BANDS));
            // the loudest thing in the band: its two ends and every step of the fft in between. a band narrower
            // than a step still gets a value of its own that way, so a narrow range does not come out as blocks
            double from = lo * CHUNK / RATE, to = hi * CHUNK / RATE;
            double m = std::max(at(from), at(to));
            for (int i = std::max(1, static_cast<int>(std::ceil(from))); i <= to && i < CHUNK / 2; ++i)
                m = std::max(m, mag[static_cast<size_t>(i)]);
            // high bands carry less energy, lift them so the right half of the board has something to do. how
            // much goes by where the band sits between 50 Hz and 14 kHz, not by which bar it ends up as
            double place = BANDS * std::log(lo / 50) / std::log(280.0);
            now[b] = silent ? 0 : m * std::max(0.1, 1 + place * lift);
            top = std::max(top, now[b]);
        }
        // loudness sets itself: the loudest thing lately in what is being listened to is "full", and that slowly
        // forgets. what every band has going on all the time is its "nothing", so its the beat that shows and not the wall of sound
        // behind it. another range starts over, it has nothing to do with how loud the old one was
        if (low_hz != had_low || high_hz != had_high) {
            peak = 1e-3;
            for (span &e : each)
                e = span{};
        }
        had_low = low_hz;
        had_high = high_hz;
        const double keep = std::exp(-(CHUNK / static_cast<double>(RATE)) / std::max(0.05, forgets.load()));
        const bool adjusts = adjust;
        // (never all of it: a tone that just stays on would be its own bottom, and go dark)
        const double off = adjusts ? 0.95 * clamp01(depth) : 0;
        peak = std::max({top, peak * keep, 1e-3});
        whole.see_top(rms, keep);
        whole.see_bottom(rms, keep, silent);
        for (int b = 0; b < BANDS; ++b)
            each[b].see_bottom(now[b], keep, silent);
        const double full = adjusts ? peak : FULL;
        double all = clamp01(rms / FULL_RMS);
        if (adjusts && fit_loud)
            all = fit(rms, std::max(whole.top, 1e-4), off * whole.bottom);
        std::lock_guard<std::mutex> g(lock);
        // as heard, nothing smoothed in here: how lazy or jumpy the bars are is for whoever draws them to say. the
        // loudest value since the last look is kept, so a short hit between two frames does not get lost
        for (int b = 0; b < BANDS; ++b) {
            double v = fit(now[b], full, std::min(full, each[b].bottom) * off);
            band[b] = taken ? v : std::max(band[b], v);
        }
        taken = false;
        ++chunks;
        loud = loud * 0.7 + (silent ? 0.0 : all) * 0.3;
    }

    void start()
    {
        if (!joined) {
            joined = true;
            audio_source::get().join(this);
        }
    }
    ~listener()
    {
        if (joined)
            audio_source::get().leave(this);
    }
};

void audio_source::join(listener *l)
{
    std::lock_guard<std::mutex> g(lock);
    ears.push_back(l);
    l->works = works.load();
    if (!worker.joinable()) {
        stop = false;
        worker = std::thread([this] { run(); });
    }
}

void audio_source::leave(listener *l)
{
    std::thread done;
    {
        std::lock_guard<std::mutex> g(lock);
        ears.erase(std::remove(ears.begin(), ears.end(), l), ears.end());
        // nobody listens any more: the recording stops, nothing is heard for nobody
        if (ears.empty() && worker.joinable()) {
            stop = true;
            done = std::move(worker);
        }
    }
    if (done.joinable())
        done.join();
}

void audio_source::run()
{
    struct sample_spec {
        int format;
        uint32_t rate;
        uint8_t channels;
    } spec{3 /* signed 16 bit little endian */, RATE, 1};
    struct buffer_attr {
        uint32_t maxlength, tlength, prebuf, minreq, fragsize;
    } attr{static_cast<uint32_t>(-1), static_cast<uint32_t>(-1), static_cast<uint32_t>(-1), static_cast<uint32_t>(-1), CHUNK * 2};
    void *lib = dlopen("libpulse-simple.so.0", RTLD_NOW);
    if (!lib)
        return;
    auto pa_new = reinterpret_cast<void *(*)(const char *, const char *, int, const char *, const char *, const void *, const void *, const void *, int *)>(dlsym(lib, "pa_simple_new"));
    auto pa_read = reinterpret_cast<int (*)(void *, void *, size_t, int *)>(dlsym(lib, "pa_simple_read"));
    auto pa_free = reinterpret_cast<void (*)(void *)>(dlsym(lib, "pa_simple_free"));
    void *pa = nullptr;
    if (pa_new && pa_read && pa_free)
        // 2 = record. the "monitor" of the default output is what is being played
        pa = pa_new(nullptr, "rockcat-swarm", 2, "@DEFAULT_MONITOR@", "lighting effects", &spec, nullptr, &attr, nullptr);
    if (!pa) {
        dlclose(lib);
        return;
    }
    auto tell = [&](bool w) {
        works = w;
        std::lock_guard<std::mutex> g(lock);
        for (listener *l : ears)
            l->works = w;
    };
    tell(true);
    std::vector<int16_t> pcm(CHUNK);
    std::vector<double> re(CHUNK), im(CHUNK);
    std::vector<double> mag(CHUNK / 2);
    while (!stop) {
        if (pa_read(pa, pcm.data(), CHUNK * sizeof(int16_t), nullptr) < 0)
            break;
        double sum = 0;
        for (int i = 0; i < CHUNK; ++i) {
            double v = pcm[static_cast<size_t>(i)] / 32768.0;
            sum += v * v;
            re[static_cast<size_t>(i)] = v * (0.5 - 0.5 * std::cos(2 * PI * i / (CHUNK - 1)));
            im[static_cast<size_t>(i)] = 0;
        }
        fft(re, im);
        for (int i = 0; i < CHUNK / 2; ++i)
            mag[static_cast<size_t>(i)] = std::hypot(re[static_cast<size_t>(i)], im[static_cast<size_t>(i)]);
        const double rms = std::sqrt(sum / CHUNK);
        const bool silent = 20 * std::log10(std::max(rms, 1e-9)) < quietest_db();
        std::lock_guard<std::mutex> g(lock);
        for (listener *l : ears)
            l->feed(mag, rms, silent);
    }
    pa_free(pa);
    dlclose(lib);
    tell(false);
}

/* ---- the settings ---------------------------------------------------------- */

using R = rockcat_effect_option;

const R WAVE_OPTIONS[] = {
    {"speed", "Speed", ROCKCAT_OPTION_RANGE, 1, 80, 8, nullptr},
    {"width", "Stretch", ROCKCAT_OPTION_RANGE, 1, 12, 5, nullptr},
    {"direction", "Runs", ROCKCAT_OPTION_CHOICE, 0, 0, 0, "Across, at an angle|Out from the middle|Into the middle"},
    {"angle", "Angle (0 = right, 90 = down)", ROCKCAT_OPTION_RANGE, 0, 359, 0, nullptr},
    // where "the middle" is for the two directions that have one. the middle of the keys is not always where it looks
    // like the middle (a numpad on one side, the hands on the other)
    {"centre_x", "Middle, left to right", ROCKCAT_OPTION_RANGE, 0, 100, 50, nullptr},
    {"centre_y", "Middle, top to bottom", ROCKCAT_OPTION_RANGE, 0, 100, 50, nullptr},
    {"colours", "Colours", ROCKCAT_OPTION_CHOICE, 0, 0, 0, "Rainbow|Two of my own|Three of my own|Key colours, brightness waves"},
    {"min_level", "Lowest brightness", ROCKCAT_OPTION_RANGE, 0, 100, 15, nullptr},
    {"colour1", "Colour 1", ROCKCAT_OPTION_COLOR, 0, 0, 0xff0000, nullptr},
    {"colour2", "Colour 2", ROCKCAT_OPTION_COLOR, 0, 0, 0x0030ff, nullptr},
    {"colour3", "Colour 3", ROCKCAT_OPTION_COLOR, 0, 0, 0x00ff60, nullptr},
};
const R RIPPLE_OPTIONS[] = {
    {"base", "Base", ROCKCAT_OPTION_CHOICE, 0, 0, 0, "Key colours|One colour"},
    {"base_colour", "Base colour", ROCKCAT_OPTION_COLOR, 0, 0, 0x001a40, nullptr},
    {"base_level", "Base brightness", ROCKCAT_OPTION_RANGE, 0, 100, 18, nullptr},
    {"ring", "Ripple", ROCKCAT_OPTION_CHOICE, 0, 0, 0, "One colour|Key colours, brighter|Rainbow"},
    {"ring_colour", "Ripple colour", ROCKCAT_OPTION_COLOR, 0, 0, 0xffffff, nullptr},
    {"ring_level", "Ripple brightness", ROCKCAT_OPTION_RANGE, 0, 100, 100, nullptr},
    {"speed", "Speed", ROCKCAT_OPTION_RANGE, 1, 30, 10, nullptr},
    {"width", "Ring width", ROCKCAT_OPTION_RANGE, 1, 12, 3, nullptr},
};
const R HEATMAP_OPTIONS[] = {
    {"base", "Cold keys", ROCKCAT_OPTION_CHOICE, 0, 0, 1, "Key colours|One colour"},
    {"base_colour", "Cold colour", ROCKCAT_OPTION_COLOR, 0, 0, 0x000038, nullptr},
    {"base_level", "Cold brightness", ROCKCAT_OPTION_RANGE, 0, 100, 100, nullptr},
    {"cool", "Seconds to cool down", ROCKCAT_OPTION_RANGE, 2, 120, 14, nullptr},
    {"presses", "Presses until red hot", ROCKCAT_OPTION_RANGE, 1, 30, 6, nullptr},
};
const R FIRE_OPTIONS[] = {
    {"speed", "Speed", ROCKCAT_OPTION_RANGE, 1, 80, 10, nullptr},
    {"height", "Height", ROCKCAT_OPTION_RANGE, 1, 12, 7, nullptr},
    {"colours", "Flames", ROCKCAT_OPTION_CHOICE, 0, 0, 0, "Fire|Gas flame|Poison green|Purple|My own colour"},
    {"colour", "My own colour", ROCKCAT_OPTION_COLOR, 0, 0, 0xff2000, nullptr},
    {"base", "Where nothing burns", ROCKCAT_OPTION_CHOICE, 0, 0, 1, "Key colours|One colour"},
    {"base_colour", "Background colour", ROCKCAT_OPTION_COLOR, 0, 0, 0x000000, nullptr},
    {"base_level", "Background brightness", ROCKCAT_OPTION_RANGE, 0, 100, 40, nullptr},
    {"sparks", "Key presses throw sparks", ROCKCAT_OPTION_TOGGLE, 0, 1, 1, nullptr},
};
const R DRIP_OPTIONS[] = {
    {"drop_colour", "Drop colour", ROCKCAT_OPTION_COLOR, 0, 0, 0x30a0ff, nullptr},
    {"pool_colour", "Pool colour", ROCKCAT_OPTION_COLOR, 0, 0, 0x0040ff, nullptr},
    {"base", "Background", ROCKCAT_OPTION_CHOICE, 0, 0, 1, "Key colours|One colour"},
    {"base_colour", "Background colour", ROCKCAT_OPTION_COLOR, 0, 0, 0x000820, nullptr},
    {"base_level", "Background brightness", ROCKCAT_OPTION_RANGE, 0, 100, 60, nullptr},
    {"mode", "A held key", ROCKCAT_OPTION_CHOICE, 0, 0, 0, "Drops once|Keeps dripping"},
    {"speed", "Speed", ROCKCAT_OPTION_RANGE, 1, 30, 10, nullptr},
    {"drain", "Pool drains (0 = never)", ROCKCAT_OPTION_RANGE, 0, 30, 8, nullptr},
};
// the range the volume gets fitted into, the same three for everything with an equalizer
#define EQ_ADJUST                                                                                                        \
    {"auto", "Adjusts to how loud it is", ROCKCAT_OPTION_TOGGLE, 0, 1, 0, nullptr},                                      \
        {"adapt", "Adjusts how fast (1 = a minute, 20 = half a second)", ROCKCAT_OPTION_RANGE, 1, 20, 15, nullptr},     \
        {"depth", "Contrast (0 = as played, 100 = only what changes)", ROCKCAT_OPTION_RANGE, 0, 100, 25, nullptr}
const R EQUALIZER_OPTIONS[] = {
    {"style", "Style", ROCKCAT_OPTION_CHOICE, 0, 0, 0, "Bars|Bars in rainbow colours|Volume only"},
    {"flip", "Bars hang from the top", ROCKCAT_OPTION_TOGGLE, 0, 1, 0, nullptr},
    {"bar_colour", "Bar colour", ROCKCAT_OPTION_COLOR, 0, 0, 0x00ff40, nullptr},
    {"peak_colour", "Top of the bars", ROCKCAT_OPTION_COLOR, 0, 0, 0xff2000, nullptr},
    {"base", "Background", ROCKCAT_OPTION_CHOICE, 0, 0, 1, "Key colours|One colour"},
    {"base_colour", "Background colour", ROCKCAT_OPTION_COLOR, 0, 0, 0x000010, nullptr},
    {"base_level", "Background brightness", ROCKCAT_OPTION_RANGE, 0, 100, 40, nullptr},
    {"follow", "Brightness follows the volume", ROCKCAT_OPTION_TOGGLE, 0, 1, 0, nullptr},
    {"gain", "Sensitivity", ROCKCAT_OPTION_RANGE, 1, 30, 10, nullptr},
    EQ_ADJUST,
    // which part of what is playing the bars show, left to right. the lists are EQ_LOW and EQ_HIGH
    {"low", "Lowest frequency", ROCKCAT_OPTION_CHOICE, 0, 0, 3,
     "20 Hz|30 Hz|40 Hz|50 Hz|60 Hz|80 Hz|100 Hz|150 Hz|200 Hz|300 Hz|400 Hz|600 Hz|800 Hz|1 kHz|1.5 kHz|2 kHz|3 kHz|4 kHz|6 kHz|8 kHz"},
    {"high", "Highest frequency", ROCKCAT_OPTION_CHOICE, 0, 0, 15,
     "100 Hz|150 Hz|200 Hz|300 Hz|400 Hz|600 Hz|800 Hz|1 kHz|1.5 kHz|2 kHz|3 kHz|4 kHz|6 kHz|8 kHz|10 kHz|14 kHz|20 kHz"},
    {"tilt", "Highs over lows (0 = as played)", ROCKCAT_OPTION_RANGE, 0, 40, 18, nullptr},
    {"react", "Reacts (1 = lazy, 20 = jumpy)", ROCKCAT_OPTION_RANGE, 1, 20, 11, nullptr},
    {"sharp", "Bars (0 = soft hills, 20 = pointy)", ROCKCAT_OPTION_RANGE, 0, 20, 15, nullptr},
    {"fade", "Fade (0 = none, 20 = a second)", ROCKCAT_OPTION_RANGE, 0, 20, 0, nullptr},
    // "Volume only": the whole board shows how loud it is, the way a mouse does (see MOUSE_EQ_*). keys of their own
    // (v_ and not m_), so a mouse and a keyboard can each have their own choices and defaults
    {"v_style", "Volume only: shows it as", ROCKCAT_OPTION_CHOICE, 0, 0, 2, "Brightness|Colour fade|Both|One bar, bottom to top"},
    {"v_flip", "Volume only: bar hangs from the top", ROCKCAT_OPTION_TOGGLE, 0, 1, 0, nullptr},
    {"v_fade", "Volume only: fade (0 = none, 20 = a second)", ROCKCAT_OPTION_RANGE, 0, 20, 3, nullptr},
    {"v_quiet", "Volume only: colour when quiet", ROCKCAT_OPTION_COLOR, 0, 0, 0x00ff40, nullptr},
    {"v_loud", "Volume only: colour when loud", ROCKCAT_OPTION_COLOR, 0, 0, 0xff2000, nullptr},
    {"v_floor", "Volume only: brightness when silent", ROCKCAT_OPTION_RANGE, 0, 100, 10, nullptr},
    {"v_rainbow", "Volume only: rainbow", ROCKCAT_OPTION_TOGGLE, 0, 1, 0, nullptr},
    {"v_hue", "Volume only: rainbow starts at (degrees)", ROCKCAT_OPTION_RANGE, 0, 359, 120, nullptr},
    {"v_range", "Volume only: rainbow goes as far as (degrees)", ROCKCAT_OPTION_RANGE, 30, 360, 240, nullptr},
    {"v_reverse", "Volume only: rainbow the other way around", ROCKCAT_OPTION_TOGGLE, 0, 1, 0, nullptr},
    {"v_rainbow_way", "Volume only: rainbow as", ROCKCAT_OPTION_CHOICE, 0, 0, 0, "Fade: the whole board one colour|Spread: bottom to top"},
};
// the equalizer on a mouse: a couple of lights are no place for bars, they show how loud the chosen frequencies are.
// the meter only where there are enough lights to make one (see rockcat_effect_options_for)
// how long the light takes to follow the music (or a light to go on and off as a bar passes it), so it does not
// flicker. 0 = at once, 20 = a second
#define MOUSE_EQ_FADE {"m_fade", "Fade (0 = none, 20 = a second)", ROCKCAT_OPTION_RANGE, 0, 20, 3, nullptr}
// rainbow: in place of quiet and loud colour the volume walks around the colour wheel, starting at a colour of its own
// (in degrees: 0 red, 120 green, 240 blue) and going as far as range says, 360 = once around
#define MOUSE_EQ_RAINBOW                                                                                                 \
    {"m_rainbow", "Rainbow", ROCKCAT_OPTION_TOGGLE, 0, 1, 0, nullptr},                                                  \
        {"m_hue", "Rainbow starts at (degrees)", ROCKCAT_OPTION_RANGE, 0, 359, 120, nullptr},                           \
        {"m_range", "Rainbow goes as far as (degrees)", ROCKCAT_OPTION_RANGE, 30, 360, 240, nullptr},                 \
        {"m_reverse", "Rainbow the other way around", ROCKCAT_OPTION_TOGGLE, 0, 1, 0, nullptr}
#define MOUSE_EQ_COMMON                                                                                                  \
    {"m_quiet", "Colour when quiet", ROCKCAT_OPTION_COLOR, 0, 0, 0x00ff40, nullptr},                                    \
        {"m_loud", "Colour when loud", ROCKCAT_OPTION_COLOR, 0, 0, 0xff2000, nullptr},                                  \
        {"m_floor", "Brightness when silent", ROCKCAT_OPTION_RANGE, 0, 100, 10, nullptr},                               \
        {"gain", "Sensitivity", ROCKCAT_OPTION_RANGE, 1, 30, 10, nullptr},                                              \
        EQ_ADJUST,                                                                                                      \
        {"low", "Lowest frequency", ROCKCAT_OPTION_CHOICE, 0, 0, 3,                                                     \
         "20 Hz|30 Hz|40 Hz|50 Hz|60 Hz|80 Hz|100 Hz|150 Hz|200 Hz|300 Hz|400 Hz|600 Hz|800 Hz|1 kHz|1.5 kHz|2 kHz|3 kHz|4 kHz|6 kHz|8 kHz"}, \
        {"high", "Highest frequency", ROCKCAT_OPTION_CHOICE, 0, 0, 15,                                                  \
         "100 Hz|150 Hz|200 Hz|300 Hz|400 Hz|600 Hz|800 Hz|1 kHz|1.5 kHz|2 kHz|3 kHz|4 kHz|6 kHz|8 kHz|10 kHz|14 kHz|20 kHz"}, \
        {"react", "Reacts (1 = lazy, 20 = jumpy)", ROCKCAT_OPTION_RANGE, 1, 20, 11, nullptr}
const R MOUSE_EQ_FEW[] = {
    {"m_style", "Shows the volume as", ROCKCAT_OPTION_CHOICE, 0, 0, 2, "Brightness|Colour fade|Both"},
    MOUSE_EQ_FADE,
    MOUSE_EQ_RAINBOW,
    MOUSE_EQ_COMMON,
};
const R MOUSE_EQ_MANY[] = {
    {"m_style", "Shows the volume as", ROCKCAT_OPTION_CHOICE, 0, 0, 3, "Brightness|Colour fade|Both|One bar, back to front|Two bars, lows left and highs right"},
    {"m_flip", "Bars the other way around, front to back", ROCKCAT_OPTION_TOGGLE, 0, 1, 0, nullptr},
    MOUSE_EQ_FADE,
    MOUSE_EQ_RAINBOW,
    // with enough lights the rainbow can also lie along the mouse: the back has the colour of the volume, the front the
    // ones further around the wheel
    {"m_rainbow_way", "Rainbow as", ROCKCAT_OPTION_CHOICE, 0, 0, 0, "Fade: all lights one colour|Spread: back to front"},
    MOUSE_EQ_COMMON,
};
// a keyboard with a few big lights (Skeltr): the same, but the bars are made of the lights at its sides, and the one under
// the keys can stay out of it
const R ZONES_EQ[] = {
    {"m_style", "Shows the volume as", ROCKCAT_OPTION_CHOICE, 0, 0, 3, "Brightness|Colour fade|Both|One bar, bottom to top|Two bars, lows left and highs right"},
    {"m_flip", "Bars hang from the top", ROCKCAT_OPTION_TOGGLE, 0, 1, 0, nullptr},
    {"m_keys", "Light under the keys", ROCKCAT_OPTION_CHOICE, 0, 0, 0, "Follows the music|Keeps its own colour|Off"},
    // how far the lights on top of each other are apart on the way up: 0 = they fill up together, 50 = the upper one starts
    // when the lower one is full, above that there is a gap and the upper one is for the loud hits only
    {"m_split", "Distance bottom to top (0 = none)", ROCKCAT_OPTION_RANGE, 0, 100, 50, nullptr},
    MOUSE_EQ_FADE,
    MOUSE_EQ_RAINBOW,
    {"m_rainbow_way", "Rainbow as", ROCKCAT_OPTION_CHOICE, 0, 0, 0, "Fade: all lights one colour|Spread: bottom to top"},
    MOUSE_EQ_COMMON,
};
// strips side by side (Horde AIMO): enough of them to give each its own part of what is heard. the numbers of the styles mean the same
// as above as far as they can, so the default is the one with the bars here too
const R STRIPS_EQ[] = {
    {"m_style", "Shows the volume as", ROCKCAT_OPTION_CHOICE, 0, 0, 3, "Brightness|Colour fade|Both|Every strip its own frequencies, lows left and highs right|Two bars from the middle to the sides, lows left and highs right"},
    // (every strip by itself has no way to go, there it swaps lows and highs)
    {"m_flip", "The other way around", ROCKCAT_OPTION_TOGGLE, 0, 1, 0, nullptr},
    MOUSE_EQ_FADE,
    MOUSE_EQ_RAINBOW,
    {"m_rainbow_way", "Rainbow as", ROCKCAT_OPTION_CHOICE, 0, 0, 0, "Fade: all lights one colour|Spread: left to right"},
    MOUSE_EQ_COMMON,
};
#undef MOUSE_EQ_COMMON
#undef MOUSE_EQ_FADE
#undef MOUSE_EQ_RAINBOW
const R FLOW_OPTIONS[] = {
    {"speed", "Speed", ROCKCAT_OPTION_RANGE, 1, 30, 6, nullptr},
    {"level", "Brightness", ROCKCAT_OPTION_RANGE, 5, 100, 100, nullptr},
};
const R LASER_OPTIONS[] = {
    {"beam", "Beam", ROCKCAT_OPTION_CHOICE, 0, 0, 0, "One colour|Key colours, brighter|Rainbow"},
    {"beam_colour", "Beam colour", ROCKCAT_OPTION_COLOR, 0, 0, 0xff1020, nullptr},
    {"speed", "Speed", ROCKCAT_OPTION_RANGE, 1, 30, 10, nullptr},
    {"length", "Tail", ROCKCAT_OPTION_RANGE, 1, 12, 5, nullptr},
    {"ways", "Shoots", ROCKCAT_OPTION_CHOICE, 0, 0, 0, "Both ways|To the right|To the left"},
    {"base", "Background", ROCKCAT_OPTION_CHOICE, 0, 0, 0, "Key colours|One colour"},
    {"base_colour", "Background colour", ROCKCAT_OPTION_COLOR, 0, 0, 0x100000, nullptr},
    {"base_level", "Background brightness", ROCKCAT_OPTION_RANGE, 0, 100, 20, nullptr},
};
const R FERRO_OPTIONS[] = {
    {"fluid_colour", "Fluid colour", ROCKCAT_OPTION_COLOR, 0, 0, 0x9020ff, nullptr},
    {"shine", "Shine on the spikes", ROCKCAT_OPTION_RANGE, 0, 100, 60, nullptr},
    {"amount", "Amount", ROCKCAT_OPTION_RANGE, 3, 24, 12, nullptr},
    {"pull", "Magnet strength", ROCKCAT_OPTION_RANGE, 1, 20, 10, nullptr},
    {"thick", "Thickness (1 = sloshes, 20 = like tar)", ROCKCAT_OPTION_RANGE, 1, 20, 5, nullptr},
    {"spikes", "Spikes", ROCKCAT_OPTION_RANGE, 0, 12, 7, nullptr},
    {"speed", "Speed", ROCKCAT_OPTION_RANGE, 1, 30, 10, nullptr},
    {"rest", "With no key held", ROCKCAT_OPTION_CHOICE, 0, 0, 0, "Sinks to the bottom|Stays where it is"},
    {"base", "Background", ROCKCAT_OPTION_CHOICE, 0, 0, 1, "Key colours|One colour"},
    {"base_colour", "Background colour", ROCKCAT_OPTION_COLOR, 0, 0, 0x101018, nullptr},
    {"base_level", "Background brightness", ROCKCAT_OPTION_RANGE, 0, 100, 60, nullptr},
};
const R SPOT_OPTIONS[] = {
    {"amount", "Spotlights", ROCKCAT_OPTION_RANGE, 1, 8, 3, nullptr},
    {"size", "Size", ROCKCAT_OPTION_RANGE, 1, 12, 5, nullptr},
    {"spot_colour", "Light", ROCKCAT_OPTION_CHOICE, 0, 0, 0, "One colour|Each its own colour|Key colours, brighter"},
    {"colour", "Light colour", ROCKCAT_OPTION_COLOR, 0, 0, 0xfff0c0, nullptr},
    {"shine", "Hot middle", ROCKCAT_OPTION_RANGE, 0, 100, 45, nullptr},
    {"speed", "Speed", ROCKCAT_OPTION_RANGE, 1, 30, 10, nullptr},
    // (hide came last and is what it is until somebody picks: the numbers of the other three are in peoples settings)
    {"rest", "With no key held", ROCKCAT_OPTION_CHOICE, 0, 0, 3, "Turn off|Wander around|Stay where they are|Hide beyond the edge"},
    {"base", "Background", ROCKCAT_OPTION_CHOICE, 0, 0, 0, "Key colours|One colour"},
    {"base_colour", "Background colour", ROCKCAT_OPTION_COLOR, 0, 0, 0x101018, nullptr},
    {"base_level", "Background brightness", ROCKCAT_OPTION_RANGE, 0, 100, 15, nullptr},
};
const R STROBE_OPTIONS[] = {
    {"colour1", "Colour 1", ROCKCAT_OPTION_COLOR, 0, 0, 0xffffff, nullptr},
    {"colour2", "Colour 2", ROCKCAT_OPTION_COLOR, 0, 0, 0x000000, nullptr},
    // (starts out slow on purpose, nobody should get the rave by just picking the effect)
    {"rate", "Flashes a second (more than 3 can trigger seizures)", ROCKCAT_OPTION_RANGE, 1, 50, 2, nullptr},
};
const R BANNER_OPTIONS[] = {
    {"text", "Text", ROCKCAT_OPTION_TEXT, 0, 0, 0, "ROCKCAT SWARM"},
    {"move", "Moves", ROCKCAT_OPTION_CHOICE, 0, 0, 0, "Runs through|Back and forth|Word by word"},
    {"speed", "Speed", ROCKCAT_OPTION_RANGE, 1, 40, 10, nullptr},
    {"random", "Another angle every time", ROCKCAT_OPTION_TOGGLE, 0, 1, 0, nullptr},
    {"angle", "Reads towards (0 = right, 90 = down)", ROCKCAT_OPTION_RANGE, 0, 359, 0, nullptr},
    {"turn", "Letters turn with the line (quarter turns)", ROCKCAT_OPTION_TOGGLE, 0, 1, 0, nullptr},
    {"style", "Letters", ROCKCAT_OPTION_CHOICE, 0, 0, 0, "Keep still|Bounce|Ride a wave|Shake|Pulse|Turn like coins|Rock as one line"},
    {"strength", "How wild", ROCKCAT_OPTION_RANGE, 1, 20, 8, nullptr},
    {"font", "Font", ROCKCAT_OPTION_CHOICE, 0, 0, 0, "Tiny, 4 rows|Taller, 5 rows"},
    {"top", "Top row of the text (0 = F keys)", ROCKCAT_OPTION_RANGE, 0, 5, 1, nullptr},
    {"colours", "Colours", ROCKCAT_OPTION_CHOICE, 0, 0, 0, "One colour|Two colours, taking turns|Rainbow|Key colours, brighter"},
    {"colour", "Text colour", ROCKCAT_OPTION_COLOR, 0, 0, 0xffffff, nullptr},
    {"colour2", "Second colour", ROCKCAT_OPTION_COLOR, 0, 0, 0xff0040, nullptr},
    {"base", "Background", ROCKCAT_OPTION_CHOICE, 0, 0, 1, "Key colours|One colour"},
    {"base_colour", "Background colour", ROCKCAT_OPTION_COLOR, 0, 0, 0x000000, nullptr},
    {"base_level", "Background brightness", ROCKCAT_OPTION_RANGE, 0, 100, 15, nullptr},
};
const R WATER_OPTIONS[] = {
    {"water_colour", "Water colour", ROCKCAT_OPTION_COLOR, 0, 0, 0x0050ff, nullptr},
    {"foam_colour", "Foam colour", ROCKCAT_OPTION_COLOR, 0, 0, 0xc0f0ff, nullptr},
    {"level", "How full", ROCKCAT_OPTION_RANGE, 10, 90, 45, nullptr},
    {"rock", "Rocked by itself (0 = not at all)", ROCKCAT_OPTION_RANGE, 0, 20, 7, nullptr},
    {"typing", "Typing shakes it (0 = not at all)", ROCKCAT_OPTION_RANGE, 0, 20, 10, nullptr},
    {"speed", "Speed", ROCKCAT_OPTION_RANGE, 1, 30, 10, nullptr},
    {"calm", "Settles (1 = slowly)", ROCKCAT_OPTION_RANGE, 1, 20, 5, nullptr},
    {"base", "Above the water", ROCKCAT_OPTION_CHOICE, 0, 0, 1, "Key colours|One colour"},
    {"base_colour", "Colour above the water", ROCKCAT_OPTION_COLOR, 0, 0, 0x000010, nullptr},
    {"base_level", "Brightness above the water", ROCKCAT_OPTION_RANGE, 0, 100, 60, nullptr},
};
const R RAIN_OPTIONS[] = {
    {"style", "Falls", ROCKCAT_OPTION_CHOICE, 0, 0, 0, "Rain|Snow"},
    {"drop_colour", "Colour", ROCKCAT_OPTION_COLOR, 0, 0, 0x60b0ff, nullptr},
    {"amount", "How much", ROCKCAT_OPTION_RANGE, 1, 30, 10, nullptr},
    {"speed", "Speed", ROCKCAT_OPTION_RANGE, 1, 30, 10, nullptr},
    {"wind", "Wind (10 = none)", ROCKCAT_OPTION_RANGE, 0, 20, 10, nullptr},
    {"storm", "Lightning now and then (rain)", ROCKCAT_OPTION_TOGGLE, 0, 1, 0, nullptr},
    {"settle", "Snow stays lying for a while", ROCKCAT_OPTION_TOGGLE, 0, 1, 1, nullptr},
    {"base", "Background", ROCKCAT_OPTION_CHOICE, 0, 0, 1, "Key colours|One colour"},
    {"base_colour", "Background colour", ROCKCAT_OPTION_COLOR, 0, 0, 0x000418, nullptr},
    {"base_level", "Background brightness", ROCKCAT_OPTION_RANGE, 0, 100, 60, nullptr},
};
const R CRT_OPTIONS[] = {
    {"colours", "Glows in", ROCKCAT_OPTION_CHOICE, 0, 0, 0, "Key colours|Green phosphor|Amber|White|My own colour"},
    {"colour", "My own colour", ROCKCAT_OPTION_COLOR, 0, 0, 0x00ffa0, nullptr},
    {"speed", "Speed", ROCKCAT_OPTION_RANGE, 1, 80, 8, nullptr},
    {"glow", "Afterglow", ROCKCAT_OPTION_RANGE, 1, 30, 12, nullptr},
    {"scan", "The beam runs", ROCKCAT_OPTION_CHOICE, 0, 0, 0, "Row by row|As one line, top to bottom|As one line, left to right"},
    {"dark", "Brightness left when the glow is gone", ROCKCAT_OPTION_RANGE, 0, 100, 0, nullptr},
};
const R GIF_OPTIONS[] = {
    {"file", "File", ROCKCAT_OPTION_FILE, 0, 0, 0, "*.gif"},
    {"fit", "Picture", ROCKCAT_OPTION_CHOICE, 0, 0, 0, "Stretched over the keys|Keeps its shape"},
    {"speed", "Speed (100 = as the file says)", ROCKCAT_OPTION_RANGE, 10, 400, 100, nullptr},
    {"level", "Brightness", ROCKCAT_OPTION_RANGE, 5, 100, 100, nullptr},
};
const R LUA_OPTIONS[] = {
    {"file", "Script", ROCKCAT_OPTION_FILE, 0, 0, 0, "*.lua"},
};
// the keyboards own effects, drawn by the pc so the idle animation of the engine can go over them (see KB_FX_LOOKALIKES)
const R LIT_OPTIONS[] = {
    {"level", "Brightness", ROCKCAT_OPTION_RANGE, 5, 100, 100, nullptr},
};
const R PULSE_OPTIONS[] = {
    {"speed", "Speed", ROCKCAT_OPTION_RANGE, 1, 40, 8, nullptr},
    {"low", "Brightness at the bottom", ROCKCAT_OPTION_RANGE, 0, 100, 0, nullptr},
    {"level", "Brightness at the top", ROCKCAT_OPTION_RANGE, 5, 100, 100, nullptr},
};
const R FADE_OPTIONS[] = {
    {"glow", "How long a key glows", ROCKCAT_OPTION_RANGE, 1, 40, 10, nullptr},
    {"low", "Brightness of the other keys", ROCKCAT_OPTION_RANGE, 0, 100, 0, nullptr},
};
// what the keys do when nobody types, drawn by us. a thing of its own: the same whichever effect is on, switched on
// and off by itself, asked for with ROCKCAT_EFFECT_OPTIONS_IDLE in place of an effect
const R IDLE_OPTIONS[] = {
    // (on, after 15 minutes, dim to 40 %: what the keyboards do out of the box)
    {"idle_on", "Go idle when nobody types", ROCKCAT_OPTION_TOGGLE, 0, 1, 1, nullptr},
    // (5 seconds to 4 hours. the gui asks for it in minutes)
    {"idle_after", "After seconds", ROCKCAT_OPTION_RANGE, 5, 14400, 900, nullptr},
    // (the last two are what the keyboards have themselves, starlit sky is the third of those)
    {"idle_style", "Going idle", ROCKCAT_OPTION_CHOICE, 0, 0, 4,
     "Lights off|Fade out|Old tv switching off|Starlit sky|Dim|Fall asleep, one key after the other"},
    {"idle_level", "Dim to", ROCKCAT_OPTION_RANGE, 0, 100, 40, nullptr},
    {"wake_style", "Waking up", ROCKCAT_OPTION_CHOICE, 0, 0, 1, "At once|Fade in|Old tv warming up|Fluorescent tube"},
};

template <size_t N> std::vector<R> list(const R (&own)[N])
{
    return std::vector<R>(own, own + N);
}

const std::vector<R> &options_of(int effect)
{
    static const std::vector<R> wave = list(WAVE_OPTIONS), ripple = list(RIPPLE_OPTIONS), heat = list(HEATMAP_OPTIONS),
                                fire = list(FIRE_OPTIONS), drip = list(DRIP_OPTIONS), eq = list(EQUALIZER_OPTIONS),
                                flow = list(FLOW_OPTIONS), idle = list(IDLE_OPTIONS), laser = list(LASER_OPTIONS),
                                ferro = list(FERRO_OPTIONS), water = list(WATER_OPTIONS), rain = list(RAIN_OPTIONS),
                                crt = list(CRT_OPTIONS), gif = list(GIF_OPTIONS), lua = list(LUA_OPTIONS), spot = list(SPOT_OPTIONS),
                                strobe = list(STROBE_OPTIONS), banner = list(BANNER_OPTIONS),
                                lit = list(LIT_OPTIONS), pulse = list(PULSE_OPTIONS), fade = list(FADE_OPTIONS), none;
    switch (effect) {
    case ROCKCAT_EFFECT_OPTIONS_IDLE: return idle;
    case ROCKCAT_EFFECT_FULLY_LIT:  return lit;
    case ROCKCAT_EFFECT_BLINKING:
    case ROCKCAT_EFFECT_BREATHING:
    case ROCKCAT_EFFECT_HEARTBEAT:
    case ROCKCAT_EFFECT_IMPULSE:    return pulse;
    case ROCKCAT_EFFECT_FADE:       return fade;
    case ROCKCAT_EFFECT_WAVE:       return wave;
    case ROCKCAT_EFFECT_RIPPLE:     return ripple;
    case ROCKCAT_EFFECT_HEATMAP:    return heat;
    case ROCKCAT_EFFECT_FIRE:       return fire;
    case ROCKCAT_EFFECT_DRIP:       return drip;
    case ROCKCAT_EFFECT_EQUALIZER:  return eq;
    case ROCKCAT_EFFECT_COLOR_FLOW: return flow;
    case ROCKCAT_EFFECT_LASER:      return laser;
    case ROCKCAT_EFFECT_FERROFLUID: return ferro;
    case ROCKCAT_EFFECT_WATER:      return water;
    case ROCKCAT_EFFECT_RAIN:       return rain;
    case ROCKCAT_EFFECT_CRT:        return crt;
    case ROCKCAT_EFFECT_GIF:        return gif;
    case ROCKCAT_EFFECT_LUA:        return lua;
    case ROCKCAT_EFFECT_SPOTLIGHT:  return spot;
    case ROCKCAT_EFFECT_STROBE:     return strobe;
    case ROCKCAT_EFFECT_BANNER:     return banner;
    default:                        return none;
    }
}

std::string stored_key(int effect, const char *key)
{
    if (std::strncmp(key, "idle_", 5) == 0 || std::strncmp(key, "wake_", 5) == 0)
        return std::string("fx_") + key;
    return "fx" + std::to_string(effect) + "_" + key;
}

// what a mouse has on top of the effects own (they are kept next to them, under keys of their own)
const std::vector<R> &mouse_extra(int effect)
{
    static const std::vector<R> eq = list(ZONES_EQ), none; // (has everything the ones for mice have)
    return effect == ROCKCAT_EFFECT_EQUALIZER ? eq : none;
}

// every option an effect can have stored, on any device
std::vector<R> every_option(int effect)
{
    std::vector<R> all = options_of(effect);
    for (const R &o : mouse_extra(effect)) {
        bool have = false;
        for (const R &a : all)
            have = have || std::strcmp(a.key, o.key) == 0;
        if (!have)
            all.push_back(o);
    }
    return all;
}

const R *find(int effect, const char *key)
{
    for (const R &o : options_of(effect))
        if (std::strcmp(o.key, key) == 0)
            return &o;
    for (const R &o : mouse_extra(effect))
        if (std::strcmp(o.key, key) == 0)
            return &o;
    return nullptr;
}

int in_range(const R &o, long v)
{
    switch (o.kind) {
    case ROCKCAT_OPTION_RANGE:  return static_cast<int>(std::min<long>(std::max<long>(v, o.min), o.max));
    case ROCKCAT_OPTION_COLOR:  return static_cast<int>(v & 0xffffff);
    case ROCKCAT_OPTION_TOGGLE: return v ? 1 : 0;
    case ROCKCAT_OPTION_FILE:
    case ROCKCAT_OPTION_TEXT:   return 0;
    default: {
        int n = 1;
        for (const char *c = o.choices; c && *c; ++c)
            n += *c == '|';
        return static_cast<int>(std::min<long>(std::max<long>(v, 0), n - 1));
    }
    }
}

} // namespace

extern "C" int rockcat_effect_options(int effect, const rockcat_effect_option **out)
{
    const std::vector<R> &o = options_of(effect);
    if (out)
        *out = o.empty() ? nullptr : o.data();
    return static_cast<int>(o.size());
}

namespace {

// whether a setting does anything with the others as they are now (a colour for "one colour" when key colours are
// picked does not). get tells what another setting of the same effect is
bool applies(int effect, const std::string &key, bool mouse, const std::function<int(const char *)> &get)
{
    // what the whole thing does with the volume, on a mouse (m_) or on a keyboard in "Volume only" (v_)
    auto volume = [&](const std::string &p) {
        const std::string k = key.substr(p.size());
        const int style = get((p + "style").c_str());
        const bool rainbow = get((p + "rainbow").c_str()) != 0;
        if (k == "quiet" || k == "loud")
            return !rainbow && style != 0;
        if (k == "floor")
            return style != 1;
        if (k == "hue" || k == "range" || k == "reverse")
            return rainbow;
        if (k == "split" || k == "flip")
            return style >= 3;
        if (k == "rainbow_way")
            return rainbow && style <= 2;
        return true;
    };
    if (key == "base_colour")
        return get("base") == 1;
    switch (effect) {
    case ROCKCAT_EFFECT_OPTIONS_IDLE:
        if (key == "idle_level")
            return get("idle_on") != 0 && get("idle_style") == 4;
        return key == "idle_on" || get("idle_on") != 0;
    case ROCKCAT_EFFECT_WAVE: {
        const int dir = get("direction"), colours = get("colours");
        if (key == "angle")
            return dir == 0;
        if (key == "centre_x" || key == "centre_y")
            return dir != 0;
        if (key == "min_level")
            return colours == 3;
        if (key == "colour1" || key == "colour2")
            return colours == 1 || colours == 2;
        if (key == "colour3")
            return colours == 2;
        return true;
    }
    case ROCKCAT_EFFECT_RIPPLE:  return key != "ring_colour" || get("ring") == 0;
    case ROCKCAT_EFFECT_FIRE:    return key != "colour" || get("colours") == 4;
    case ROCKCAT_EFFECT_LASER:   return key != "beam_colour" || get("beam") == 0;
    case ROCKCAT_EFFECT_SPOTLIGHT: return key != "colour" || get("spot_colour") == 0;
    case ROCKCAT_EFFECT_BANNER:
        // back and forth never starts over, so there is no "every time"
        if (key == "random")
            return get("move") != 1;
        if (key == "angle")
            return get("move") == 1 || get("random") == 0;
        if (key == "strength")
            return get("style") != 0;
        if (key == "colour")
            return get("colours") <= 1;
        return key != "colour2" || get("colours") == 1;
    case ROCKCAT_EFFECT_EQUALIZER: {
        if (key == "adapt" || key == "depth")
            return get("auto") != 0;
        if (mouse)
            return key.compare(0, 2, "m_") != 0 || volume("m_");
        const int style = get("style");
        if (key.compare(0, 2, "v_") == 0)
            return style == 2 && volume("v_");
        if (key == "bar_colour" || key == "peak_colour")
            return style == 0;
        if (key == "flip")
            return style != 2;
        if (key == "base" || key == "base_level" || key == "follow" || key == "sharp" || key == "fade")
            return style != 2;
        return true;
    }
    default:
        return true;
    }
}

} // namespace

// a mouse, or a keyboard with one backlight and no lights of its own (Sova membrane) or with a few big ones (Skeltr): the engine draws them the same way
// (board.mouse in engine.cpp), so they get the same settings
static bool drawn_like_a_mouse(const rockcat_caps *caps)
{
    return caps && (caps->kind != ROCKCAT_KIND_KEYBOARD || caps->led_count == 0 || (caps->features & ROCKCAT_DIRECT_ONE_COLOUR) || rockcat_keyboard_light_outline(caps, 0, nullptr, 0) >= 0);
}

// one light without colours (Sova membrane, Lua): only how bright it is counts. no colours to pick, no rainbow, and
// nothing that needs lights in different places (keys of their own, sparks flying off a key)
static bool one_glow(const rockcat_caps *caps)
{
    return drawn_like_a_mouse(caps) && caps->led_count <= 1 && !(caps->features & ROCKCAT_HAS_RGB);
}

extern "C" int rockcat_effect_option_applies(const struct rockcat_caps *caps, uint16_t pid, uint8_t profile, int effect, const char *key)
{
    if (!key)
        return 0;
    const bool mouse = drawn_like_a_mouse(caps);
    // a light on each side (Kone EMP) is a whole bar by itself, that has no direction
    if (caps && (caps->features & ROCKCAT_DIRECT_PAIRS) && std::strcmp(key, "m_flip") == 0)
        return 0;
    if (one_glow(caps)) {
        const R *o = find(effect, key);
        if (o && o->kind == ROCKCAT_OPTION_COLOR)
            return 0;
        for (const char *k : {"m_rainbow", "v_rainbow", "colours", "base", "base_level", "sparks"})
            if (std::strcmp(key, k) == 0)
                return 0;
    }
    return applies(effect, key, mouse, [&](const char *other) { return rockcat_effect_option_get(pid, profile, effect, other); }) ? 1 : 0;
}

extern "C" int rockcat_effect_choice_applies(const struct rockcat_caps *caps, int effect, const char *key, int index)
{
    const R *o = key ? find(effect, key) : nullptr;
    if (!o || o->kind != ROCKCAT_OPTION_CHOICE || index < 0)
        return 0;
    // the index-th name in the list
    const char *at = o->choices ? o->choices : "";
    for (int i = 0; i < index && at; ++i) {
        at = std::strchr(at, '|');
        at = at ? at + 1 : nullptr;
    }
    if (!at || !*at)
        return 0;
    const std::string name(at, std::strcspn(at, "|"));
    // a device without colours (Sova MK, Ryos MK Pro: one colour, maybe with levels) has no use for a choice that is
    // about colours: a colour of my own, a rainbow, a colour fade. the key colours stay, there they are the brightness
    if (caps && !(caps->features & ROCKCAT_HAS_RGB)) {
        const bool colourful = name.find("olour") != std::string::npos || name.find("ainbow") != std::string::npos;
        if (colourful && name.compare(0, 11, "Key colours") != 0)
            return 0;
        if ((std::strcmp(key, "v_style") == 0 || std::strcmp(key, "m_style") == 0) && name == "Both")
            return 0;
    }
    // one light: going idle or waking up key by key, or as a picture squeezed into a line, needs more than one
    if (one_glow(caps)) {
        for (const char *n : {"Old tv switching off", "Starlit sky", "Fall asleep, one key after the other", "Old tv warming up"})
            if (name == n)
                return 0;
    }
    return 1;
}

extern "C" int rockcat_audio_min_db(void)
{
    return quietest_db();
}

extern "C" int rockcat_audio_set_min_db(int db)
{
    if (db < -100 || db > -10)
        return ROCKCAT_ERR_ARGUMENT;
    return config_set(0, 0, "audio_min_db", std::to_string(db)) ? ROCKCAT_OK : ROCKCAT_ERR_IO;
}

extern "C" int rockcat_effect_options_for(const struct rockcat_caps *caps, int effect, const rockcat_effect_option **out)
{
    if (drawn_like_a_mouse(caps) && effect == ROCKCAT_EFFECT_EQUALIZER) {
        static const std::vector<R> few = list(MOUSE_EQ_FEW), many = list(MOUSE_EQ_MANY), zones = list(ZONES_EQ), strips = list(STRIPS_EQ);
        const std::vector<R> &o = rockcat_keyboard_light_strips(caps) ? strips : rockcat_keyboard_light_outline(caps, 0, nullptr, 0) >= 0 ? zones : caps->led_count >= 4 && !(caps->features & ROCKCAT_DIRECT_ONE_COLOUR) ? many : few;
        if (out)
            *out = o.data();
        return static_cast<int>(o.size());
    }
    return rockcat_effect_options(effect, out);
}

extern "C" int rockcat_effect_option_get(uint16_t pid, uint8_t profile, int effect, const char *key)
{
    const R *o = key ? find(effect, key) : nullptr;
    if (!o)
        return 0;
    std::string v = config_get(pid, profile, stored_key(effect, key));
    return v.empty() ? o->fallback : in_range(*o, std::strtol(v.c_str(), nullptr, 0));
}

// the Easy-Shift light layer: "es_light" says if its on, "es_colors" has six hex digits per led, "-" for a dark one
extern "C" int rockcat_shift_layer_get(uint16_t pid, uint8_t profile, int *enabled, rockcat_color *colors, int count)
{
    if (count < 0 || (count && !colors))
        return ROCKCAT_ERR_ARGUMENT;
    if (enabled)
        *enabled = config_get(pid, profile, "es_light") == "1";
    std::string text = config_get(pid, profile, "es_colors");
    size_t at = 0;
    for (int i = 0; i < count; ++i) {
        colors[i] = rockcat_color{0, 0, 0, 0};
        if (at < text.size() && text[at] == '-') {
            ++at;
        } else if (at + 6 <= text.size()) {
            unsigned long v = std::strtoul(text.substr(at, 6).c_str(), nullptr, 16);
            colors[i] = rockcat_color{255, static_cast<uint8_t>(v >> 16), static_cast<uint8_t>(v >> 8), static_cast<uint8_t>(v)};
            at += 6;
        }
        if (at < text.size() && text[at] == ',')
            ++at;
    }
    return ROCKCAT_OK;
}

extern "C" int rockcat_shift_layer_set(uint16_t pid, uint8_t profile, int enabled, const rockcat_color *colors, int count)
{
    if (count < 0 || (count && !colors))
        return ROCKCAT_ERR_ARGUMENT;
    std::string text;
    for (int i = 0; i < count; ++i) {
        if (i)
            text += ',';
        if (colors[i].a == 0) {
            text += '-';
            continue;
        }
        char hex[8];
        std::snprintf(hex, sizeof hex, "%02x%02x%02x", colors[i].r, colors[i].g, colors[i].b);
        text += hex;
    }
    bool ok = config_set(pid, profile, "es_light", enabled ? "1" : "0") && config_set(pid, profile, "es_colors", text);
    return ok ? ROCKCAT_OK : ROCKCAT_ERR_IO;
}

extern "C" int rockcat_shift_layer_effect(uint16_t pid, uint8_t profile)
{
    std::string v = config_get(pid, profile, "es_effect");
    return v.empty() ? ROCKCAT_EFFECT_FULLY_LIT : static_cast<int>(std::strtol(v.c_str(), nullptr, 10));
}

extern "C" int rockcat_shift_layer_set_effect(uint16_t pid, uint8_t profile, int effect)
{
    if (effect < 0 || effect > 31)
        return ROCKCAT_ERR_ARGUMENT;
    return config_set(pid, profile, "es_effect", std::to_string(effect)) ? ROCKCAT_OK : ROCKCAT_ERR_IO;
}

extern "C" int rockcat_effect_idle_preview(uint16_t pid, uint8_t profile)
{
    long n = std::strtol(config_get(pid, profile, "fx_idle_preview").c_str(), nullptr, 10);
    return config_set(pid, profile, "fx_idle_preview", std::to_string(n % 1000000 + 1)) ? ROCKCAT_OK : ROCKCAT_ERR_IO;
}

extern "C" int rockcat_effect_option_set(uint16_t pid, uint8_t profile, int effect, const char *key, int value)
{
    const R *o = key ? find(effect, key) : nullptr;
    if (!o)
        return ROCKCAT_ERR_ARGUMENT;
    return config_set(pid, profile, stored_key(effect, key), std::to_string(in_range(*o, value))) ? ROCKCAT_OK : ROCKCAT_ERR_IO;
}

static bool is_text(const R *o)
{
    return o && (o->kind == ROCKCAT_OPTION_FILE || o->kind == ROCKCAT_OPTION_TEXT);
}

// text options. "error" is not in any list: the engine writes it for whichever effect has a file, people only read it
extern "C" int rockcat_effect_text_get(uint16_t pid, uint8_t profile, int effect, const char *key, char *buf, size_t len)
{
    if (!key || !buf || len == 0)
        return ROCKCAT_ERR_ARGUMENT;
    const R *o = find(effect, key);
    if (std::strcmp(key, "error") != 0 && !is_text(o))
        return ROCKCAT_ERR_ARGUMENT;
    std::string v = config_get(pid, profile, stored_key(effect, key));
    if (v.empty() && o && o->kind == ROCKCAT_OPTION_TEXT && o->choices)
        v = o->choices;
    std::snprintf(buf, len, "%s", v.c_str());
    return static_cast<int>(v.size());
}

extern "C" int rockcat_effect_text_set(uint16_t pid, uint8_t profile, int effect, const char *key, const char *value)
{
    const R *o = key ? find(effect, key) : nullptr;
    if (!is_text(o) || !value || std::strpbrk(value, "\r\n"))
        return ROCKCAT_ERR_ARGUMENT;
    return config_set(pid, profile, stored_key(effect, key), value) ? ROCKCAT_OK : ROCKCAT_ERR_IO;
}

// (an option nobody set has nothing stored, so resetting one is taking away what is stored. only those that have
// something get touched: every write is the whole file, and the engine looks again after each)
extern "C" int rockcat_effect_options_reset(uint16_t pid, uint8_t profile, int effect)
{
    bool fine = true;
    auto one = [&](int which) {
        for (const R &o : every_option(which)) {
            const std::string key = stored_key(which, o.key);
            if (!config_get(pid, profile, key).empty())
                fine = config_set(pid, profile, key, "") && fine;
        }
    };
    if (effect == ROCKCAT_EFFECT_OPTIONS_ALL) {
        one(ROCKCAT_EFFECT_OPTIONS_IDLE);
        for (int e = 0; e < ROCKCAT_EFFECT_COUNT; ++e)
            one(e);
    } else if (every_option(effect).empty()) {
        return ROCKCAT_ERR_ARGUMENT;
    } else {
        one(effect);
    }
    return fine ? ROCKCAT_OK : ROCKCAT_ERR_IO;
}

std::map<std::string, std::string> kb_fx_texts(uint16_t pid, uint8_t profile, int effect)
{
    std::map<std::string, std::string> all;
    for (const R &o : options_of(effect))
        if (is_text(&o))
            all[o.key] = config_get(pid, profile, stored_key(effect, o.key));
    return all;
}

std::map<std::string, int> kb_fx_options(uint16_t pid, uint8_t profile, int effect)
{
    // the effects own, and what to do when nobody types, which the engine needs whatever the effect is
    std::map<std::string, int> all;
    for (int which : {effect, ROCKCAT_EFFECT_OPTIONS_IDLE})
        for (const R &o : every_option(which))
            all[o.key] = rockcat_effect_option_get(pid, profile, which, o.key);
    // somebody pressing PREVIEW bumps this number, see kb_fx_setup
    all["idle_preview"] = static_cast<int>(std::strtol(config_get(pid, profile, "fx_idle_preview").c_str(), nullptr, 10));
    return all;
}

/* ---- the effects ----------------------------------------------------------- */

struct kb_fx {
    int effect = ROCKCAT_EFFECT_OFF;
    // the equalizer on a mouse: how loud, as the lights show it (following the music at the speed of its fade)
    double shown_level = 0;
    // the equalizer: since when nothing has been heard (-1 = something plays), and when the last new sound came in
    double quiet_since = -1;
    std::chrono::steady_clock::time_point heard_at{};
    std::map<std::string, int> opt;
    // ripple
    struct ring {
        double x, y, born;
        int led;
    };
    std::vector<ring> rings;
    // heatmap, and the sparks of the fire
    std::vector<double> heat;
    // drip
    struct drop {
        double x, y, speed;
    };
    std::vector<drop> drops;
    std::vector<double> pool;   // how deep the water stands, per column across the board (in board heights)
    std::vector<char> held;
    std::vector<double> dripped; // when a held key last let a drop go
    listener *ears = nullptr;
    double heard[BANDS] = {}; // equalizer: the bands as last heard, and the bars on their way there
    double bars[BANDS] = {};
    unsigned heard_chunk = 0;
    double pretend = -1;      // the tests: every band is this loud, nobody listens to the real thing
    std::vector<double> lit;  // equalizer: how much of each key is bar (1) and how much background (0), on its way there
    std::vector<rgb> lit_as;  // and the colour the bar last had on it, to fade out from
    // idle and wake
    double last_key = -1; // not known yet
    bool asleep = false;
    double changed = -100; // when it fell asleep or woke up
    int preview_seen = -1;       // the preview counter as it was last time, -1 = never looked
    bool preview_wanted = false; // PREVIEW got pressed, the next frame starts it
    double preview_until = -1;   // while a preview plays: when to wake up again

    // ferrofluid: the bits of fluid, each with a place it is drawn to
    struct blob {
        double x, y, vx, vy;
        double lit = 0; // spotlight: how far it is switched on, 0 to 1
        bool called = false; // spotlight: it had a key the frame before
        int to = -1;    // ferrofluid: which of the held keys this bit belongs to right now
    };
    std::vector<blob> blobs;
    std::vector<double> pressed; // when every key last went down
    std::vector<size_t> shared;  // ferrofluid: the held keys the bits were last shared out between
    // water: how far the surface is above (or below) its level in every column, and how fast it is moving
    std::vector<double> wave_h, wave_v;
    double shake = 0;       // how hard the typing rocks the water right now, dies down by itself
    double water_level = -1; // the level the water was last filled to, below 0 = not filled yet
    // rain and snow
    struct flake {
        double x, y, speed, sway;
    };
    std::vector<flake> flakes;
    double flake_due = 0, flash = 0, flash_due = -1;
    // crt: where the beam was the frame before, 0 to 1 through one whole picture (below 0 = not yet anywhere)
    double beam_at = -1;
    // strobe: which of the two colours is on, when the other one is due (below 0 = not started) and how long that was
    // away at the last frame
    bool strobe_second = false;
    double strobe_due = -1, strobe_left = 0;
    // banner: how far along it is (in keys, or seconds when it goes word by word), which word, and how often it started
    // over. the letters are made again when the text is another one
    double banner_at = 0;
    size_t banner_word = 0;
    int banner_round = 0;
    std::string banner_text;
    bool banner_tall = false;
    std::vector<std::vector<kb_glyph>> banner_words; // the whole text first, then word by word
    // and the keys as a grid of pixels: which column each is in, made for the board with these x
    std::vector<double> banner_board;
    std::vector<int> banner_column;
    double banner_wide = 0, banner_middle = 0; // the whole board in keys, and the column under its middle
    std::minstd_rand dice{12345};
    // the options that are text, and what was made of the files they name
    std::map<std::string, std::string> text;
    kb_gif gif;
    std::string gif_path;
    bool gif_tried = false;
    kb_lua *lua = nullptr;
    std::string lua_path;
    bool lua_tried = false;
    double lua_checked = 0;
    std::string error, reported, reported_where;

    double roll() { return (dice() % 100000) / 100000.0; }

    int o(const char *key) const
    {
        auto it = opt.find(key);
        return it == opt.end() ? 0 : it->second;
    }
    const std::string &file() const
    {
        static const std::string none;
        auto it = text.find("file");
        return it == text.end() ? none : it->second;
    }
};

kb_fx *kb_fx_new()
{
    return new kb_fx;
}

void kb_fx_free(kb_fx *fx)
{
    if (!fx)
        return;
    delete fx->ears;
    kb_lua_close(fx->lua);
    delete fx;
}

const std::string &kb_fx_error(const kb_fx *fx)
{
    return fx->error;
}

void kb_fx_report(kb_fx *fx, uint16_t pid, uint8_t profile)
{
    if (fx->effect != ROCKCAT_EFFECT_GIF && fx->effect != ROCKCAT_EFFECT_LUA)
        return;
    const std::string where = stored_key(fx->effect, "error") + "@" + std::to_string(profile);
    if (fx->reported_where == where && fx->reported == fx->error)
        return;
    fx->reported_where = where;
    fx->reported = fx->error;
    // one line, whatever lua had to say
    std::string line = fx->error;
    for (char &c : line)
        if (c == '\n' || c == '\r')
            c = ' ';
    if (config_get(pid, profile, stored_key(fx->effect, "error")) != line)
        config_set(pid, profile, stored_key(fx->effect, "error"), line);
}

// the settings of the equalizer that are about hearing. (kb_fx_options has them in range, a caller with its own map may not)
static void tune(listener &ears, const std::map<std::string, int> &opt)
{
    auto o = [&](const char *key) {
        const R *known = find(ROCKCAT_EFFECT_EQUALIZER, key);
        const auto it = opt.find(key);
        return it == opt.end() ? known->fallback : in_range(*known, it->second);
    };
    ears.low = EQ_LOW[o("low")];
    ears.high = EQ_HIGH[o("high")];
    ears.tilt = o("tilt") / 100.0;
    ears.adjust = o("auto") != 0;
    ears.fit_loud = true;
    // 1 = a minute, 11 = about five seconds, 15 = not quite two, 20 = half a second
    ears.forgets = 60 * std::pow(1 / 120.0, (o("adapt") - 1) / 19.0);
    ears.depth = o("depth") / 100.0;
}

std::vector<kb_heard> kb_fx_pretend_listen(const std::map<std::string, int> &options, const std::vector<double> &levels)
{
    listener ears;
    tune(ears, options);
    std::vector<kb_heard> out;
    for (double level : levels) {
        ears.taken = true;
        ears.feed(std::vector<double>(CHUNK / 2, level * listener::FULL), level * listener::FULL_RMS, level <= 0);
        out.push_back({*std::max_element(ears.band, ears.band + BANDS), ears.loud});
    }
    return out;
}

void kb_fx_setup(kb_fx *fx, int effect, const std::map<std::string, int> &options, const std::map<std::string, std::string> &texts)
{
    if (effect != fx->effect) {
        fx->rings.clear();
        fx->drops.clear();
        fx->flakes.clear();
        fx->blobs.clear();
        fx->shared.clear();
        std::fill(fx->heat.begin(), fx->heat.end(), 0);
        std::fill(fx->pool.begin(), fx->pool.end(), 0);
        std::fill(fx->lit.begin(), fx->lit.end(), 0);
        std::fill(fx->wave_h.begin(), fx->wave_h.end(), 0);
        std::fill(fx->wave_v.begin(), fx->wave_v.end(), 0);
        fx->beam_at = -1;
        fx->strobe_due = -1;
        fx->strobe_left = 0;
        fx->banner_at = 0;
        fx->banner_word = 0;
        fx->banner_round = 0;
        fx->shake = 0;
        fx->water_level = -1;
        fx->flash = 0;
        fx->flash_due = -1;
        fx->error.clear();
    }
    fx->effect = effect;
    fx->opt = options;
    fx->text = texts;
    // another file, or none any more: what was made of the old one goes. the new one gets read when its first drawn
    if (effect != ROCKCAT_EFFECT_GIF || fx->file() != fx->gif_path) {
        fx->gif = kb_gif{};
        fx->gif_path.clear();
        fx->gif_tried = false;
    }
    if (effect != ROCKCAT_EFFECT_LUA || fx->file() != fx->lua_path) {
        kb_lua_close(fx->lua);
        fx->lua = nullptr;
        fx->lua_path.clear();
        fx->lua_tried = false;
    }
    // the preview counter moved since we last looked: somebody wants to see the idle animation
    int counter = fx->o("idle_preview");
    if (fx->preview_seen >= 0 && counter != fx->preview_seen)
        fx->preview_wanted = true;
    fx->preview_seen = counter;
    if (effect == ROCKCAT_EFFECT_EQUALIZER) {
        if (!fx->ears)
            fx->ears = new listener;
        tune(*fx->ears, fx->opt);
        if (fx->pretend < 0)
            fx->ears->start();
    } else if (fx->ears && effect != ROCKCAT_EFFECT_LUA) {
        // nobody listens to what you play longer than the effect that needs it is on (a script that asked for it
        // keeps its ears, see the lua part of kb_fx_render)
        delete fx->ears;
        fx->ears = nullptr;
    }
}

namespace {

constexpr int COLUMNS = 24;
// how many rows of keys a board is taken to have (laser, crt), and how many columns the water has
constexpr int ROWS = 6, WAVE_COLUMNS = 48;

int row_of(double y)
{
    return std::min(ROWS - 1, std::max(0, static_cast<int>(std::lround(y * (ROWS - 1)))));
}

void grow(kb_fx *fx, const kb_board &b)
{
    size_t n = static_cast<size_t>(b.leds);
    if (fx->heat.size() != n) {
        fx->heat.assign(n, 0);
        fx->held.assign(n, 0);
        fx->dripped.assign(n, -100);
        fx->pressed.assign(n, -100);
        fx->lit.assign(n, 0);
        fx->lit_as.assign(n, rgb{0, 0, 0});
    }
    if (fx->pool.size() != COLUMNS)
        fx->pool.assign(COLUMNS, 0);
    if (fx->wave_h.size() != WAVE_COLUMNS) {
        fx->wave_h.assign(WAVE_COLUMNS, 0);
        fx->wave_v.assign(WAVE_COLUMNS, 0);
    }
}

// what the equalizer hears, for whoever else wants it: the bands as last heard and how loud it is altogether
bool hear(kb_fx *fx, double *loud)
{
    *loud = 0;
    if (fx->pretend >= 0) {
        std::fill(fx->heard, fx->heard + BANDS, fx->pretend);
        *loud = fx->pretend;
        return true;
    }
    if (!fx->ears || !fx->ears->works) {
        std::fill(fx->heard, fx->heard + BANDS, 0);
        return false;
    }
    std::lock_guard<std::mutex> g(fx->ears->lock);
    // frames come faster than sound does, without anything new the last that was heard still counts
    const auto now = std::chrono::steady_clock::now();
    if (fx->ears->chunks != fx->heard_chunk) {
        std::copy(fx->ears->band, fx->ears->band + BANDS, fx->heard);
        fx->heard_chunk = fx->ears->chunks;
        fx->ears->taken = true;
        fx->heard_at = now;
    } else if (now - fx->heard_at > std::chrono::milliseconds(500)) {
        // a chunk is 23 ms of sound. none for half a second: the sound server stopped sending (a sink that went to
        // sleep), and then the last chunk is not what is playing now, silence is
        std::fill(fx->heard, fx->heard + BANDS, 0);
        *loud = 0;
        return true;
    }
    *loud = fx->ears->loud;
    return true;
}

rgb base_of(const kb_fx *fx, const kb_board &b, size_t k)
{
    rgb c = fx->o("base") == 1 ? from_int(fx->o("base_colour")) : from_color(b.base[k]);
    return scaled(c, fx->o("base_level") / 100.0);
}

} // namespace

void kb_fx_pretend_sound(kb_fx *fx, double level)
{
    fx->pretend = level;
}

void kb_fx_key(kb_fx *fx, const kb_board &b, int led, bool down, double t)
{
    grow(fx, b);
    // few big lights: the key is somewhere, but the light it lights is the one under all keys
    double at_x = -1, at_y = -1;
    if (!b.key_x.empty()) {
        if (led < 0 || led >= static_cast<int>(b.key_x.size()))
            return;
        at_x = b.key_x[static_cast<size_t>(led)];
        at_y = b.key_y[static_cast<size_t>(led)];
        led = 0;
    }
    if (led < 0 || led >= b.leds)
        return;
    size_t k = static_cast<size_t>(led);
    if (b.key_x.empty()) {
        at_x = b.x[k];
        at_y = b.y[k];
    }
    fx->held[k] = down;
    if (fx->effect == ROCKCAT_EFFECT_LUA)
        kb_lua_key(fx->lua, led, down, t);
    if (!down)
        return;
    // any key wakes the board up
    fx->last_key = t;
    if (fx->asleep) {
        fx->asleep = false;
        fx->changed = t;
    }
    fx->heat[k] += 1;
    fx->pressed[k] = t;
    if (at_x < 0)
        return;
    // (each effect only looks at its own list, the others would just pile up)
    if (fx->effect == ROCKCAT_EFFECT_RIPPLE || fx->effect == ROCKCAT_EFFECT_LASER)
        fx->rings.push_back({at_x, at_y, t, led});
    if (fx->effect == ROCKCAT_EFFECT_DRIP) {
        fx->drops.push_back({b.x[k], b.y[k], 0.15});
        fx->dripped[k] = t;
    }
    if (fx->effect == ROCKCAT_EFFECT_WATER) {
        // every key press is a shove at the tub, to the side the key is on. the more of them the wilder
        fx->shake = std::min(12.0, fx->shake + 1);
        const double shove = (b.x[k] < 0.5 ? 1 : -1) * 0.02 * std::max(0, fx->o("typing"));
        for (double &u : fx->wave_v)
            u += shove;
    }
}

namespace {

// how far apart two keys next to each other are, in board widths: the gap there is most of. the wide keys and the holes
// between the blocks would spoil an average
double key_pitch(const kb_board &b)
{
    std::vector<double> gaps;
    for (size_t i = 0; i < b.x.size(); ++i) {
        double best = 1;
        for (size_t j = 0; j < b.x.size() && b.x[i] >= 0; ++j)
            if (b.x[j] > b.x[i] + 0.005 && row_of(b.y[j]) == row_of(b.y[i]))
                best = std::min(best, b.x[j] - b.x[i]);
        if (best < 0.2)
            gaps.push_back(best);
    }
    if (gaps.empty())
        return 1 / 22.0;
    std::nth_element(gaps.begin(), gaps.begin() + static_cast<long>(gaps.size() / 2), gaps.end());
    return gaps[gaps.size() / 2];
}

// a column for every key, so a letter is whole keys and nothing in between. the rows of a keyboard are shifted by half a
// key and such, and rounding every key by itself would put two of them in one column and none in the next. so keys
// that sit side by side get rounded together, as one block. and a column follows the slant the keys have anyway (1 Q A Z,
// 2 W S X): the letters come out a bit italic but their strokes are straight, going straight down they zigzag.
// middle = the column under the middle of the board
std::vector<int> key_columns(const kb_board &b, double pitch, double *middle)
{
    struct block {
        std::vector<size_t> keys;
        double at; // of its first key
        int row;
    };
    std::vector<block> blocks;
    for (int r = 0; r < ROWS; ++r) {
        std::vector<size_t> row;
        for (size_t k = 0; k < b.x.size(); ++k)
            if (b.x[k] >= 0 && row_of(b.y[k]) == r)
                row.push_back(k);
        std::sort(row.begin(), row.end(), [&](size_t l, size_t o) { return b.x[l] < b.x[o]; });
        for (size_t i = 0; i < row.size(); ++i) {
            if (i == 0 || std::fabs((b.x[row[i]] - b.x[row[i - 1]]) / pitch - 1) >= 0.15)
                blocks.push_back({{}, 0, r});
            blocks.back().keys.push_back(row[i]);
        }
    }
    // the number row (the longest block in the row under the F keys) sits exactly on the columns, the others go by that one
    const block *main = nullptr;
    for (block &bl : blocks) {
        for (size_t i = 0; i < bl.keys.size(); ++i)
            bl.at += (b.x[bl.keys[i]] / pitch - static_cast<double>(i)) / static_cast<double>(bl.keys.size());
        if (bl.row == 1 && (!main || bl.keys.size() > main->keys.size()))
            main = &bl;
    }
    std::vector<int> column(b.x.size(), 0);
    *middle = b.mid_x / pitch;
    if (!main)
        return column;
    const double offset = main->at - std::floor(main->at + 0.5), end = main->at + static_cast<double>(main->keys.size());
    // is the row below shifted at all (not on a board that is a plain grid)
    double lean = 0;
    for (const block &bl : blocks)
        if (bl.row == main->row + 1 && bl.keys.size() >= 8 && std::fabs(bl.at - main->at - std::floor(bl.at - main->at) - 0.5) < 0.25)
            lean = 0.4;
    *middle -= offset + lean * (row_of(b.mid_y) - main->row);
    // (half a key to the right, or a word in the middle starts on tab, caps lock and shift)
    if (lean > 0)
        *middle += 0.5;
    for (const block &bl : blocks) {
        // the arrows, the number pad and the macro keys on the left stand straight
        const bool straight = bl.at < main->at - 1 || bl.at > end + 1.5;
        const int at = static_cast<int>(std::floor(bl.at - offset - (straight ? 0 : lean * (bl.row - main->row)) + 0.5));
        for (size_t i = 0; i < bl.keys.size(); ++i)
            column[bl.keys[i]] = at + static_cast<int>(i);
    }
    return column;
}

// the text is a row of letters on a line through the board, everything counted in keys. the line can have any angle, the
// letters on it only ever sit on whole keys and a key is lit or it is not. half lit keys to make it glide were tried,
// with letters this small that is just mush
void draw_banner(kb_fx *fx, const kb_board &b, double t, double dt, double speed, std::vector<rgb> &px)
{
    auto found = fx->text.find("text");
    const std::string text = found == fx->text.end() || found->second.empty() ? BANNER_OPTIONS[0].choices : found->second;
    const bool tall = fx->o("font") == 1;
    if (text != fx->banner_text || tall != fx->banner_tall || fx->banner_words.empty()) {
        fx->banner_text = text;
        fx->banner_tall = tall;
        fx->banner_words.assign(1, kb_font_text(text, tall));
        for (size_t at = 0; (at = text.find_first_not_of(" \t", at)) != std::string::npos;) {
            const size_t end = std::min(text.find_first_of(" \t", at), text.size());
            fx->banner_words.push_back(kb_font_text(text.substr(at, end - at), tall));
            at = end;
        }
        fx->banner_word = 0;
    }
    if (fx->banner_board != b.x) {
        const double pitch = key_pitch(b);
        fx->banner_board = b.x;
        fx->banner_column = key_columns(b, pitch, &fx->banner_middle);
        fx->banner_wide = 1 / pitch;
    }
    const int move = fx->o("move"), style = fx->o("style"), colours = fx->o("colours"), high = tall ? 5 : 4;
    const bool by_word = move == 2 && fx->banner_words.size() > 1;
    const double wild = fx->o("strength") / 10.0;
    // the line goes through the middle people see (between G and H), thats where the letter keys are
    const double mid_x = fx->banner_middle, mid_y = fx->o("top") + (high - 1) / 2.0;
    const std::vector<kb_glyph> &word = fx->banner_words[by_word ? 1 + fx->banner_word % (fx->banner_words.size() - 1) : 0];

    double angle = fx->o("angle") * PI / 180;
    if (fx->o("random") && move != 1) {
        // mostly leaning a bit, now and then straight down or up. anything else nobody can read
        const double dice = hash2(fx->banner_round, 17);
        angle = dice < 0.7 ? (dice / 0.7 - 0.5) * 70 * PI / 180 : dice < 0.85 ? PI / 2 : -PI / 2;
    }
    const int quarter = fx->o("turn") ? static_cast<int>(std::lround(angle / (PI / 2))) & 3 : 0;
    if (style == 6)
        angle += std::sin(t * 2.6) * wild * 0.22;
    const double ax = std::cos(angle), ay = std::sin(angle);

    // where every letter sits along the line: as close as they get with a key of space to one side or the other
    std::vector<double> middle;
    double length = 0;
    for (const kb_glyph &g : word) {
        const int w = quarter & 1 ? g.height : g.width, h = quarter & 1 ? g.width : g.height;
        const double need = std::min((w + 1) / std::max(1e-3, std::fabs(ax)), (h + 1) / std::max(1e-3, std::fabs(ay)));
        middle.push_back(length + need / 2);
        length += need;
    }
    // how far the board reaches along the line, before and after its middle
    const double lo = std::min(-mid_x * ax, (fx->banner_wide - mid_x) * ax) + std::min(-mid_y * ay, (ROWS - 1 - mid_y) * ay) - 0.5;
    const double hi = std::max(-mid_x * ax, (fx->banner_wide - mid_x) * ax) + std::max(-mid_y * ay, (ROWS - 1 - mid_y) * ay) + 0.5;
    const double before = lo - 4, after = hi + 4; // a letter is out of sight for sure there

    double start; // where on the line the text begins, 0 = the middle
    const double step = dt * speed * 5;
    auto again = [&] {
        fx->banner_at = 0;
        ++fx->banner_round;
    };
    if (move == 1) {
        // a text that fits bumps into the edges, a longer one goes from its start to its end and back
        const double from = lo, to = hi - length, way = std::max(0.5, std::fabs(to - from));
        fx->banner_at = std::fmod(fx->banner_at + step, 2 * way);
        start = from + (to - from) * (1 - std::fabs(fx->banner_at / way - 1));
    } else if (by_word) {
        // swoops in a bit too far and swings back, waits to be read, leaves. it stops on the letter keys, 13 of them
        // side by side, and a word too long for those slides past
        fx->banner_at += dt * speed;
        const double room_lo = std::max(lo, -6.5), room_hi = std::min(hi, 6.5);
        const bool fits = length <= room_hi - room_lo + 1;
        const double stop = fits ? -length / 2 : room_lo, leave = fits ? stop : room_hi - length;
        const double in = 0.55, stay = fits ? 0.7 + 0.08 * static_cast<double>(word.size()) : 0.4 + (stop - leave) / 5, away = 0.3;
        const double at = fx->banner_at;
        if (at < in) {
            const double f = at / in - 1;
            start = after + (stop - after) * (1 + 2.2 * f * f * f + 1.2 * f * f);
        } else if (at < in + stay) {
            start = stop + (leave - stop) * (at - in) / stay;
        } else {
            const double f = clamp01((at - in - stay) / away);
            start = leave + (before - length - leave) * f * f;
        }
        if (at >= in + stay + away) {
            ++fx->banner_word;
            again();
        }
    } else {
        fx->banner_at += step;
        start = after - fx->banner_at;
        if (start + length < before)
            again();
    }

    for (size_t k = 0; k < px.size(); ++k)
        if (b.x[k] >= 0)
            px[k] = base_of(fx, b, k);
    for (size_t i = 0; i < word.size(); ++i) {
        const kb_glyph &g = word[i];
        const double along = start + middle[i], n = static_cast<double>(i);
        if (along < before - 4 || along > after + 4)
            continue;
        double lift = 0, shove = 0, squeeze = 1, level = 1;
        if (style == 1) {
            // (they land up to a row lower than they would sit, or every hop would cost them their heads)
            lift = std::fabs(std::sin(PI * (t * 1.5 - n * 0.17))) * wild * 2.5 - std::min(1.0, wild * 1.25);
        } else if (style == 2) {
            lift = std::sin(2 * PI * (t * 0.7 - n * 0.13)) * wild * 1.6;
        } else if (style == 3) {
            const int tick = static_cast<int>(t * 12), who = static_cast<int>(i) * 2;
            lift = (hash2(tick, who) - 0.5) * wild * 2;
            shove = (hash2(tick, who + 1) - 0.5) * wild * 2;
        } else if (style == 4) {
            level = 1 - std::min(0.9, wild * 0.8) * (0.5 - 0.5 * std::cos(2 * PI * (t * 1.2 - n * 0.08)));
        } else if (style == 5) {
            // seen from the side a coin is a line. it never shows its back, a mirrored letter is no letter
            squeeze = std::max(0.2, std::fabs(std::cos(PI * (t * wild * 0.6 - n * 0.06))));
        }
        const int w = quarter & 1 ? g.height : g.width, h = quarter & 1 ? g.width : g.height;
        // the key its top left corner is on. (the bit on top is for letters that sit exactly between two keys, they
        // all have to fall to the same side)
        const int left = static_cast<int>(std::floor(mid_x + ax * along - (w - 1) / 2.0 + std::lround(shove) + 0.5 + 1e-6));
        const int top = static_cast<int>(std::floor(mid_y + ay * along - (h - 1) / 2.0 - std::lround(lift) + 0.5 + 1e-6));
        const rgb own = colours == 1 && i % 2 ? from_int(fx->o("colour2")) : colours == 2 ? hue(n * 0.09 - t * 0.15) : from_int(fx->o("colour"));
        for (size_t k = 0; k < px.size(); ++k) {
            const int c = fx->banner_column[k] - left, r = row_of(b.y[k]) - top;
            if (b.x[k] < 0 || c < 0 || c >= w || r < 0 || r >= h)
                continue;
            int u = quarter == 0 ? c : quarter == 1 ? r : quarter == 2 ? w - 1 - c : h - 1 - r;
            const int v = quarter == 0 ? r : quarter == 1 ? w - 1 - c : quarter == 2 ? h - 1 - r : c;
            if (squeeze < 1)
                u = static_cast<int>(std::lround((u - (g.width - 1) / 2.0) / squeeze + (g.width - 1) / 2.0));
            if (u >= 0 && u < g.width && g.rows[v * g.width + u] == '#')
                px[k] = scaled(colours == 3 ? mix(from_color(b.base[k]), {1, 1, 1}, 0.35) : own, level);
        }
    }
}

} // namespace

int kb_fx_frame_ms(const kb_fx *fx)
{
    if (fx->effect != ROCKCAT_EFFECT_STROBE)
        return 33;
    return std::min(33, std::max(1, static_cast<int>(std::ceil(fx->strobe_left * 1000))));
}

void kb_fx_render(kb_fx *fx, const kb_board &b, double t, double dt, rockcat_color *out)
{
    grow(fx, b);
    const int effect = fx->effect;
    const double speed = std::max(1, fx->o("speed")) / 10.0;
    std::vector<rgb> px(static_cast<size_t>(b.leds), rgb{0, 0, 0});

    if (effect == ROCKCAT_EFFECT_WAVE) {
        const int dir = fx->o("direction"), colours = fx->o("colours");
        const double stretch = 0.25 + (12 - std::min(12, std::max(1, fx->o("width")))) * 0.2;
        const rgb own[3] = {from_int(fx->o("colour1")), from_int(fx->o("colour2")), from_int(fx->o("colour3"))};
        const double angle = fx->o("angle") * PI / 180, low = fx->o("min_level") / 100.0;
        // (a map from somebody who knows nothing of the middle has none: then its the middle of the keys)
        const double centre_x = fx->opt.count("centre_x") ? fx->o("centre_x") / 100.0 : 0.5;
        const double centre_y = fx->opt.count("centre_y") ? fx->o("centre_y") / 100.0 : 0.5;
        for (int i = 0; i < b.leds; ++i) {
            size_t k = static_cast<size_t>(i);
            if (b.x[k] < 0)
                continue;
            // at an angle: how far along that direction the key sits. 0 runs to the right, 90 down, any number in between
            double middle = std::hypot(b.x[k] - centre_x, (b.y[k] - centre_y) * b.aspect);
            double pos = dir == 1 ? -middle : dir == 2 ? middle : -(b.x[k] * std::cos(angle) + b.y[k] * b.aspect * std::sin(angle));
            double phase = -pos * stretch - t * speed * 0.35;
            phase -= std::floor(phase);
            if (colours == 0) {
                px[k] = hue(phase);
            } else if (colours == 3) {
                px[k] = scaled(from_color(b.base[k]), low + (1 - low) * (0.5 - 0.5 * std::cos(2 * PI * phase)));
            } else {
                // around the colours in a circle, so the wave has no seam
                const int n = colours == 1 ? 2 : 3;
                double at = phase * n;
                int a = static_cast<int>(at) % n;
                double f = at - std::floor(at);
                px[k] = mix(own[a], own[(a + 1) % n], f * f * (3 - 2 * f));
            }
        }
    } else if (effect == ROCKCAT_EFFECT_RIPPLE) {
        const double life = 1.6, width = 0.012 + fx->o("width") * 0.011, level = fx->o("ring_level") / 100.0;
        const int ring = fx->o("ring");
        fx->rings.erase(std::remove_if(fx->rings.begin(), fx->rings.end(), [&](const kb_fx::ring &r) { return t - r.born > life; }), fx->rings.end());
        for (int i = 0; i < b.leds; ++i) {
            size_t k = static_cast<size_t>(i);
            if (b.x[k] < 0)
                continue;
            double lift = 0, when = 0;
            for (const kb_fx::ring &r : fx->rings) {
                double age = t - r.born, radius = age * 0.42 * speed;
                double off = (std::hypot(b.x[k] - r.x, (b.y[k] - r.y) * b.aspect) - radius) / width;
                double v = std::exp(-off * off) * clamp01(1 - age / life);
                // one light under all the keys: the ring starts on it, so it flashes at once and dies down while the
                // ring runs on to the lights on the sides
                if (k == 0 && !b.key_x.empty())
                    v = std::exp(-age * 4 * std::max(0.3, speed));
                if (v > lift) {
                    lift = v;
                    when = r.born;
                }
            }
            rgb top = ring == 0 ? from_int(fx->o("ring_colour")) : ring == 1 ? mix(from_color(b.base[k]), {1, 1, 1}, 0.35) : hue(when * 0.31 + 0.1);
            px[k] = mix(base_of(fx, b, k), scaled(top, level), lift);
        }
    } else if (effect == ROCKCAT_EFFECT_HEATMAP) {
        const double cool = std::max(2, fx->o("cool")), full = std::max(1, fx->o("presses"));
        for (int i = 0; i < b.leds; ++i) {
            size_t k = static_cast<size_t>(i);
            fx->heat[k] *= std::exp(-dt * 0.693 / cool * 2);
            if (b.x[k] < 0)
                continue;
            // a board that only shows brightness: from the background straight up to full. the colours below are all
            // about as bright as each other, there the first press would already be nearly red hot
            if (b.grey) {
                px[k] = mix(base_of(fx, b, k), {1, 1, 1}, clamp01(fx->heat[k] / full));
                continue;
            }
            // a cold key has the background colour, from there it goes over green and yellow to red
            const rgb ramp[4] = {base_of(fx, b, k), {0.1, 0.9, 0.1}, {1, 0.85, 0}, {1, 0.05, 0}};
            double pos = clamp01(fx->heat[k] / full) * 3;
            int a = std::min(2, static_cast<int>(pos));
            px[k] = mix(ramp[a], ramp[a + 1], pos - a);
        }
    } else if (effect == ROCKCAT_EFFECT_FIRE) {
        const int colours = fx->o("colours");
        const double height = std::min(12, std::max(1, fx->o("height"))) / 12.0;
        rgb own = from_int(fx->o("colour"));
        const rgb ramps[5][4] = {
            {{0.35, 0, 0}, {1, 0.12, 0}, {1, 0.55, 0}, {1, 0.95, 0.55}},      // fire
            {{0, 0.02, 0.35}, {0, 0.25, 1}, {0.15, 0.7, 1}, {0.85, 1, 1}},    // gas flame
            {{0, 0.25, 0}, {0.1, 0.8, 0}, {0.55, 1, 0.1}, {0.9, 1, 0.6}},     // poison green
            {{0.2, 0, 0.3}, {0.55, 0, 0.9}, {0.9, 0.3, 1}, {1, 0.8, 1}},      // purple
            {scaled(own, 0.3), scaled(own, 0.75), own, mix(own, {1, 1, 1}, 0.6)},
        };
        const rgb *ramp = ramps[std::min(4, std::max(0, colours))];
        for (int i = 0; i < b.leds; ++i) {
            size_t k = static_cast<size_t>(i);
            fx->heat[k] *= std::exp(-dt * 3.5);
            if (b.x[k] < 0)
                continue;
            // two layers of noise that climb at different speeds, and the higher up a key sits the more of it gets cut away
            double n = noise(b.x[k] * 9, b.y[k] * 3.2 + t * speed * 1.7) * 0.65 + noise(b.x[k] * 21 + 40, b.y[k] * 6 + t * speed * 3.1) * 0.35;
            double up = 1 - b.y[k];
            double flame = clamp01((n * 1.25 + 0.25 - up * (1.9 - height * 1.35)) * 1.5);
            if (fx->o("sparks"))
                flame = clamp01(flame + std::min(1.0, fx->heat[k]) * 0.9);
            double pos = flame * 3;
            int a = std::min(2, static_cast<int>(pos));
            // where nothing burns the key has its background, the flame takes over the brighter it gets
            px[k] = mix(base_of(fx, b, k), mix(ramp[a], ramp[a + 1], pos - a), clamp01(flame * 2.2));
        }
    } else if (effect == ROCKCAT_EFFECT_DRIP) {
        const rgb drop_colour = from_int(fx->o("drop_colour")), pool_colour = from_int(fx->o("pool_colour"));
        // a held key lets go of another drop every now and then, if its told to
        if (fx->o("mode") == 1)
            for (int i = 0; i < b.leds; ++i) {
                size_t k = static_cast<size_t>(i);
                if (fx->held[k] && b.x[k] >= 0 && t - fx->dripped[k] > 0.22 / speed) {
                    fx->drops.push_back({b.x[k], b.y[k], 0.15});
                    fx->dripped[k] = t;
                }
            }
        // drops fall faster the longer they fall, and what reaches the water makes it rise where it lands
        for (kb_fx::drop &d : fx->drops) {
            d.speed += dt * 2.6 * speed;
            d.y += d.speed * dt * speed;
        }
        auto column = [](double x) { return std::min(COLUMNS - 1, std::max(0, static_cast<int>(x * COLUMNS))); };
        for (auto it = fx->drops.begin(); it != fx->drops.end();) {
            double surface = 1.04 - fx->pool[static_cast<size_t>(column(it->x))];
            if (it->y >= surface) {
                fx->pool[static_cast<size_t>(column(it->x))] += 0.085;
                it = fx->drops.erase(it);
            } else {
                ++it;
            }
        }
        // water finds its level, and drains
        std::vector<double> next = fx->pool;
        for (int c = 0; c < COLUMNS; ++c) {
            double l = fx->pool[static_cast<size_t>(std::max(0, c - 1))], r = fx->pool[static_cast<size_t>(std::min(COLUMNS - 1, c + 1))];
            next[static_cast<size_t>(c)] += ((l + r) / 2 - fx->pool[static_cast<size_t>(c)]) * std::min(1.0, dt * 6);
        }
        for (double &v : next)
            v = std::min(1.1, std::max(0.0, v - dt * fx->o("drain") * 0.006));
        fx->pool = next;
        for (int i = 0; i < b.leds; ++i) {
            size_t k = static_cast<size_t>(i);
            if (b.x[k] < 0)
                continue;
            rgb c = base_of(fx, b, k);
            // how far the water stands over this key. the bottom row is under water as soon as there is any, and dry
            // again once the pool has drained: nothing stays lit down there
            double depth = fx->pool[static_cast<size_t>(column(b.x[k]))] - (1 - b.y[k]);
            if (depth > 0)
                c = mix(c, pool_colour, clamp01(depth * 14));
            for (const kb_fx::drop &d : fx->drops) {
                if (std::fabs(d.x - b.x[k]) > 0.03)
                    continue;
                // the drop itself, and a short tail above it
                double above = d.y - b.y[k];
                if (above > -0.09 && above < 0.3)
                    c = mix(c, drop_colour, above < 0 ? 1 + above / 0.09 : clamp01(1 - above / 0.3) * 0.8);
            }
            px[k] = c;
        }
    } else if (effect == ROCKCAT_EFFECT_EQUALIZER) {
        double band[BANDS] = {}, loud = 0;
        hear(fx, &loud);
        // how reactive: every bar runs after its band, up four times as fast as down. at 1 it takes its time (a bar
        // needs over a second to fall), at 20 it is where the sound is on the next frame
        const double fall = 0.6 * std::pow(1.28, std::max(1, fx->o("react"))), rise = fall * 4;
        for (int i = 0; i < BANDS; ++i) {
            double to = fx->heard[i], &at = fx->bars[i];
            at += (to - at) * (1 - std::exp(-dt * (to > at ? rise : fall)));
        }
        // how pointy: at 20 every band stands for itself, below that each one gets mixed with its neighbours, wider and
        // wider, until whats left at 0 is a few soft hills
        const double wide = (20 - std::min(20, fx->o("sharp"))) * 0.2;
        for (int i = 0; i < BANDS; ++i) {
            if (wide < 0.05) {
                band[i] = fx->bars[i];
                continue;
            }
            double sum = 0, weight = 0;
            for (int j = 0; j < BANDS; ++j) {
                double w = std::exp(-(i - j) * (i - j) / (2 * wide * wide));
                sum += fx->bars[j] * w;
                weight += w;
            }
            band[i] = sum / weight;
        }
        const double gain = fx->o("gain") / 10.0;
        // a mouse, or a keyboard on "Volume only": the whole thing shows how loud it is. the settings of the one are m_...,
        // of the other v_..., the keyboard has no bars here (it has the real ones)
        const bool volume_only = b.mouse || fx->o("style") == 2;
        auto vo = [&](const char *key) { return fx->o((std::string(b.mouse ? "m_" : "v_") + key).c_str()); };
        if (volume_only) {
            // a mouse: how loud the chosen frequencies are, half the average and half the loudest band, so one shrill
            // tone counts and so does a full mix
            auto loudness = [&](int from, int to) {
                double sum = 0, top = 0;
                for (int i = from; i < to; ++i) {
                    sum += fx->bars[i];
                    top = std::max(top, fx->bars[i]);
                }
                return clamp01((0.5 * sum / std::max(1, to - from) + 0.5 * top) * gain * 1.3);
            };
            // two bars: the lower half of the chosen frequencies on the left, the upper half on the right
            const double level = loudness(0, BANDS), lows = loudness(0, BANDS / 2), highs = loudness(BANDS / 2, BANDS);
            const double floor_level = vo("floor") / 100.0;
            const int mstyle = vo("style");
            const bool flip = vo("flip") != 0;
            const rgb quiet = from_int(vo("quiet")), loud_c = from_int(vo("loud"));
            // the meter goes from the back of the mouse to the front. lights that all sit at one height (a mouse without
            // a picture of where they are) go by their order instead
            double y0 = 1e9, y1 = -1e9;
            for (int i = 0; i < b.leds; ++i)
                if (b.x[static_cast<size_t>(i)] >= 0) {
                    y0 = std::min(y0, b.y[static_cast<size_t>(i)]);
                    y1 = std::max(y1, b.y[static_cast<size_t>(i)]);
                }
            const double fade_s = vo("fade") * 0.05, step = fade_s > 0 ? dt / fade_s : 1;
            // the whole mouse in one go (brightness, colour, both): the level glides instead of jumping
            fx->shown_level += (level - fx->shown_level) * (fade_s > 0 ? 1 - std::exp(-dt / fade_s) : 1.0);
            const double smooth = clamp01(fx->shown_level);
            const bool rainbow = vo("rainbow") != 0, spread = rainbow && vo("rainbow_way") == 1;
            // (the other way around: from the start backwards round the wheel, red to violet to blue in place of red to yellow to green)
            const double hue0 = vo("hue") / 360.0, span = vo("range") / 360.0 * (vo("reverse") ? -1 : 1);
            // the colour for that much volume (0 to 1): quiet to loud colour, or that far around the wheel. spread puts
            // the lights further up the mouse further around it, a third of the range from the back to the front
            auto colour_at = [&](double v, double up) {
                return rainbow ? hue(hue0 + span * clamp01(v + (spread ? up / 3 : 0))) : mix(quiet, loud_c, v);
            };
            // a keyboard with a few big lights: at which heights its side lights sit, from the bottom up. thats the steps a
            // bar has there. the light under the keys is none of them, it would be the lowest one and never go out
            const bool zoned = !b.key_x.empty();
            std::vector<double> steps;
            for (size_t k = 1; zoned && k < b.y.size(); ++k)
                if (b.x[k] >= 0 && std::none_of(steps.begin(), steps.end(), [&](double y) { return std::fabs(y - b.y[k]) < 0.02; }))
                    steps.push_back(b.y[k]);
            std::sort(steps.rbegin(), steps.rend());
            for (int i = 0; i < b.leds; ++i) {
                size_t k = static_cast<size_t>(i);
                if (b.x[k] < 0)
                    continue;
                if (zoned && i == 0 && fx->o("m_keys")) {
                    px[k] = fx->o("m_keys") == 1 ? from_color(b.base[k]) : rgb{0, 0, 0};
                    continue;
                }
                // up = how far up the mouse this light sits, from the back to the front. lights level with each other
                // (the two side strips of a Kone AIMO) count the same
                const double up = y1 - y0 > 0.01 ? (y1 - b.y[k]) / (y1 - y0) : (b.leds > 1 ? static_cast<double>(i) / (b.leds - 1) : 1);
                rgb c;
                if (mstyle == 0) {
                    // (with the rainbow on the colour comes from it and not from the colours of the lights)
                    c = scaled(rainbow ? colour_at(smooth, up) : from_color(b.base[k]), floor_level + (1 - floor_level) * smooth);
                } else if (mstyle == 1) {
                    c = colour_at(smooth, up);
                } else if (mstyle == 2) {
                    // one after the other: the lower half of the volume brings the quiet colour up to full brightness,
                    // the upper half turns it into the loud one
                    const double bright = clamp01(smooth * 2), turn = clamp01(smooth * 2 - 1);
                    c = scaled(colour_at(turn, up), floor_level + (1 - floor_level) * bright);
                } else if (b.strips) {
                    double &lit = fx->lit[k];
                    double want;
                    if (mstyle == 4) {
                        // each side is a bar that starts in the middle, strip after strip fills up
                        const int side = std::max(1, b.leds / 2), step_no = std::max(0, i < side ? side - 1 - i : i - (b.leds - side));
                        want = clamp01((i < side ? lows : highs) * side - (flip ? side - 1 - step_no : step_no));
                    } else {
                        const int part = flip ? b.leds - 1 - i : i;
                        want = loudness(part * BANDS / b.leds, (part + 1) * BANDS / b.leds);
                    }
                    lit += (want - lit) * (fade_s > 0 ? 1 - std::exp(-dt / fade_s) : 1.0);
                    c = mix(scaled(rainbow ? hue(hue0) : quiet, floor_level), rainbow ? hue(hue0 + span * lit) : mix(quiet, loud_c, lit), lit);
                } else {
                    // a bar: two bars each go up their own side, what sits in the middle (the wheel) is the top of both
                    const bool two = mstyle == 4;
                    const double mine = !two ? level : b.x[k] < 0.4 ? lows : b.x[k] > 0.6 ? highs : std::max(lows, highs);
                    double &lit = fx->lit[k];
                    // (a light on each side has no way from back to front at all: each one is a whole bar by itself)
                    if (zoned || b.sides) {
                        // two lights on top of each other are too few to go on and off as the bar passes: each one fills
                        // up over its part of the volume. m_split says how much the parts overlap or how far they are apart.
                        // music jumps from quiet to loud in no time, without a gap both mostly move at once.
                        // the light under the keys goes along with the whole volume
                        double from = 0, part = 1;
                        if (i > 0 && steps.size() > 1) {
                            size_t step_no = 0;
                            while (step_no + 1 < steps.size() && std::fabs(steps[step_no] - b.y[k]) >= 0.02)
                                ++step_no;
                            if (flip)
                                step_no = steps.size() - 1 - std::min(step_no, steps.size() - 1);
                            const double apart = clamp01(fx->o("m_split") / 100.0) * 2, share = 1 / static_cast<double>(steps.size());
                            part = 1 - std::min(1.0, apart) * (1 - share);
                            from = (1 - part) * static_cast<double>(step_no) / static_cast<double>(steps.size() - 1);
                            // the gap: the ones further up start later. the lowest keeps its part, with less it would be
                            // full from the first note on and just stand there
                            if (apart > 1 && step_no > 0) {
                                const double later = share * 0.6 * (apart - 1);
                                from += later;
                                part -= later;
                            }
                        }
                        lit += (clamp01((mine - from) / part) - lit) * (fade_s > 0 ? 1 - std::exp(-dt / fade_s) : 1.0);
                        // every light goes all the way from quiet to loud while it fills up. by its place in the bar the lower
                        // ones would only turn from a dim quiet colour to a bright one, next to the upper ones nobody sees that
                        px[k] = mix(scaled(rainbow ? hue(hue0) : quiet, floor_level), rainbow ? hue(hue0 + span * lit) : mix(quiet, loud_c, lit), lit);
                        continue;
                    }
                    const double along = flip ? 1 - up : up;
                    const bool on = mine > 0.02 && along <= mine;
                    lit = on ? std::min(1.0, lit + step) : std::max(0.0, lit - step);
                    // (along a bar the colour already runs from the back to the front, spread or not)
                    c = mix(scaled(rainbow ? hue(hue0) : quiet, floor_level), rainbow ? hue(hue0 + span * along) : mix(quiet, loud_c, along), lit);
                }
                px[k] = c;
            }
        }
        const int style = volume_only ? -1 : fx->o("style");
        const rgb bar = from_int(fx->o("bar_colour")), peak = from_int(fx->o("peak_colour"));
        // how long a key takes from background to bar and back, so a bar that hovers around a key does not make it
        // flicker. 0 = there at once, 20 = a whole second
        const double fade = fx->o("fade") * 0.05, step = fade > 0 ? dt / fade : 1;
        // a board whose keys are only lit or dark (Ryos MK Pro): a dimmed background is no background there, the engine
        // turns anything under about half off. so the background is the whole board lit while nothing plays and dark
        // while the bars run, a second of quiet before it comes back so a pause in a song does not flash it on. a
        // background brightness of 0 keeps it dark
        double top_band = 0;
        for (int i = 0; i < BANDS; ++i)
            top_band = std::max(top_band, band[i] * gain);
        if (top_band > 0.03 || loud > 0.01)
            fx->quiet_since = -1;
        else if (fx->quiet_since < 0)
            fx->quiet_since = t;
        const bool resting = fx->quiet_since >= 0 && t - fx->quiet_since > 1.0;
        auto background = [&](size_t k) {
            if (!b.on_off)
                return base_of(fx, b, k);
            return resting && fx->o("base_level") > 0 ? rgb{1, 1, 1} : rgb{0, 0, 0};
        };
        for (int i = 0; i < b.leds && !volume_only; ++i) {
            size_t k = static_cast<size_t>(i);
            if (b.x[k] < 0)
                continue;
            rgb c = background(k);
            double at = clamp01(b.x[k]) * (BANDS - 1);
            int lo = static_cast<int>(at);
            double v = clamp01((band[lo] + (band[std::min(BANDS - 1, lo + 1)] - band[lo]) * (at - lo)) * gain);
            if (style == 2) {
                c = mix(c, bar, clamp01(loud * gain * 1.4));
            } else {
                // a bar stands on the bottom row (or hangs from the top one) and gets as long as its band is loud
                double up = fx->o("flip") ? b.y[k] : 1 - b.y[k];
                const bool on = v > 0.03 && up <= v * 1.05;
                if (on)
                    fx->lit_as[k] = style == 1 ? hue(b.x[k] * 0.85) : mix(bar, peak, clamp01(up / std::max(v, 0.05)) * clamp01(up * 1.4));
                double &lit = fx->lit[k];
                lit = on ? std::min(1.0, lit + step) : std::max(0.0, lit - step);
                c = mix(c, fx->lit_as[k], lit);
            }
            if (fx->o("follow"))
                c = scaled(c, 0.25 + 0.75 * clamp01(loud * gain * 1.6));
            px[k] = c;
        }
    } else if (effect == ROCKCAT_EFFECT_COLOR_FLOW) {
        // everything the same colour, wandering around the colour wheel. no steps: thats the whole point of doing it here
        rgb c = scaled(hue(t * speed * 0.08), fx->o("level") / 100.0);
        for (size_t k = 0; k < px.size(); ++k)
            px[k] = c;
    } else if (effect == ROCKCAT_EFFECT_FULLY_LIT || effect == ROCKCAT_EFFECT_BLINKING || effect == ROCKCAT_EFFECT_BREATHING ||
               effect == ROCKCAT_EFFECT_HEARTBEAT || effect == ROCKCAT_EFFECT_IMPULSE) {
        // the keyboards own ones: the key colours, the whole board going up and down the same way
        double f = 1;
        const double phase = std::fmod(t * speed * 0.5, 1.0);
        if (effect == ROCKCAT_EFFECT_BLINKING) {
            f = phase < 0.5 ? 1 : 0;
        } else if (effect == ROCKCAT_EFFECT_BREATHING) {
            f = 0.5 - 0.5 * std::cos(2 * PI * phase);
        } else if (effect == ROCKCAT_EFFECT_HEARTBEAT) {
            // two beats close together, the second one weaker, then a rest
            auto beat = [&](double at) { return std::exp(-std::pow((phase - at) / 0.045, 2)); };
            f = std::max(beat(0.1), 0.7 * beat(0.3));
        } else if (effect == ROCKCAT_EFFECT_IMPULSE) {
            // flares up quickly and dies down slowly
            f = phase < 0.08 ? phase / 0.08 : std::exp(-(phase - 0.08) * 5);
        }
        const double top = fx->o("level") / 100.0, low = effect == ROCKCAT_EFFECT_FULLY_LIT ? top : fx->o("low") / 100.0;
        for (int i = 0; i < b.leds; ++i) {
            size_t k = static_cast<size_t>(i);
            if (b.x[k] >= 0)
                px[k] = scaled(from_color(b.base[k]), low + (top - low) * f);
        }
    } else if (effect == ROCKCAT_EFFECT_FADE) {
        // a key lights up in its colour when pressed and fades out again
        const double glow = std::max(1, fx->o("glow")) * 0.1, low = fx->o("low") / 100.0;
        for (int i = 0; i < b.leds; ++i) {
            size_t k = static_cast<size_t>(i);
            if (b.x[k] < 0)
                continue;
            const double f = fx->held[k] ? 1 : clamp01(1 - (t - fx->pressed[k]) / glow);
            px[k] = scaled(from_color(b.base[k]), low + (1 - low) * f);
        }
    } else if (effect == ROCKCAT_EFFECT_LASER) {
        // a key press sends a beam along its row. the head runs ahead and leaves a tail that dies away behind it
        const int beam = fx->o("beam"), ways = fx->o("ways");
        const double run = 1.5 * speed, tail = 0.04 + std::min(12, std::max(1, fx->o("length"))) * 0.035;
        fx->rings.erase(std::remove_if(fx->rings.begin(), fx->rings.end(), [&](const kb_fx::ring &r) { return (t - r.born) * run > 1.1 + tail * 5; }),
                        fx->rings.end());
        for (int i = 0; i < b.leds; ++i) {
            size_t k = static_cast<size_t>(i);
            if (b.x[k] < 0)
                continue;
            double lift = 0, when = 0;
            for (const kb_fx::ring &r : fx->rings) {
                if (row_of(b.y[k]) != row_of(r.y))
                    continue;
                const double side = b.x[k] - r.x;
                if ((ways == 1 && side < -0.01) || (ways == 2 && side > 0.01))
                    continue;
                const double far = std::fabs(side), head = (t - r.born) * run;
                if (far > head + 0.03)
                    continue;
                const double v = far > head ? 1 - (far - head) / 0.03 : std::exp(-(head - far) / tail);
                if (v > lift) {
                    lift = v;
                    when = r.born;
                }
            }
            rgb top = beam == 0 ? from_int(fx->o("beam_colour")) : beam == 1 ? mix(from_color(b.base[k]), {1, 1, 1}, 0.35) : hue(when * 0.31 + 0.1);
            // the head itself burns nearly white
            px[k] = mix(base_of(fx, b, k), mix(top, {1, 1, 1}, clamp01((lift - 0.8) * 3)), clamp01(lift));
        }
    } else if (effect == ROCKCAT_EFFECT_FERROFLUID) {
        // a heavy fluid as a couple of dozen bits with weight. a held key is a magnet under the board: its pull gets
        // stronger the closer a bit is, so the fluid speeds up on its way in, shoots past, swings back and only comes to
        // rest after a few wobbles (how many is the thickness). the bits push each other apart when they get too close
        // and hold together a little further out, which is what keeps it one blob and not a point. with no magnet it
        // falls to the bottom and slops there, or just stays. lengths in board widths, so y gets the aspect
        const size_t amount = static_cast<size_t>(std::min(24, std::max(3, fx->o("amount")))) * 2;
        const double high = b.aspect;
        if (fx->blobs.size() != amount) {
            fx->blobs.clear();
            for (size_t i = 0; i < amount; ++i)
                fx->blobs.push_back({0.3 + 0.4 * (i + 0.5) / amount, high * (0.9 + 0.1 * ((i * 7) % 5) / 5.0), 0, 0});
        }
        std::vector<size_t> held;
        for (int i = 0; i < b.leds; ++i)
            if (fx->held[static_cast<size_t>(i)] && b.x[static_cast<size_t>(i)] >= 0)
                held.push_back(static_cast<size_t>(i));
        // more than one magnet: the bits get shared out between them, each to the nearest one that still has room,
        // so two held keys each get their half and the blob tears in two. shared out again only when the keys change
        if (held != fx->shared) {
            fx->shared = held;
            std::vector<size_t> room(held.size(), held.empty() ? 0 : (amount + held.size() - 1) / held.size());
            std::vector<char> done(amount, 0);
            for (kb_fx::blob &bl : fx->blobs)
                bl.to = -1;
            for (size_t round = 0; round < amount && !held.empty(); ++round) {
                // the bit that is nearest to any magnet with room goes first, the far ones take what is left
                double best = 1e9;
                size_t who = 0, where = 0;
                for (size_t i = 0; i < amount; ++i) {
                    if (done[i])
                        continue;
                    for (size_t m = 0; m < held.size(); ++m) {
                        if (!room[m])
                            continue;
                        const double d = std::hypot(b.x[held[m]] - fx->blobs[i].x, b.y[held[m]] * high - fx->blobs[i].y);
                        if (d < best) {
                            best = d;
                            who = i;
                            where = m;
                        }
                    }
                }
                done[who] = 1;
                --room[where];
                fx->blobs[who].to = static_cast<int>(where);
            }
        }
        const double pull = 0.12 * std::max(1, fx->o("pull")), drag = 0.35 * std::max(1, fx->o("thick"));
        const double weight = fx->o("rest") == 0 || !held.empty() ? 1.6 : 0, near = 0.045, soft = 0.004;
        const int steps = 6;
        const double step = std::min(dt, 0.05) * speed / steps;
        std::vector<double> ax(amount), ay(amount);
        for (int n = 0; n < steps; ++n) {
            for (size_t i = 0; i < amount; ++i) {
                const kb_fx::blob &bl = fx->blobs[i];
                // a magnet wins over the weight easily close by and loses far away
                double fx_ = 0, fy = held.empty() ? weight : weight * 0.25;
                for (size_t m = 0; m < held.size(); ++m) {
                    const size_t key = held[m];
                    const double dx = b.x[key] - bl.x, dy = b.y[key] * high - bl.y, d2 = dx * dx + dy * dy + soft, d = std::sqrt(d2);
                    // felt all over the board (a real one would not reach that far, but then nothing would ever
                    // happen), and a lot stronger close by: thats where the speed comes from that carries it past.
                    // a magnet that is not the bits own only tugs at it a little
                    const double f = pull * (0.6 + 0.08 / (d2 + 0.006)) * (bl.to == static_cast<int>(m) || bl.to < 0 ? 1 : 0.12);
                    fx_ += dx / d * f;
                    fy += dy / d * f;
                }
                for (size_t j = 0; j < amount; ++j) {
                    if (j == i)
                        continue;
                    const double dx = bl.x - fx->blobs[j].x, dy = bl.y - fx->blobs[j].y, d = std::sqrt(dx * dx + dy * dy) + 1e-6;
                    // too close: apart, hard. a bit further out: together, gently. beyond that they dont know of each other
                    // (and only bits of the same magnet hold together, or two halves would never let go of each other)
                    const bool same = bl.to == fx->blobs[j].to;
                    const double f = d < near ? 90 * (near - d) / near : same && d < near * 2.2 ? -6 * (d - near) / near : 0;
                    fx_ += dx / d * f;
                    fy += dy / d * f;
                }
                ax[i] = fx_ - bl.vx * drag;
                ay[i] = fy - bl.vy * drag;
            }
            for (size_t i = 0; i < amount; ++i) {
                kb_fx::blob &bl = fx->blobs[i];
                bl.vx = std::min(4.0, std::max(-4.0, bl.vx + ax[i] * step));
                bl.vy = std::min(4.0, std::max(-4.0, bl.vy + ay[i] * step));
                bl.x += bl.vx * step;
                bl.y += bl.vy * step;
                // the tub: it slops against the sides and the bottom and loses most of its speed there
                if (bl.x < 0.01) { bl.x = 0.01; bl.vx = std::fabs(bl.vx) * 0.35; }
                if (bl.x > 0.99) { bl.x = 0.99; bl.vx = -std::fabs(bl.vx) * 0.35; }
                if (bl.y < 0) { bl.y = 0; bl.vy = std::fabs(bl.vy) * 0.35; }
                if (bl.y > high) { bl.y = high; bl.vy = -std::fabs(bl.vy) * 0.35; }
            }
        }
        const rgb fluid = from_int(fx->o("fluid_colour"));
        const double shine = fx->o("shine") / 100.0, size = 0.034;
        const int spikes = fx->o("spikes");
        for (int i = 0; i < b.leds; ++i) {
            size_t k = static_cast<size_t>(i);
            if (b.x[k] < 0)
                continue;
            const double kx = b.x[k], ky = b.y[k] * high;
            double field = 0;
            for (const kb_fx::blob &bl : fx->blobs) {
                const double dx = kx - bl.x, dy = ky - bl.y;
                field += size * size / (dx * dx + dy * dy + 0.0004);
            }
            // over a magnet the fluid stands up in spikes: around the magnet the edge of the blob goes in and out,
            // more the nearer the magnet is, and slowly turns. the tips are what catches the light
            double bristle = 0, tip = 0;
            for (size_t key : held) {
                const double dx = kx - b.x[key], dy = ky - b.y[key] * high, d = std::sqrt(dx * dx + dy * dy);
                const double reach = std::exp(-d / 0.09);
                const double star = 0.5 + 0.5 * std::cos(spikes * std::atan2(dy, dx) + t * 0.6);
                if (reach * star > bristle) {
                    bristle = reach * star;
                    tip = reach * star * star;
                }
            }
            if (spikes > 0)
                field *= 0.55 + 1.5 * bristle + (held.empty() ? 0.45 : 0.15);
            const double body = clamp01((field - 0.75) / 0.6), core = clamp01((field - 2.4) / 3.0);
            const rgb c = mix(scaled(fluid, 0.55 + 0.45 * core), {1, 1, 1}, clamp01(tip * body * 1.4) * shine);
            px[k] = mix(base_of(fx, b, k), c, body);
        }
    } else if (effect == ROCKCAT_EFFECT_WATER) {
        // a tub of water that somebody rocks from side to side. the water is a row of columns, each as high as the
        // water stands there, and between two neighbours it flows: downhill, and to the side the tub is tipped to.
        // whatever leaves one column arrives in the next, so it piles up against the walls, runs back and sloshes.
        // rocking by itself is a slow tipping to and fro near the pace the tub sloshes at anyway, typing adds to it
        std::vector<double> &h = fx->wave_h, &u = fx->wave_v;
        const double level = fx->o("level") / 100.0;
        if (fx->water_level < 0) {
            std::fill(h.begin(), h.end(), level);
            std::fill(u.begin(), u.end(), 0);
        } else if (level != fx->water_level) {
            for (double &one : h)
                one = std::max(0.0, one + level - fx->water_level);
        }
        fx->water_level = level;
        fx->shake *= std::exp(-dt * 0.9);
        const double gravity = 2.4 * speed * speed, calm = 0.1 * std::max(1, fx->o("calm"));
        // a wave crosses the tub in one over sqrt(gravity x depth), there and back is one slosh
        const double pace = std::sqrt(gravity * std::max(0.1, level)) / 2;
        const double rock = fx->o("rock") * 0.022, wild = std::min(1.0, fx->shake / 6) * fx->o("typing") * 0.03;
        const double tip = gravity * (rock + wild) * std::sin(2 * PI * pace * 0.92 * t);
        const int steps = 8;
        const double part = std::min(dt, 0.05) / steps, dx = 1.0 / WAVE_COLUMNS, fastest = 0.3 * dx / part;
        for (int n = 0; n < steps; ++n) {
            // u[c] is how fast the water moves from column c to c + 1, the last one is the wall and stays 0
            for (int c = 0; c + 1 < WAVE_COLUMNS; ++c) {
                const size_t i = static_cast<size_t>(c);
                u[i] += (-gravity * (h[i + 1] - h[i]) / dx + tip) * part;
                u[i] *= std::exp(-calm * part);
                u[i] = std::min(fastest, std::max(-fastest, u[i]));
            }
            u[WAVE_COLUMNS - 1] = 0;
            for (int c = 0; c + 1 < WAVE_COLUMNS; ++c) {
                const size_t i = static_cast<size_t>(c);
                // what moves is what the column it comes from has, and never more than a quarter of it at once
                const double from = u[i] > 0 ? h[i] : h[i + 1];
                double moved = u[i] * from * part / dx;
                moved = std::min(from * 0.25, std::max(-from * 0.25, moved));
                h[i] -= moved;
                h[i + 1] += moved;
            }
        }
        const rgb water = from_int(fx->o("water_colour")), foam = from_int(fx->o("foam_colour"));
        for (int i = 0; i < b.leds; ++i) {
            size_t k = static_cast<size_t>(i);
            if (b.x[k] < 0)
                continue;
            const double at = clamp01(b.x[k]) * (WAVE_COLUMNS - 1);
            const int lo = static_cast<int>(at), hi = std::min(WAVE_COLUMNS - 1, lo + 1);
            const double surface = h[static_cast<size_t>(lo)] * (1 - (at - lo)) + h[static_cast<size_t>(hi)] * (at - lo);
            const double rush = std::fabs(u[static_cast<size_t>(std::min(lo, WAVE_COLUMNS - 2))]);
            // how far under the surface the key sits, in board heights. a row is about a sixth, so the edge is soft
            const double under = surface - (1 - b.y[k]);
            const double wet = clamp01(under / 0.16 + 0.5);
            rgb c = mix(scaled(water, 0.4), water, clamp01(1 - under / 0.7));
            // foam where the water is on top and in a hurry or piled up high, and all through where it slams into a wall
            const double crest = clamp01(1 - std::fabs(under) / 0.14) * clamp01(0.15 + rush * 1.6 + (surface - level) * 2.5);
            const double churn = clamp01((surface - level - 0.22) * 3) * clamp01(1 - under / 0.5);
            px[k] = mix(base_of(fx, b, k), mix(c, foam, clamp01(crest + churn * 0.6)), wet);
        }
    } else if (effect == ROCKCAT_EFFECT_SPOTLIGHT) {
        // a few round spots of light with somebody at each lamp. a held key gets a spot: the keys that went down last,
        // one spot each, as many as there are lamps. a lamp follows its key the way a hand moves a lamp, quick and
        // without swinging past. the lamps that have no key are off, sweep the board on their own or stay put
        const size_t amount = static_cast<size_t>(std::min(8, std::max(1, fx->o("amount"))));
        const int rest = fx->o("rest"), colours = fx->o("spot_colour");
        const double radius = 0.03 + std::min(12, std::max(1, fx->o("size"))) * 0.012;
        if (fx->blobs.size() != amount) {
            fx->blobs.clear();
            // (the hiding ones start where they hide: well above the board)
            for (size_t i = 0; i < amount; ++i)
                fx->blobs.push_back({(i + 0.5) / amount, rest == 3 ? -1.0 : 0.5, 0, 0});
        }
        // hiding: the place just beyond the edge that is nearest to a spot on the board, far enough out that nothing
        // of the lamp shows. near a corner thats out through the corner. lengths in board widths, so y gets the aspect
        const double out_x = radius * 1.5, out_y = radius * 1.5 / std::max(0.05, b.aspect);
        auto beyond = [&](double x, double y, double *ox, double *oy) {
            const double left = x, right = 1 - x, top = y * b.aspect, bottom = (1 - y) * b.aspect;
            const double side = std::min(left, right), level = std::min(top, bottom);
            *ox = x;
            *oy = y;
            if (side <= level || std::fabs(side - level) < 0.06)
                *ox = left < right ? -out_x : 1 + out_x;
            if (level < side || std::fabs(side - level) < 0.06)
                *oy = top < bottom ? -out_y : 1 + out_y;
        };
        auto hidden = [](const kb_fx::blob &sp) { return sp.x < 0 || sp.x > 1 || sp.y < 0 || sp.y > 1; };
        std::vector<size_t> held;
        for (int i = 0; i < b.leds; ++i)
            if (fx->held[static_cast<size_t>(i)] && b.x[static_cast<size_t>(i)] >= 0)
                held.push_back(static_cast<size_t>(i));
        std::sort(held.begin(), held.end(), [&](size_t l, size_t r) { return fx->pressed[l] > fx->pressed[r]; });
        // a lamp stays on its key for as long as the key is held. a new key takes a lamp that has none (one that is
        // off before one that wanders), and when all are busy the lamp of the key that has been down the longest
        for (kb_fx::blob &sp : fx->blobs)
            if (sp.to >= 0 && (sp.to >= b.leds || !fx->held[static_cast<size_t>(sp.to)]))
                sp.to = -1;
        for (size_t key : held) {
            bool lit_already = false;
            kb_fx::blob *take = nullptr;
            for (kb_fx::blob &sp : fx->blobs) {
                lit_already = lit_already || sp.to == static_cast<int>(key);
                if (sp.to < 0 && (!take || sp.lit < take->lit))
                    take = &sp;
            }
            if (lit_already)
                continue;
            if (!take)
                for (kb_fx::blob &sp : fx->blobs)
                    if (fx->pressed[static_cast<size_t>(sp.to)] < fx->pressed[key] &&
                        (!take || fx->pressed[static_cast<size_t>(sp.to)] < fx->pressed[static_cast<size_t>(take->to)]))
                        take = &sp;
            if (take)
                take->to = static_cast<int>(key);
        }
        const double quick = 9 * speed, step = std::min(dt, 0.05);
        for (size_t i = 0; i < amount; ++i) {
            kb_fx::blob &sp = fx->blobs[i];
            const bool has_key = sp.to >= 0;
            double tx = sp.x, ty = sp.y;
            if (has_key) {
                tx = b.x[static_cast<size_t>(sp.to)];
                ty = b.y[static_cast<size_t>(sp.to)];
                if (rest == 3 && hidden(sp) && !sp.called) {
                    // called from its hiding place: it comes in over the edge that is nearest to the key, whichever
                    // edge it left by the last time
                    beyond(tx, ty, &sp.x, &sp.y);
                    sp.vx = sp.vy = 0;
                } else if (rest != 3 && sp.lit < 0.05) {
                    // a lamp that was off comes on where it is needed, it does not travel there in the dark
                    sp.x = tx;
                    sp.y = ty;
                    sp.vx = sp.vy = 0;
                }
            } else if (rest == 3) {
                // and leaves by the edge that is nearest to where it is now
                if (!hidden(sp))
                    beyond(sp.x, sp.y, &tx, &ty);
            } else if (rest == 1) {
                // long sweeps from edge to edge, every lamp at its own pace and never the same way twice
                const double a = 0.21 + 0.13 * hash2(static_cast<int>(i), 1), c = 0.17 + 0.11 * hash2(static_cast<int>(i), 2);
                tx = 0.5 + 0.47 * std::sin(t * speed * a * 2 + i * 2.1) * std::cos(t * speed * a * 0.37 + i);
                ty = 0.5 + 0.5 * std::sin(t * speed * c * 2 + i * 1.3 + 0.7);
            }
            const double on = has_key || rest != 0 ? 1 : 0;
            sp.lit += (on - sp.lit) * (1 - std::exp(-step * (on > sp.lit ? 14 : 5)));
            sp.called = has_key;
            // (a lamp that wanders is led there more gently than one that jumps to a key, and coming in over the edge
            // or leaving is something to be seen, not a blink)
            const double w = rest == 3 ? quick * 0.55 : has_key ? quick : quick * 0.35;
            sp.vx += (w * w * (tx - sp.x) - 2 * w * sp.vx) * step;
            sp.vy += (w * w * (ty - sp.y) - 2 * w * sp.vy) * step;
            sp.x += sp.vx * step;
            sp.y += sp.vy * step;
        }
        const rgb one = from_int(fx->o("colour"));
        const double shine = fx->o("shine") / 100.0;
        for (int i = 0; i < b.leds; ++i) {
            size_t k = static_cast<size_t>(i);
            if (b.x[k] < 0)
                continue;
            rgb c = base_of(fx, b, k);
            for (size_t j = 0; j < amount; ++j) {
                const kb_fx::blob &sp = fx->blobs[j];
                if (sp.lit < 0.01)
                    continue;
                const double d = std::hypot(b.x[k] - sp.x, (b.y[k] - sp.y) * b.aspect) / radius;
                // a disc with a soft edge, and a middle that is hotter than the rest of it
                const double in = clamp01((1.15 - d) / 0.45) * sp.lit, hot = clamp01(1 - d / 0.5);
                const rgb light = colours == 1 ? hue(j / static_cast<double>(amount) + 0.08) : colours == 2 ? mix(from_color(b.base[k]), {1, 1, 1}, 0.3) : one;
                c = mix(c, mix(light, {1, 1, 1}, hot * shine), in);
            }
            px[k] = c;
        }
    } else if (effect == ROCKCAT_EFFECT_BANNER) {
        draw_banner(fx, b, t, dt, speed, px);
    } else if (effect == ROCKCAT_EFFECT_STROBE) {
        // flips when its due and never twice in one frame. going by the clock alone would skip flips on a device that
        // cant keep up and look like random stutter, this way it just flashes as fast as the device lets it
        const double half = 0.5 / std::min(50, std::max(1, fx->o("rate")));
        if (fx->strobe_due < 0) {
            fx->strobe_second = false;
            fx->strobe_due = t + half;
        } else if (t >= fx->strobe_due - 0.0005) {
            fx->strobe_second = !fx->strobe_second;
            // (a late one is made up for, but the next never comes sooner than 8 ms)
            fx->strobe_due = std::max(fx->strobe_due + half, t + 0.008);
        }
        // somebody turned it up: no waiting for the end of a slow flash. (the millisecond is for flips that came a hair
        // early, without it each of those would move the next one forward too and 50 becomes 53)
        fx->strobe_due = std::min(fx->strobe_due, t + half + 0.001);
        fx->strobe_left = fx->strobe_due - t;
        const rgb c = from_int(fx->o(fx->strobe_second ? "colour2" : "colour1"));
        for (int i = 0; i < b.leds; ++i)
            if (b.x[static_cast<size_t>(i)] >= 0)
                px[static_cast<size_t>(i)] = c;
    } else if (effect == ROCKCAT_EFFECT_RAIN) {
        const bool snow = fx->o("style") == 1;
        const rgb colour = from_int(fx->o("drop_colour"));
        const double wind = (fx->o("wind") - 10) / 10.0, amount = std::max(1, fx->o("amount"));
        // new ones come in at the top, a few more than fit when the wind blows them in from the side
        fx->flake_due -= dt;
        while (fx->flake_due <= 0 && fx->flakes.size() < 300) {
            fx->flakes.push_back({fx->roll() * 1.6 - 0.3, -0.1, (snow ? 0.16 : 1.3) * (0.7 + 0.6 * fx->roll()) * speed, fx->roll() * 6.28});
            fx->flake_due += (snow ? 0.5 : 0.22) / amount * (0.5 + fx->roll());
        }
        for (double &p : fx->pool)
            p = std::max(0.0, p - dt * (snow ? 0.012 : 3.0));
        auto column = [](double x) { return std::min(COLUMNS - 1, std::max(0, static_cast<int>(x * COLUMNS))); };
        for (auto it = fx->flakes.begin(); it != fx->flakes.end();) {
            it->y += it->speed * dt;
            it->x += (wind * (snow ? 0.12 : 0.5) + (snow ? std::sin(t * 1.3 + it->sway) * 0.03 : 0)) * dt * speed;
            const bool in = it->x >= 0 && it->x <= 1;
            const double ground = snow && fx->o("settle") && in ? 1.02 - fx->pool[static_cast<size_t>(column(it->x))] : 1.05;
            if (it->y >= ground) {
                // rain makes a short splash on the bottom row, snow piles up (and melts again, slowly)
                if (in)
                    fx->pool[static_cast<size_t>(column(it->x))] = snow ? std::min(0.45, fx->pool[static_cast<size_t>(column(it->x))] + (fx->o("settle") ? 0.03 : 0)) : 1.0;
                it = fx->flakes.erase(it);
            } else {
                ++it;
            }
        }
        if (!snow && fx->o("storm")) {
            if (fx->flash_due < 0)
                fx->flash_due = t + 4 + fx->roll() * 14;
            if (t >= fx->flash_due) {
                fx->flash = 1;
                fx->flash_due = t + (fx->roll() < 0.35 ? 0.18 : 5 + fx->roll() * 16);
            }
        }
        fx->flash *= std::exp(-dt * 9);
        for (int i = 0; i < b.leds; ++i) {
            size_t k = static_cast<size_t>(i);
            if (b.x[k] < 0)
                continue;
            double v = 0;
            for (const kb_fx::flake &f : fx->flakes) {
                const double dx = std::fabs(f.x - b.x[k]);
                if (dx > 0.035)
                    continue;
                const double above = f.y - b.y[k];
                if (snow)
                    v = std::max(v, clamp01(1 - std::fabs(above) / 0.11) * clamp01(1 - dx / 0.035));
                else if (above > -0.08 && above < 0.34)
                    v = std::max(v, above < 0 ? 1 + above / 0.08 : (1 - above / 0.34) * 0.75);
            }
            const double lying = fx->pool[static_cast<size_t>(column(b.x[k]))];
            if (snow)
                v = std::max(v, clamp01((lying - (1 - b.y[k])) * 10 + 0.5) * (lying > 0.005));
            else if (row_of(b.y[k]) == ROWS - 1)
                v = std::max(v, lying * 0.6);
            px[k] = mix(mix(base_of(fx, b, k), colour, clamp01(v)), {1, 1, 1}, fx->flash * 0.9);
        }
    } else if (effect == ROCKCAT_EFFECT_CRT) {
        // the beam writes the picture one row after the other, and what it wrote glows for a moment before it is gone.
        // every key has a place on the beams way (0 to 1 through one picture) and lights up when the beam gets past it
        const int colours = fx->o("colours"), scan = fx->o("scan");
        const double glow = std::max(1, fx->o("glow")) * 0.045, dark = fx->o("dark") / 100.0;
        const rgb fixed[5] = {{1, 1, 1}, {0.15, 1, 0.3}, {1, 0.65, 0.05}, {0.85, 0.9, 1}, from_int(fx->o("colour"))};
        const double pictures = speed * (scan == 0 ? 0.45 : 1.1);
        double now = t * pictures;
        now -= std::floor(now);
        const double before = fx->beam_at;
        fx->beam_at = now;
        for (int i = 0; i < b.leds; ++i) {
            size_t k = static_cast<size_t>(i);
            fx->heat[k] *= std::exp(-dt / glow);
            if (b.x[k] < 0)
                continue;
            const double place = scan == 0 ? (row_of(b.y[k]) + clamp01(b.x[k]) * 0.999) / ROWS : scan == 1 ? clamp01(b.y[k]) * 0.999 : clamp01(b.x[k]) * 0.999;
            const bool passed = before >= 0 && (before <= now ? place > before && place <= now : place > before || place <= now);
            if (passed)
                fx->heat[k] = 1;
            const rgb c = colours == 0 ? from_color(b.base[k]) : fixed[std::min(4, colours)];
            // fresh from the beam its nearly white, then the colour of the tube
            const double lit = clamp01(fx->heat[k]);
            px[k] = mix(scaled(c, dark + (1 - dark) * lit), {1, 1, 1}, clamp01((lit - 0.85) * 4));
        }
    } else if (effect == ROCKCAT_EFFECT_GIF) {
        if (!fx->gif_tried) {
            fx->gif_tried = true;
            fx->gif_path = fx->file();
            fx->gif = kb_gif_load(fx->gif_path);
            fx->error = fx->gif.error;
        }
        const kb_gif &g = fx->gif;
        const double level = fx->o("level") / 100.0, at = t * std::max(10, fx->o("speed")) / 100.0;
        // keeps its shape: as big as fits on the board, in the middle, black around it
        double wide = 1, high = 1;
        if (fx->o("fit") == 1 && g.width > 0 && g.height > 0) {
            const double scale = std::min(1.0 / g.width, b.aspect / g.height);
            wide = g.width * scale;
            high = g.height * scale / b.aspect;
        }
        for (int i = 0; i < b.leds; ++i) {
            size_t k = static_cast<size_t>(i);
            if (b.x[k] < 0)
                continue;
            if (g.frames.empty()) {
                // nothing to play: the key colours, dim, so the board is not just dark
                px[k] = scaled(from_color(b.base[k]), 0.25);
                continue;
            }
            const double u = (b.x[k] - (1 - wide) / 2) / wide, v = (b.y[k] - (1 - high) / 2) / high;
            if (u < 0 || u > 1 || v < 0 || v > 1)
                continue;
            rgb c{};
            g.at(at, u, v, &c.r, &c.g, &c.b);
            px[k] = scaled(c, level);
        }
    } else if (effect == ROCKCAT_EFFECT_LUA) {
        // a script that changed on disk gets loaded again (looked at once a second), so one can write it and watch
        if (fx->lua && t - fx->lua_checked > 1) {
            fx->lua_checked = t;
            if (kb_lua_stale(fx->lua)) {
                kb_lua_close(fx->lua);
                fx->lua = nullptr;
                fx->lua_tried = false;
            }
        } else if (!fx->lua && fx->lua_tried && t - fx->lua_checked > 1) {
            // one that failed gets another try when the file changes: thats the same look, a second later
            fx->lua_checked = t;
            fx->lua_tried = false;
        }
        if (!fx->lua && !fx->lua_tried) {
            fx->lua_tried = true;
            fx->lua_path = fx->file();
            fx->lua_checked = t;
            std::string why;
            fx->lua = kb_lua_open(fx->lua_path, b.leds, b.x.data(), b.y.data(), b.aspect, &why);
            fx->error = fx->lua ? "" : why;
        }
        double loud = 0;
        const bool listening = kb_lua_wants_audio(fx->lua);
        if (listening && !fx->ears) {
            fx->ears = new listener;
            fx->ears->start();
        } else if (!listening && fx->ears) {
            delete fx->ears;
            fx->ears = nullptr;
        }
        if (listening)
            hear(fx, &loud);
        std::vector<double> buf(static_cast<size_t>(b.leds) * 3);
        for (int i = 0; i < b.leds; ++i) {
            const rgb c = from_color(b.base[static_cast<size_t>(i)]);
            buf[static_cast<size_t>(i) * 3] = c.r;
            buf[static_cast<size_t>(i) * 3 + 1] = c.g;
            buf[static_cast<size_t>(i) * 3 + 2] = c.b;
        }
        std::string why;
        const bool fine = fx->lua && kb_lua_render(fx->lua, t, dt, listening ? fx->heard : nullptr, BANDS, loud, buf.data(), &why);
        if (fx->lua && !fine) {
            // it ran into something: thats it for this script until the file changes
            fx->error = why;
            kb_lua_close(fx->lua);
            fx->lua = nullptr;
        }
        for (int i = 0; i < b.leds; ++i) {
            size_t k = static_cast<size_t>(i);
            if (b.x[k] < 0)
                continue;
            // no script (or a broken one): the key colours, dim, slowly pulsing so it does not look like a hang
            px[k] = fine ? rgb{buf[k * 3], buf[k * 3 + 1], buf[k * 3 + 2]} : scaled(from_color(b.base[k]), 0.15 + 0.1 * std::sin(t * 2));
        }
    }

    // idle and waking up. how much of the picture is left is a number per key between 0 and 1 (and a bit over for a flash)
    if (fx->last_key < 0)
        fx->last_key = t;
    const bool previewing = fx->preview_until >= 0;
    if (fx->preview_wanted) {
        // show it once: fall asleep now whatever the clock says, and wake up again after a moment
        fx->preview_wanted = false;
        fx->asleep = true;
        fx->changed = t;
        fx->preview_until = t + 3.2;
    } else if (previewing && t >= fx->preview_until) {
        fx->preview_until = -1;
        fx->asleep = false;
        fx->changed = t;
        fx->last_key = t;
    } else if (!previewing) {
        // (a mouse says nothing about being moved on the interface the engine listens to, it would never wake up. a
        // keyboard with one backlight is drawn like a mouse but says when keys go down, that one goes idle)
        const bool on = fx->o("idle_on") != 0 && !b.silent;
        if (on && !fx->asleep && t - fx->last_key > std::max(1, fx->o("idle_after"))) {
            fx->asleep = true;
            fx->changed = t;
        }
        if (!on && fx->asleep) {
            fx->asleep = false;
            fx->changed = -100;
        }
    }
    const double since = t - fx->changed;
    const int style = fx->asleep ? fx->o("idle_style") : fx->o("wake_style");
    // dimmed and not dark: waking up starts from there and not from black
    const double floor_level = fx->o("idle_style") == 4 ? fx->o("idle_level") / 100.0 : 0.0;
    const bool moving = since < 1.6;
    if (fx->asleep || moving) {
        for (int i = 0; i < b.leds; ++i) {
            size_t k = static_cast<size_t>(i);
            if (b.x[k] < 0)
                continue;
            double f = fx->asleep ? 0 : 1;
            const double dy = std::fabs(b.y[k] - b.mid_y), dx = std::fabs(b.x[k] - b.mid_x);
            if (fx->asleep) {
                if (style == 1) {
                    f = clamp01(1 - since / 1.2);
                } else if (style == 2) {
                    // an old tv: the picture gets squeezed into a bright line, the line into a dot, the dot fades
                    double squeeze = clamp01(since / 0.28), line = clamp01((since - 0.28) / 0.3), fade = clamp01((since - 0.58) / 0.35);
                    double keep_y = (1 - squeeze) * 0.6 + 0.09, keep_x = (1 - line) * 0.55 + 0.03;
                    f = dy < keep_y && dx < keep_x ? (1 + squeeze * 1.2) * (1 - fade) : 0;
                } else if (style == 3) {
                    double own = hash2(i, 7), phase = std::fmod(t * (0.2 + 0.2 * own) + own * 9, 1.0);
                    f = std::max(clamp01(1 - since / 0.8), phase < 0.2 ? std::sin(phase / 0.2 * PI) * 0.8 : 0.0);
                } else if (style == 4) {
                    f = 1 - (1 - floor_level) * clamp01(since / 1.0);
                } else if (style == 5) {
                    // every key at a time of its own within three seconds, each going out in under half a second
                    f = clamp01(1 - (since - hash2(i, 11) * 3) / 0.4);
                }
            } else {
                if (style == 1) {
                    f = clamp01(since / 0.7);
                } else if (style == 2) {
                    // and the other way around, with the glow such a tube needs a moment to get rid of
                    double dot = clamp01(since / 0.2), line = clamp01((since - 0.2) / 0.3), open = clamp01((since - 0.5) / 0.4);
                    double keep_x = 0.03 + line * 0.55, keep_y = 0.09 + open * 0.6;
                    f = dy < keep_y && dx < keep_x ? dot * (2.2 - open * 1.2) : 0;
                } else if (style == 3) {
                    // a fluorescent tube: a few tries, each a bit longer, the ends light up first, then it holds
                    const double tries[4][2] = {{0.05, 0.11}, {0.3, 0.4}, {0.62, 0.78}, {1.0, 99}};
                    f = 0;
                    for (const auto &go : tries)
                        if (since >= go[0] && since < go[1])
                            f = go[1] > 50 ? clamp01(0.75 + (since - go[0]) * 1.2) : 0.55 + 0.4 * hash2(static_cast<int>(since * 60), i % 5);
                    if (since < 1.0)
                        f = std::max(f, (dx > 0.42 ? 0.3 : 0.0) * hash2(static_cast<int>(since * 30), 3));
                }
            }
            if (!fx->asleep)
                f = floor_level + (1 - floor_level) * f;
            px[k] = scaled(px[k], f);
        }
    }

    for (int i = 0; i < b.leds; ++i) {
        const rgb &c = px[static_cast<size_t>(i)];
        auto to8 = [&](double v) { return static_cast<uint8_t>(std::lround(clamp01(v * b.level) * 255)); };
        out[i] = rockcat_color{255, to8(c.r), to8(c.g), to8(c.b)};
    }
}
