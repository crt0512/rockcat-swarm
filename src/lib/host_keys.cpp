// macro keys the pc has to play (host_keys.h). what they do is kept on the pc as well, so this needs nothing from the keyboard but "that one"
// typing goes through /dev/uinput: a pretend keyboard the kernel makes, the desktop cant tell it from a real one. works on x11, wayland and the console

#include "host_keys.h"

#include "../hid_keys.h"
#include "lcd.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <deque>
#include <mutex>
#include <thread>

#include <fcntl.h>
#include <unistd.h>
#ifdef __linux__
#include <linux/uinput.h>
#endif

typist::sink typist::listen;

namespace {

// a key pressed for less than this is missed by programs that only look once per frame
constexpr int TAP_MS = 20;
// presses that wait while a macro is typed, more than that is somebody sitting on the keyboard
constexpr size_t MAX_WAITING = 8;

int evdev_of(uint8_t usage)
{
    if (usage < sizeof HID_TO_EVDEV)
        return HID_TO_EVDEV[usage];
    for (const auto &k : MORE_KEYS)
        if (k.usage == usage)
            return k.evdev;
    return 0;
}

// the functions a desktop has a key for. the codes are what the kernel makes of the same key on a real keyboard
constexpr struct { uint8_t type; int code; } DESKTOP_KEYS[] = {
    {ROCKCAT_KF_APP_EMAIL, 155}, {0xc1, 140}, {0xc2, 144}, {0xc3, 150}, {0xc4, 217}, {0xc5, 172}, {0xc6, 158}, {0xc7, 159}, {0xc8, 128},
    {0xc9, 173}, {0xca, 156}, {ROCKCAT_KF_OPEN_PLAYER, 171}, {ROCKCAT_KF_PLAY_PAUSE, 164}, {ROCKCAT_KF_NEXT_TRACK, 163},
    {ROCKCAT_KF_PREV_TRACK, 165}, {ROCKCAT_KF_STOP, 166}, {ROCKCAT_KF_VOLUME_UP, 115}, {ROCKCAT_KF_VOLUME_DOWN, 114}, {ROCKCAT_KF_MUTE, 113},
};

// one thing after the other: code, down or up, then wait
struct stroke {
    int code;
    bool down;
    int wait_ms;
};

struct job {
    int id = 0;
    int times = 1; // 0 = until stopped
    std::vector<stroke> strokes;
};

} // namespace

struct typist::inside {
    int fd = -1;
    std::mutex lock;
    std::condition_variable wake;
    std::deque<job> waiting;
    int playing = -1; // id of the job that repeats forever, -1 = none
    bool cut = false, quit = false;
    std::thread worker;

    void send(int code, bool down)
    {
        if (listen) {
            listen(code, down);
            return;
        }
#ifdef __linux__
        input_event ev[2] = {};
        ev[0].type = EV_KEY;
        ev[0].code = static_cast<uint16_t>(code);
        ev[0].value = down;
        ev[1].type = EV_SYN;
        ev[1].code = SYN_REPORT;
        if (fd >= 0 && ::write(fd, ev, sizeof ev) < 0)
            std::fprintf(stderr, "rockcat: typing a macro failed: %s\n", std::strerror(errno));
#endif
    }

    void type(const job &j)
    {
        std::vector<int> held;
        bool go = true;
        for (int round = 0; go && (j.times == 0 || round < j.times); ++round)
            for (const stroke &s : j.strokes) {
                send(s.code, s.down);
                if (s.down)
                    held.push_back(s.code);
                else
                    held.erase(std::remove(held.begin(), held.end(), s.code), held.end());
                std::unique_lock<std::mutex> g(lock);
                // (never 0: a macro without delays that repeats forever would eat a core and flood the desktop)
                go = !wake.wait_for(g, std::chrono::milliseconds(std::max(1, s.wait_ms)), [this] { return cut || quit; });
                if (!go)
                    break;
            }
        // whatever is still down now would stay down forever: a macro that was stopped in the middle, or one that forgot to let go
        for (int code : held)
            send(code, false);
    }

    void add(job j)
    {
        {
            std::lock_guard<std::mutex> g(lock);
            const bool same = playing == j.id;
            // one that runs forever ends with the next press, whatever key that is. another key gets its turn then
            if (playing >= 0)
                cut = true;
            if (!same && !j.strokes.empty() && waiting.size() < MAX_WAITING)
                waiting.push_back(std::move(j));
        }
        wake.notify_all();
    }

    void run()
    {
        std::unique_lock<std::mutex> g(lock);
        for (;;) {
            wake.wait(g, [this] { return quit || !waiting.empty(); });
            if (quit)
                return;
            const job j = waiting.front();
            waiting.pop_front();
            playing = j.times == 0 ? j.id : -1;
            cut = false;
            g.unlock();
            type(j);
            g.lock();
            playing = -1;
        }
    }
};

typist::typist() : in(new inside)
{
    in->worker = std::thread([this] { in->run(); });
}

typist::~typist()
{
    {
        std::lock_guard<std::mutex> g(in->lock);
        in->quit = true;
    }
    in->wake.notify_all();
    in->worker.join();
#ifdef __linux__
    if (in->fd >= 0) {
        ioctl(in->fd, UI_DEV_DESTROY);
        ::close(in->fd);
    }
#endif
}

int typist::open()
{
    if (listen || in->fd >= 0)
        return ROCKCAT_OK;
#ifdef __linux__
    const int fd = ::open("/dev/uinput", O_WRONLY | O_CLOEXEC);
    if (fd < 0)
        return errno == EACCES || errno == EPERM ? ROCKCAT_ERR_ACCESS : ROCKCAT_ERR_IO;
    bool ok = ioctl(fd, UI_SET_EVBIT, EV_KEY) == 0;
    auto can = [&](int code) { ok = ok && (code == 0 || ioctl(fd, UI_SET_KEYBIT, code) == 0); };
    for (int code : HID_TO_EVDEV)
        can(code);
    for (const auto &k : MORE_KEYS)
        can(k.evdev);
    for (const auto &k : DESKTOP_KEYS)
        can(k.code);
    uinput_setup setup{};
    setup.id.bustype = BUS_VIRTUAL;
    std::snprintf(setup.name, sizeof setup.name, "rockcat macro keys");
    ok = ok && ioctl(fd, UI_DEV_SETUP, &setup) == 0 && ioctl(fd, UI_DEV_CREATE) == 0;
    if (!ok) {
        ::close(fd);
        return ROCKCAT_ERR_IO;
    }
    std::lock_guard<std::mutex> g(in->lock);
    in->fd = fd;
    return ROCKCAT_OK;
#else
    return ROCKCAT_ERR_UNSUPPORTED;
#endif
}

void typist::play(int id, const rockcat_macro &m)
{
    job j;
    j.id = id;
    // (nobody says when the key is let go, so "while its held" is once)
    j.times = m.mode == ROCKCAT_MACRO_INFINITE ? 0 : std::max<int>(1, m.loop);
    for (int i = 0; i < std::min<int>(m.count, ROCKCAT_MACRO_KEYSTROKES); ++i)
        if (const int code = evdev_of(m.keys[i].key))
            j.strokes.push_back({code, m.keys[i].action == ROCKCAT_KEY_PRESS, m.keys[i].delay_ms});
    in->add(std::move(j));
}

void typist::tap(int id, int code)
{
    job j;
    j.id = id;
    j.strokes = {{code, true, TAP_MS}, {code, false, 1}};
    in->add(std::move(j));
}

void typist::stop()
{
    {
        std::lock_guard<std::mutex> g(in->lock);
        in->waiting.clear();
        in->cut = true;
    }
    in->wake.notify_all();
}

namespace {

// everything but a macro and the profile keys, as a small macro of its own. false = not a thing to type
bool as_macro(const rockcat_caps &caps, const rockcat_assignment &a, rockcat_macro *m)
{
    *m = rockcat_macro{};
    m->loop = 1;
    auto add = [m](uint8_t key, int action) { m->keys[m->count++] = rockcat_keystroke{key, static_cast<uint8_t>(action), TAP_MS / 2}; };
    uint8_t mods = 0, key = a.type;
    if (a.type == ROCKCAT_KF_SHORTCUT) {
        mods = a.param1;
        key = a.param2;
    } else if (rockcat_assignment_is_function(&caps, a.type)) {
        return false;
    }
    for (int i = 0; i < 4; ++i)
        if (mods & (1 << i))
            add(static_cast<uint8_t>(0xe0 + i), ROCKCAT_KEY_PRESS);
    add(key, ROCKCAT_KEY_PRESS);
    m->keys[m->count - 1].delay_ms = TAP_MS;
    add(key, ROCKCAT_KEY_RELEASE);
    for (int i = 3; i >= 0; --i)
        if (mods & (1 << i))
            add(static_cast<uint8_t>(0xe0 + i), ROCKCAT_KEY_RELEASE);
    return true;
}

} // namespace

void run_host_keys(const std::string &path, const std::atomic<bool> &stop, const std::function<void(const rockcat_engine_status &)> &say)
{
    rockcat_engine_status st{};
    st.running = 1;
    st.profile = 0xff;
    typist hands;
    std::unique_ptr<lcd_show> lcd;
    rockcat_device *dev = nullptr;
    const host_key_ops *ops = nullptr;
    int profile = 0;
    std::vector<int> layers;
    std::vector<std::unique_ptr<rockcat_profile>> sets;
    long long stamp = -1;
    std::string note;
    bool told = false;

    auto drop = [&](int err) {
        hands.stop();
        lcd.reset();
        if (dev)
            rockcat_close(dev);
        dev = nullptr;
        st.last_error = err;
        st.profile = 0xff;
        say(st);
        for (int i = 0; i < 20 && !stop; ++i)
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
    };
    // somebody saved something: what the keys do, or a switch to another profile the keyboard wont mention
    auto look = [&] {
        const long long now = config_stamp(dev->desc->pid);
        if (now == stamp)
            return;
        const bool first = stamp == -1;
        stamp = now;
        sets.clear();
        for (int i = 0; i < dev->desc->caps.profile_count; ++i)
            sets.emplace_back(ops->load(dev->desc, i));
        // (the first time the keyboard itself was asked a moment ago, that beats any note)
        int p = profile;
        std::vector<int> l = layers;
        if (ops->noted(dev->desc, &note, &p, &l) && !first) {
            profile = p;
            layers = l;
        }
    };

    while (!stop) {
        if (!dev) {
            int r = hands.open();
            if (r == ROCKCAT_ERR_ACCESS && !told) {
                std::fprintf(stderr, "rockcat: macro keys need /dev/uinput and im not allowed to touch it. udev rules up to date?\n");
                told = true;
            }
            if (r == ROCKCAT_OK)
                r = rockcat_open(path.c_str(), &dev);
            if (r == ROCKCAT_OK) {
                ops = dev->desc ? dev->desc->family->host_keys : nullptr;
                r = ops ? ops->where(dev, &profile, &layers) : ROCKCAT_ERR_UNSUPPORTED;
            }
            if (r != ROCKCAT_OK) {
                drop(r);
                continue;
            }
            stamp = -1;
            st.last_error = ROCKCAT_OK;
            if (dev->desc->family->lcd)
                lcd.reset(new lcd_show(dev->desc, path));
        }
        look();
        st.profile = static_cast<uint8_t>(profile);
        say(st);
        if (lcd)
            lcd->at(profile, layers[static_cast<size_t>(profile)]);

        uint8_t in[64] = {};
        const int n = rockcat_read(dev, in, sizeof in, 150);
        if (n < 0) {
            drop(n);
            continue;
        }
        if (lcd && n > 0)
            lcd->heard(in, n);
        host_key_event ev;
        if (n == 0 || !ops->decode(in, n, &ev))
            continue;
        if (ev.what == host_key_event::PROFILE && ev.value < static_cast<int>(sets.size()))
            profile = ev.value;
        else if (ev.what == host_key_event::LAYER && ev.value < dev->desc->caps.layer_count)
            layers[static_cast<size_t>(profile)] = ev.value;
        else if (ev.what == host_key_event::STOP)
            hands.stop();
        if (ev.what != host_key_event::KEY)
            continue;

        const int layer = layers[static_cast<size_t>(profile)];
        const rockcat_profile &set = *sets[static_cast<size_t>(profile)];
        rockcat_assignment a{};
        if (set.get_input(layer, ev.value, &a) != ROCKCAT_OK || a.type == ROCKCAT_KF_DISABLED)
            continue;
        const int id = (profile * 16 + layer) * 256 + ev.value, count = static_cast<int>(sets.size());
        int go = -1;
        if (a.type == ROCKCAT_KF_PROFILE_UP || a.type == ROCKCAT_KF_PROFILE_CYCLE)
            go = a.type == ROCKCAT_KF_PROFILE_UP ? std::min(profile + 1, count - 1) : (profile + 1) % count;
        else if (a.type == ROCKCAT_KF_PROFILE_DOWN)
            go = std::max(profile - 1, 0);
        else if (a.type >= ROCKCAT_KF_PROFILE_1 && a.type < ROCKCAT_KF_PROFILE_1 + count)
            go = a.type - ROCKCAT_KF_PROFILE_1;
        if (go >= 0) {
            if (go != profile && rockcat_set_active_profile(dev, static_cast<uint8_t>(go)) == ROCKCAT_OK)
                profile = go;
            continue;
        }
        rockcat_macro m{};
        if (a.type == ROCKCAT_KF_MACRO ? set.get_macro(dev, layer, ev.value, &m) == ROCKCAT_OK : as_macro(dev->desc->caps, a, &m)) {
            hands.play(id, m);
            continue;
        }
        for (const auto &k : DESKTOP_KEYS)
            if (k.type == a.type)
                hands.tap(id, k.code);
    }
    hands.stop();
    lcd.reset();
    if (dev)
        rockcat_close(dev);
    st.running = 0;
    say(st);
}
