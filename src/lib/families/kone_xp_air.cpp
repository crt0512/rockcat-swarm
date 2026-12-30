// Kone XP Air, on its dongle (2cb6) on the cable (2cb2) or on bluetooth (2cb2 again). inside its a Kain with more buttons and lights, but nothing of that can be sent
// as a report of its own: everything goes through report 06 in pieces of 25 bytes, and the dongle passes them on over the air.
// from nordic_x86.dll in Swarms Kone XP Air module and a real one, on its dongle and on the cable (mouse 0.030).
// docs/protocol/kone-xp-air.md

#include "../internal.h"
#include "kain_slots.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <mutex>

#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

using namespace kain_slots;

namespace {

constexpr uint16_t PID_CABLE = 0x2cb2, PID_DONGLE = 0x2cb6;

// ---- the tunnel. out: [06 to command op length data], back: [06 to command status length data]. "to" is 1 for the mouse behind the
// dongle and 0 for whatever hangs on the usb itself
// (07 only exists on bluetooth, the same tunnel as an output report)
constexpr uint8_t REPORT_TUNNEL = 0x06, REPORT_TUNNEL_OUT = 0x07, REPORT_EVENT = 0x08;
constexpr size_t FRAME_SIZE = 30, HEAD = 5, CHUNK = FRAME_SIZE - HEAD;
constexpr uint8_t OP_LINK = 0x04, OP_PEER = 0x05, OP_WRITE = 0x06, OP_READ = 0x07;
// 0c comes from the dongle and not from the mouse: it couldnt get that one across, the mouse sleeps or is just waking up
constexpr uint8_t STATUS_WAIT = 0x00, STATUS_OK = 0x08, STATUS_LOST = 0x0c;
constexpr uint8_t CMD_FIRMWARE = 0x35, CMD_STATUS = 0x44, CMD_PROFILE = 0x45, CMD_SETTINGS = 0x46, CMD_BUTTONS = 0x47, CMD_MACRO = 0x48, CMD_MISC = 0x49,
                  CMD_FRAME = 0x4d, CMD_HOST = 0x4e, CMD_DEBOUNCE = 0x43, CMD_SENSOR = 0x4f;
// these two are for the dongle itself
constexpr uint8_t CMD_PAIR = 0x01, CMD_SIGNAL = 0x25;
// a write is through after 6 to 8 ms, an answer is there after 22 to 27, on the cable after 5
constexpr int WRITE_MS = 5, READ_MS = 20, READ_CABLE_MS = 3, POLL_MS = 3, POLLS = 40, RETRY_MS = 30, TRIES = 8;

constexpr int PAIR_POLL_MS = 20, PAIR_POLLS = 150;

constexpr size_t SETTINGS_SIZE = 0x4e, BUTTONS_SIZE = 0x7d, MACRO_SIZE = 0x413;
constexpr int MACRO_SAVE_MS = 600;
constexpr int PROFILES = 5;

// a frame has no answer to wait for, and whatever comes within 5 ms of one gets refused by the dongle (the cable takes anything). Swarm leaves 10 in between, so thats what ROCKCAT_TUNING_FRAME_GAP starts with
constexpr int REFUSED_MS = 5, REFUSED_TRIES = 4;
// bluetooth gets 44 frames a second across. more of them just queue up in bluez, after 3 s of 200 fps the lights were 10 s late
constexpr int BLUETOOTH_FRAME_MS = 25;

long long now_ms()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// "which page" and "what was the answer" exist once in the dongle, for everybody. the mutex in profile.cpp only knows about this program, but
// the engine of the gui and a cli are two: without this a chunk of a profile can land on the page the other one just picked, no bueno.
// the lock sits on the hidraw node itself, so it goes away with whoever had it
struct node_lock final : rockcat_device::family_extra {
    int fd = -1, depth = 0, gap = 10;
    long long gap_read = 0;
    explicit node_lock(const char *path) : fd(std::strncmp(path, "/dev/", 5) == 0 ? open(path, O_RDONLY | O_CLOEXEC) : -1) {}
    ~node_lock() override
    {
        if (fd >= 0)
            close(fd);
    }
};

struct conversation {
    node_lock *lock;
    bool ok = true;
    explicit conversation(rockcat_device *dev)
    {
        if (!dev->extra)
            dev->extra.reset(new node_lock(dev->info.path));
        lock = static_cast<node_lock *>(dev->extra.get());
        if (lock->fd < 0 || lock->depth++)
            return;
        // a whole restore takes a few seconds, but it lets go after every profile. one macro on bluetooth is the longest anybody has to wait
        for (int i = 0; i < 1500 && !(ok = flock(lock->fd, LOCK_EX | LOCK_NB) == 0); ++i)
            dev->io->sleep_ms(10);
        if (!ok)
            --lock->depth;
    }
    ~conversation()
    {
        if (lock->fd >= 0 && ok && --lock->depth == 0)
            flock(lock->fd, LOCK_UN);
    }
    conversation(const conversation &) = delete;
    conversation &operator=(const conversation &) = delete;
};

uint8_t target(const rockcat_device *dev) { return dev->desc->pid == PID_DONGLE ? 1 : 0; }
bool on_bluetooth(const rockcat_device *dev) { return dev->desc->pid == PID_CABLE && dev->info.interface_number < 0; }

int send(rockcat_device *dev, uint8_t to, uint8_t cmd, uint8_t op, const uint8_t *data = nullptr, size_t len = 0)
{
    if (len > CHUNK)
        return ROCKCAT_ERR_ARGUMENT;
    uint8_t out[FRAME_SIZE] = {REPORT_TUNNEL, to, cmd, op, static_cast<uint8_t>(len)};
    if (len)
        std::memcpy(out + HEAD, data, len);
    // (only the dongle is that slow, on the cable there is nothing to wait for)
    if (target(dev)) {
        const long long now = now_ms();
        auto *mine = static_cast<node_lock *>(dev->extra.get());
        if (now - mine->gap_read > 1000) {
            mine->gap_read = now;
            rockcat_tuning_get(dev->desc->pid, ROCKCAT_TUNING_FRAME_GAP, &mine->gap, nullptr, nullptr, nullptr);
        }
        const long long wait = dev->side_last_ms + mine->gap - now;
        if (wait > 0)
            dev->io->sleep_ms(static_cast<int>(wait));
    } else if (cmd == CMD_FRAME && on_bluetooth(dev)) {
        const long long wait = dev->side_last_ms + BLUETOOTH_FRAME_MS - now_ms();
        if (wait > 0)
            dev->io->sleep_ms(static_cast<int>(wait));
    }
    // the frame before this one can be from somebody else (the engine, while the gui wants to know something)
    int r = set_raw(dev, out, sizeof out, false);
    for (int i = 0; i < REFUSED_TRIES && r == ROCKCAT_ERR_IO; ++i) {
        dev->io->sleep_ms(REFUSED_MS);
        r = set_raw(dev, out, sizeof out, false);
    }
    return r;
}

// until the answer to that command is there. right after a send the status is 0 with old data behind it, so thats no answer yet.
// an answer to some other command means this one got lost on the way
int receive(rockcat_device *dev, uint8_t cmd, int first_ms, int polls, uint8_t *in)
{
    dev->io->sleep_ms(first_ms);
    for (int i = 0; i < polls; ++i) {
        in[0] = REPORT_TUNNEL;
        const int r = get_raw(dev, in, FRAME_SIZE);
        if (r != ROCKCAT_OK)
            return r;
        if (in[3] != STATUS_WAIT && in[2] != cmd)
            return ROCKCAT_ERR_BUSY;
        if (in[3] == STATUS_LOST)
            return ROCKCAT_ERR_ASLEEP;
        if (in[3] != STATUS_WAIT)
            return in[3] == STATUS_OK ? ROCKCAT_OK : ROCKCAT_ERR_REJECTED;
        dev->io->sleep_ms(POLL_MS);
    }
    return ROCKCAT_ERR_BUSY;
}

// no answer: either the mouse is busy or it isnt there (off, asleep, on the cable), the dongle knows. the answer also has the radio
// address of the mouse in it, nobody needs that.
// its more than a question: Swarm asks this whenever it opens the dongle, and one that was just plugged in passed nothing on (0c to
// everything, with the mouse wide awake) until somebody did
int why_silent(rockcat_device *dev)
{
    if (!target(dev))
        return ROCKCAT_ERR_BUSY;
    uint8_t in[FRAME_SIZE];
    int r = send(dev, 0, 0, OP_LINK);
    if (r == ROCKCAT_OK)
        r = receive(dev, 0, WRITE_MS, 20, in);
    if (r == ROCKCAT_OK)
        r = send(dev, 0, 0, OP_PEER);
    if (r == ROCKCAT_OK)
        r = receive(dev, 0, WRITE_MS, 20, in);
    return r == ROCKCAT_OK && in[13] != 1 ? ROCKCAT_ERR_ASLEEP : r == ROCKCAT_ERR_IO ? r : ROCKCAT_ERR_BUSY;
}

// send and wait, and send again when nothing comes: the mouse is deaf while it saves a profile (a good 100 ms) and whatever arrives
// then is gone. Swarm sleeps 80 ms in front of everything instead. saying the same thing twice does no harm to any of the commands here
int talk(rockcat_device *dev, uint8_t cmd, uint8_t op, const uint8_t *data, size_t len, uint8_t *in)
{
    int last = ROCKCAT_ERR_BUSY;
    for (int i = 0; i < TRIES; ++i) {
        if (i)
            dev->io->sleep_ms(RETRY_MS);
        int r = send(dev, target(dev), cmd, op, data, len);
        if (r == ROCKCAT_OK)
            r = receive(dev, cmd, op != OP_READ ? WRITE_MS : target(dev) ? READ_MS : READ_CABLE_MS, POLLS, in);
        if (r != ROCKCAT_ERR_BUSY && r != ROCKCAT_ERR_ASLEEP)
            return r;
        last = r;
        // couldnt deliver it: open the dongle and go on, the mouse may be about to wake up
        if (last == ROCKCAT_ERR_ASLEEP) {
            if (i == 0)
                why_silent(dev);
            continue;
        }
        // no point in going on about it when the mouse isnt even there
        if (i == 1 && (r = why_silent(dev)) != ROCKCAT_ERR_BUSY)
            return r;
    }
    return last;
}

int tell(rockcat_device *dev, uint8_t cmd, const uint8_t *data, size_t len)
{
    uint8_t in[FRAME_SIZE];
    return talk(dev, cmd, OP_WRITE, data, len, in);
}

// out gets len bytes, an answer thats shorter is an error
int ask(rockcat_device *dev, uint8_t cmd, uint8_t *out, size_t len)
{
    uint8_t in[FRAME_SIZE];
    const int r = talk(dev, cmd, OP_READ, nullptr, 0, in);
    if (r != ROCKCAT_OK)
        return r;
    if (in[4] < len)
        return ROCKCAT_ERR_PROTOCOL;
    std::memcpy(out, in + HEAD, len);
    return ROCKCAT_OK;
}

// settings, buttons and macros are too big for one piece: [page profile] says which one comes next, in both directions. a macro has its slot
// behind that. the first byte of whatever it is says the same as the command, 46 is 06 and so on
int read_pages(rockcat_device *dev, uint8_t cmd, int profile, uint8_t *out, size_t size, int slot = 0)
{
    const size_t head = cmd == CMD_MACRO ? 3 : 2;
    for (size_t at = 0; at < size; at += CHUNK) {
        const uint8_t page[3] = {static_cast<uint8_t>(at / CHUNK), static_cast<uint8_t>(profile), static_cast<uint8_t>(slot)};
        int r = tell(dev, cmd, page, head);
        if (r == ROCKCAT_OK)
            r = ask(dev, cmd, out + at, std::min(CHUNK, size - at));
        if (r != ROCKCAT_OK)
            return r;
    }
    if (cmd == CMD_MACRO)
        return ROCKCAT_OK; // may well be a slot nobody ever wrote to, thats for whoever asked
    if (out[0] != cmd - 0x40 || out[1] != size || out[2] != profile)
        return ROCKCAT_ERR_PROTOCOL;
    return checksum_ok(out, size) ? ROCKCAT_OK : ROCKCAT_ERR_CHECKSUM;
}

// what Swarm asks after every single write: the first byte of the status is 1 once its saved
int saved(rockcat_device *dev)
{
    for (int i = 0; i < 10; ++i) {
        uint8_t ok = 0;
        const int r = ask(dev, CMD_STATUS, &ok, 1);
        if (r != ROCKCAT_OK || ok == 1)
            return r;
        dev->io->sleep_ms(50);
    }
    return ROCKCAT_ERR_REJECTED;
}

int write_pages(rockcat_device *dev, uint8_t cmd, uint8_t *data, size_t size)
{
    put_checksum(data, size);
    // (the size of a macro takes two bytes, so profile and slot sit one further)
    const bool macro = cmd == CMD_MACRO;
    for (size_t at = 0; at < size; at += CHUNK) {
        const uint8_t page[3] = {static_cast<uint8_t>(at / CHUNK), data[macro ? 3 : 2], data[4]};
        int r = tell(dev, cmd, page, macro ? 3 : 2);
        if (r == ROCKCAT_OK)
            r = saved(dev);
        if (r == ROCKCAT_OK)
            r = tell(dev, cmd, data + at, std::min(CHUNK, size - at));
        if (r == ROCKCAT_OK)
            r = saved(dev);
        if (r != ROCKCAT_OK)
            return r;
    }
    return ROCKCAT_OK;
}

// the mouse gets it out of its flash first, without that the pages have whatever was in there last
int read_macro(rockcat_device *dev, int profile, int slot, uint8_t *whole)
{
    const uint8_t which[2] = {static_cast<uint8_t>(profile), static_cast<uint8_t>(slot)};
    const int r = tell(dev, CMD_STATUS, which, sizeof which);
    return r == ROCKCAT_OK ? read_pages(dev, CMD_MACRO, profile, whole, MACRO_SIZE, slot) : r;
}

// it says "saved" long before a macro is, and whatever comes in between ruins it: every sixth or so was gone on a real one, none after
// 600 ms of silence. so leave it alone for a bit and have a look at what it really kept
int write_macro(rockcat_device *dev, uint8_t *whole)
{
    for (int i = 1; i <= 3; ++i) {
        int r = write_pages(dev, CMD_MACRO, whole, MACRO_SIZE);
        if (r != ROCKCAT_OK)
            return r;
        dev->io->sleep_ms(MACRO_SAVE_MS * i);
        uint8_t kept[MACRO_SIZE] = {};
        r = read_macro(dev, whole[3], whole[4], kept);
        if (r != ROCKCAT_OK)
            return r;
        if (std::memcmp(whole, kept, MACRO_SIZE) == 0)
            return ROCKCAT_OK;
    }
    return ROCKCAT_ERR_CHECKSUM;
}

// ---- settings, the Kains up to the lights
enum : size_t {
    S_PROFILE = 2,
    S_DPI_ENABLED = 5, // bit n = level n
    S_DPI_ACTIVE = 6,
    S_DPI_X = 7,       // 5 levels, 16 bit little endian, plain dpi
    S_DPI_Y = 0x11,    // Swarm always writes the same as x, so nobody knows if the mouse cares
    S_ANGLE_SNAP = 0x1b,
    S_POLLING = 0x1d,  // 0 125 Hz to 3 1000 Hz
    S_EFFECT = 0x1e,
    S_SPEED = 0x1f,
    S_BRIGHTNESS = 0x20,
    S_IDLE = 0x21,     // minutes until the lights go out
    S_LIGHT = 0x24,    // 7 x [palette index, brightness, r, g, b]
};
constexpr int LIGHT_STRIDE = 5;

// the settings and a frame have room for seven lights. Swarm only ever shows 1 to 5, the first and the last have never been seen lit
constexpr int LEDS = 5, PLACES = 7;
int place_of(int led) { return led + 1; }

// ---- buttons. here they are in the order Swarm numbers them (the pictures go by that), on the mouse they are not
constexpr int INPUTS = 15, LAYERS = 2, SLOTS = INPUTS * LAYERS;
constexpr uint8_t SLOT_OF[INPUTS] = {0, 1, 2, 11, 12, 3, 4, 7, 8, 5, 6, 9, 10, 13, 14};
// profile 2 to 5 of a mouse nobody ever changed. the Basic preset of Swarm says the same
constexpr uint8_t FACTORY[SLOTS][4] = {
    {0, 0, 0x01, 0x01}, {0, 0, 0x02, 0x01}, {0, 0, 0x03, 0x01}, {0, 0, 0x09, 0x01}, {0, 0, 0x0a, 0x01},
    {0, 0, 0x05, 0x01}, {0, 0, 0x06, 0x01}, {0, 0, 0x02, 0x02}, {0, 0, 0x03, 0x02}, {0, 0x14, 0, 0x06},
    {0, 0x08, 0, 0x06}, {0, 0, 0x07, 0x01}, {0, 0, 0x08, 0x01}, {0, 0, 0x01, 0x0a}, {0, 0, 0x01, 0x08},
    // Easy-Shift: play, volume, redo and so on
    {0, 0, 0x01, 0x01}, {0, 0, 0x02, 0x01}, {0, 0, 0x04, 0x03}, {0, 0, 0x07, 0x03}, {0, 0, 0x08, 0x03},
    {0, 0x4b, 0, 0x06}, {0, 0x4e, 0, 0x06}, {0, 0x19, 0x01, 0x06}, {0, 0x06, 0x01, 0x06}, {0, 0x4c, 0, 0x06},
    {0, 0x49, 0, 0x06}, {0, 0, 0x02, 0x03}, {0, 0, 0x03, 0x03}, {0, 0, 0x01, 0x0a}, {0, 0, 0x0b, 0x08},
};

// ---- macros, [08 size16 profile slot] and then these. an event is [wait key], the wait is what comes in front of it: 1 to 7f ms, and 80 on top
// when its a release. a longer one goes in as a pair of its own before that, [00 01 n16] = n x 20 ms (02 is x 50 and 03 x 100, nobody waits that long)
constexpr size_t M_SET_NAME = 5, M_NAME = 0x2d, M_LOOP = 0x4f, M_EVENTS = 0x51, M_SUM = 0x411;
constexpr uint8_t G_MACRO = 0x07, UP = 0x80;
constexpr int WAIT_MAX = 0x7f, PAUSE_MS[] = {0, 20, 50, 100};

// the wheel cant have any, up or down. the mouse says no to those
bool macro_place(int slot) { return slot % 15 != 3 && slot % 15 != 4; }

// 0.030 keeps a macro in 4 kB of flash at (profile * 30 + slot + 8) * 4 kB, and the chip has 128 of those. so profile 5 is past the end of it: the
// mouse says yes, plays it for as long as nobody writes another one, and after switching it off its gone. the last two of profile 4 sit on top of the
// settings of the mouse. 0.051 puts two in one block and they all fit. what the ones between do nobody knows, so they count as old
constexpr int MACRO_FIRMWARE = 51, MACRO_BLOCKS = 126;

// false = doesnt fit. 480 events, every wait longer than WAIT_MAX takes the room of two
bool macro_encode(const rockcat_macro &m, uint8_t *b)
{
    std::memset(b, 0, MACRO_SIZE);
    b[0] = CMD_MACRO - 0x40;
    put16(b + 1, MACRO_SIZE);
    b[3] = m.profile;
    b[4] = m.button;
    std::memcpy(b + M_SET_NAME, m.set_name, strnlen(m.set_name, 40));
    std::memcpy(b + M_NAME, m.name, strnlen(m.name, 32));
    put16(b + 0x4d, 1);
    // Swarm says 0 for the two that go on until somebody stops them, and only once refuses it
    put16(b + M_LOOP, m.mode != ROCKCAT_MACRO_ON_PRESS ? 0 : std::max<uint8_t>(m.loop, 1));
    size_t at = M_EVENTS;
    int wait = 0;
    for (int i = 0; i <= m.count; ++i) {
        if (wait > WAIT_MAX) {
            if (at + 4 > M_SUM)
                return false;
            b[at + 1] = 1;
            put16(b + at + 2, static_cast<uint16_t>(wait / PAUSE_MS[1]));
            wait %= PAUSE_MS[1];
            at += 4;
        }
        // (one more round than there are events, for the wait behind the last one)
        if (i == m.count)
            break;
        if (at + 2 > M_SUM)
            return false;
        b[at] = static_cast<uint8_t>(std::max(wait, 1) | (m.keys[i].action == ROCKCAT_KEY_RELEASE ? UP : 0));
        b[at + 1] = m.keys[i].key;
        wait = m.keys[i].delay_ms;
        at += 2;
    }
    return true;
}

void macro_decode(const uint8_t *b, rockcat_macro *m)
{
    std::memcpy(m->set_name, b + M_SET_NAME, 40);
    std::memcpy(m->name, b + M_NAME, 32);
    m->loop = static_cast<uint8_t>(std::min<int>(get16(b + M_LOOP), 255));
    int wait = 0;
    auto waited = [&] {
        if (m->count)
            m->keys[m->count - 1].delay_ms = static_cast<uint16_t>(std::min(wait, 0xffff));
        wait = 0;
    };
    for (size_t at = M_EVENTS; at + 2 <= M_SUM && m->count < ROCKCAT_MACRO_KEYSTROKES; at += 2) {
        if (b[at] == 0) {
            if (b[at + 1] == 0 || b[at + 1] > 3 || at + 4 > M_SUM)
                break;
            wait += PAUSE_MS[b[at + 1]] * get16(b + at + 2);
            at += 2;
            continue;
        }
        // a 1 is also what a 0 turns into, behind a pause thats what it was
        const int own = b[at] & WAIT_MAX;
        wait += wait && own == 1 ? 0 : own;
        waited();
        m->keys[m->count++] = rockcat_keystroke{b[at + 1], static_cast<uint8_t>(b[at] & UP ? ROCKCAT_KEY_RELEASE : ROCKCAT_KEY_PRESS), 0};
    }
    if (wait)
        waited();
}

int firmware_number(rockcat_device *dev, int *number)
{
    uint8_t in[13] = {};
    const int r = ask(dev, CMD_FIRMWARE, in, sizeof in);
    // put together the way Swarm does: 0.0.3 is 0.030, and thats what its files are called
    *number = (in[5] + in[6]) * 1000 + get16(in + 7) * 10 + in[9];
    return r;
}

int macro_reachable(rockcat_device *dev, int profile, int slot)
{
    if (profile * 30 + slot + 8 < MACRO_BLOCKS)
        return ROCKCAT_OK;
    int number = 0;
    const int r = firmware_number(dev, &number);
    return r != ROCKCAT_OK ? r : number < MACRO_FIRMWARE ? ROCKCAT_ERR_FIRMWARE : ROCKCAT_OK;
}

struct air_profile final : rockcat_profile {
    uint8_t settings[SETTINGS_SIZE] = {};
    uint8_t buttons[BUTTONS_SIZE] = {};
    bool settings_dirty = false, buttons_dirty = false;
    std::vector<rockcat_macro> macros; // parked until the next write
    uint32_t old_macros = 0;           // the slots that said "macro" already when this got here

    using rockcat_profile::rockcat_profile;

    const rockcat_caps &caps() const { return desc->caps; }
    rockcat_profile *clone() const override { return new air_profile(*this); }

    int read_light(rockcat_device *dev) override
    {
        const conversation alone(dev);
        if (!alone.ok)
            return ROCKCAT_ERR_BUSY;
        uint8_t fresh[SETTINGS_SIZE] = {};
        const int r = read_pages(dev, CMD_SETTINGS, index, fresh, sizeof fresh);
        if (r != ROCKCAT_OK)
            return r;
        std::memcpy(settings, fresh, sizeof settings);
        settings_dirty = false;
        return ROCKCAT_OK;
    }

    int read(rockcat_device *dev) override
    {
        const conversation alone(dev);
        if (!alone.ok)
            return ROCKCAT_ERR_BUSY;
        int r = read_light(dev);
        if (r != ROCKCAT_OK)
            return r;
        uint8_t fresh[BUTTONS_SIZE] = {};
        r = read_pages(dev, CMD_BUTTONS, index, fresh, sizeof fresh);
        if (r != ROCKCAT_OK)
            return r;
        std::memcpy(buttons, fresh, sizeof buttons);
        buttons_dirty = false;
        macros.clear();
        old_macros = macro_slots();
        return ROCKCAT_OK;
    }

    int write(rockcat_device *dev) override
    {
        const conversation alone(dev);
        if (!alone.ok)
            return ROCKCAT_ERR_BUSY;
        // before anything gets written: a button that says "macro" with no room for one behind it is a dead one
        for (int i = 0; i < SLOTS; ++i)
            if ((macro_slots() & ~old_macros) >> i & 1) {
                const int r = macro_reachable(dev, index, i);
                if (r != ROCKCAT_OK)
                    return r;
            }
        if (settings_dirty) {
            const int r = write_pages(dev, CMD_SETTINGS, settings, sizeof settings);
            if (r != ROCKCAT_OK)
                return r;
            settings_dirty = false;
        }
        if (buttons_dirty) {
            const int r = write_pages(dev, CMD_BUTTONS, buttons, sizeof buttons);
            if (r != ROCKCAT_OK)
                return r;
            buttons_dirty = false;
        }
        // after the buttons on purpose: a macro for a button that isnt one (yet) gets a friendly yes from the mouse and then its gone.
        // so one like that stays here until somebody makes the button a macro
        for (size_t i = 0; i < macros.size();) {
            if (buttons[3 + 4 * macros[i].button + 3] != G_MACRO) {
                ++i;
                continue;
            }
            uint8_t whole[MACRO_SIZE];
            if (!macro_encode(macros[i], whole))
                return ROCKCAT_ERR_ARGUMENT;
            int r = macro_reachable(dev, index, macros[i].button);
            if (r == ROCKCAT_OK)
                r = write_macro(dev, whole);
            if (r != ROCKCAT_OK)
                return r;
            macros.erase(macros.begin() + static_cast<long>(i));
        }
        return ROCKCAT_OK;
    }

    int set_index(int i) override
    {
        if (i < 0 || i >= PROFILES)
            return ROCKCAT_ERR_ARGUMENT;
        index = i;
        settings[S_PROFILE] = buttons[2] = static_cast<uint8_t>(i);
        for (rockcat_macro &m : macros)
            m.profile = static_cast<uint8_t>(i);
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
        if (len != SETTINGS_SIZE + BUTTONS_SIZE || buf[0] != 0x06 || buf[1] != SETTINGS_SIZE || buf[SETTINGS_SIZE] != 0x07 ||
            buf[SETTINGS_SIZE + 1] != BUTTONS_SIZE)
            return ROCKCAT_ERR_ARGUMENT;
        std::memcpy(settings, buf, sizeof settings);
        std::memcpy(buttons, buf + SETTINGS_SIZE, sizeof buttons);
        old_macros = macro_slots();
        return set_index(index);
    }

    int get_dpi(int level, int *x, int *y, int *enabled) const override
    {
        if (level < 0 || level >= caps().dpi_levels)
            return ROCKCAT_ERR_ARGUMENT;
        if (x)
            *x = get16(settings + S_DPI_X + 2 * level);
        if (y)
            *y = get16(settings + S_DPI_Y + 2 * level);
        if (enabled)
            *enabled = (settings[S_DPI_ENABLED] >> level) & 1;
        return ROCKCAT_OK;
    }

    int set_dpi(int level, int x, int y, int enabled) override
    {
        const rockcat_caps &c = caps();
        if (level < 0 || level >= c.dpi_levels || x < c.dpi_min || x > c.dpi_max || y < c.dpi_min || y > c.dpi_max)
            return ROCKCAT_ERR_ARGUMENT;
        put16(settings + S_DPI_X + 2 * level, static_cast<uint16_t>(x));
        put16(settings + S_DPI_Y + 2 * level, static_cast<uint16_t>(x));
        settings[S_DPI_ENABLED] = static_cast<uint8_t>(enabled ? settings[S_DPI_ENABLED] | (1 << level) : settings[S_DPI_ENABLED] & ~(1 << level));
        settings_dirty = true;
        return ROCKCAT_OK;
    }

    int get_int(rockcat_setting which, int *value) const override
    {
        if (!value)
            return ROCKCAT_ERR_ARGUMENT;
        switch (which) {
        case ROCKCAT_SET_DPI_ACTIVE:     *value = settings[S_DPI_ACTIVE]; break;
        case ROCKCAT_SET_ANGLE_SNAPPING: *value = settings[S_ANGLE_SNAP] != 0; break;
        case ROCKCAT_SET_POLLING_HZ:     *value = rockcat_polling_rate_hz(settings[S_POLLING]); break;
        case ROCKCAT_SET_EFFECT:         *value = settings[S_EFFECT]; break;
        case ROCKCAT_SET_EFFECT_SPEED:   *value = settings[S_SPEED]; break;
        case ROCKCAT_SET_BRIGHTNESS:     *value = settings[S_BRIGHTNESS]; break;
        case ROCKCAT_SET_IDLE_MINUTES:   *value = settings[S_IDLE]; break;
        default:                         return ROCKCAT_ERR_UNSUPPORTED;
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
        case ROCKCAT_SET_ANGLE_SNAPPING:
            if (value < 0 || value > 1)
                return ROCKCAT_ERR_ARGUMENT;
            settings[S_ANGLE_SNAP] = static_cast<uint8_t>(value);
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
        case ROCKCAT_SET_IDLE_MINUTES:
            // (nobody knows what a 0 does)
            if (value < 1 || value > 255)
                return ROCKCAT_ERR_ARGUMENT;
            settings[S_IDLE] = static_cast<uint8_t>(value);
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
        const uint8_t *l = settings + S_LIGHT + LIGHT_STRIDE * place_of(led);
        if (c)
            *c = rockcat_color{l[1], l[2], l[3], l[4]};
        if (enabled)
            *enabled = l[1] != 0;
        return ROCKCAT_OK;
    }

    int set_led(int led, rockcat_color c, int enabled) override
    {
        if (led < 0 || led >= LEDS)
            return ROCKCAT_ERR_ARGUMENT;
        uint8_t *l = settings + S_LIGHT + LIGHT_STRIDE * place_of(led);
        // the dll numbers them like this as soon as somebody picks a colour, the factory ones say 14
        l[0] = static_cast<uint8_t>(place_of(led) + 1);
        l[1] = enabled ? c.a : 0;
        l[2] = c.r;
        l[3] = c.g;
        l[4] = c.b;
        settings_dirty = true;
        return ROCKCAT_OK;
    }

    uint8_t *slot(int layer, int input)
    {
        return layer < 0 || layer >= LAYERS || input < 0 || input >= INPUTS ? nullptr : buttons + 3 + 4 * (layer * INPUTS + SLOT_OF[input]);
    }
    const uint8_t *slot(int layer, int input) const { return const_cast<air_profile *>(this)->slot(layer, input); }

    int get_input(int layer, int input, rockcat_assignment *a) const override
    {
        const uint8_t *s = slot(layer, input);
        if (!s || !a)
            return ROCKCAT_ERR_ARGUMENT;
        *a = decode(s, layer);
        return ROCKCAT_OK;
    }

    // the Kain cant do macros here (yet), so its table doesnt know them. [00 01 mode 07], the 01 says it starts when the button goes down
    static rockcat_assignment decode(const uint8_t *s, int layer)
    {
        return s[3] == G_MACRO ? rockcat_assignment{ROCKCAT_BT_MACRO, 0, 0} : slot_decode(s, layer);
    }

    int set_input(int layer, int input, const rockcat_assignment *a) override
    {
        uint8_t *s = slot(layer, input);
        if (!s || !a)
            return ROCKCAT_ERR_ARGUMENT;
        if (a->type == ROCKCAT_BT_MACRO) {
            if (!macro_place(SLOT_OF[input]))
                return ROCKCAT_ERR_UNSUPPORTED;
            uint8_t mode = s[3] == G_MACRO ? s[2] : static_cast<uint8_t>(ROCKCAT_MACRO_ON_PRESS);
            for (const rockcat_macro &m : macros)
                if (m.button == layer * INPUTS + SLOT_OF[input])
                    mode = m.mode;
            put_macro(s, mode);
            return ROCKCAT_OK;
        }
        // what it already is stays byte for byte the same
        const rockcat_assignment now = decode(s, layer);
        if (now.type == a->type && now.param1 == a->param1 && now.param2 == a->param2)
            return ROCKCAT_OK;
        uint8_t fresh[4];
        if (!slot_encode(*a, fresh)) {
            // play, volume and the like come from the factory on Easy-Shift, going back to that has to work even where picking them doesnt
            rockcat_assignment factory{};
            factory_input(layer, input, &factory);
            if (a->type != factory.type || a->param1 != factory.param1 || a->param2 != factory.param2)
                return ROCKCAT_ERR_UNSUPPORTED;
            std::memcpy(fresh, FACTORY[layer * INPUTS + SLOT_OF[input]], 4);
        } else if (fresh[3] == G_KEY) {
            fresh[0] = 1; // Swarm has this in front of every shortcut it writes, the factory ones do without
        }
        std::memcpy(s, fresh, 4);
        buttons_dirty = true;
        return ROCKCAT_OK;
    }

    int factory_input(int layer, int input, rockcat_assignment *a) const override
    {
        if (!a || layer < 0 || layer >= LAYERS || input < 0 || input >= INPUTS)
            return ROCKCAT_ERR_ARGUMENT;
        *a = slot_decode(FACTORY[layer * INPUTS + SLOT_OF[input]], layer);
        return ROCKCAT_OK;
    }

    int reset_inputs() override
    {
        std::memcpy(buttons + 3, FACTORY, sizeof FACTORY);
        buttons_dirty = true;
        return ROCKCAT_OK;
    }

    uint32_t macro_slots() const
    {
        uint32_t out = 0;
        for (int i = 0; i < SLOTS; ++i)
            out |= buttons[3 + 4 * i + 3] == G_MACRO ? 1u << i : 0;
        return out;
    }

    void put_macro(uint8_t *s, uint8_t mode)
    {
        const uint8_t fresh[4] = {0, 1, mode, G_MACRO};
        buttons_dirty = buttons_dirty || std::memcmp(s, fresh, 4) != 0;
        std::memcpy(s, fresh, 4);
    }

    int input_room(int layer, int input) const override
    {
        return !slot(layer, input) ? 0 : ROCKCAT_ROOM_KEY | ROCKCAT_ROOM_PARAMS | (macro_place(SLOT_OF[input]) ? ROCKCAT_ROOM_MACRO : 0);
    }

    int get_macro(rockcat_device *dev, int layer, int input, rockcat_macro *m) const override
    {
        const uint8_t *s = slot(layer, input);
        if (!s || !m)
            return ROCKCAT_ERR_ARGUMENT;
        const conversation alone(dev);
        if (!alone.ok)
            return ROCKCAT_ERR_BUSY;
        const uint8_t which[2] = {static_cast<uint8_t>(index), static_cast<uint8_t>(layer * INPUTS + SLOT_OF[input])};
        uint8_t whole[MACRO_SIZE] = {};
        int r = macro_place(which[1]) ? macro_reachable(dev, index, which[1]) : ROCKCAT_ERR_UNSUPPORTED;
        if (r != ROCKCAT_OK)
            return r;
        r = read_macro(dev, index, which[1], whole);
        if (r != ROCKCAT_OK)
            return r;
        std::memset(m, 0, sizeof *m);
        m->profile = which[0];
        m->button = which[1];
        // nobody ever put one there, its all ff then
        if (whole[0] != CMD_MACRO - 0x40 || get16(whole + 1) != MACRO_SIZE)
            return ROCKCAT_OK;
        if (!checksum_ok(whole, sizeof whole))
            return ROCKCAT_ERR_CHECKSUM;
        if (whole[3] != which[0] || whole[4] != which[1])
            return ROCKCAT_ERR_PROTOCOL;
        macro_decode(whole, m);
        // how it plays is in the button and not in the macro
        m->mode = s[3] == G_MACRO ? s[2] : static_cast<uint8_t>(ROCKCAT_MACRO_ON_PRESS);
        return ROCKCAT_OK;
    }

    int set_macro(int layer, int input, const rockcat_macro *m) override
    {
        uint8_t *s = slot(layer, input);
        uint8_t fits[MACRO_SIZE];
        if (!s || !m || m->count > ROCKCAT_MACRO_KEYSTROKES || m->mode > ROCKCAT_MACRO_INFINITE || !macro_encode(*m, fits))
            return ROCKCAT_ERR_ARGUMENT;
        if (!macro_place(SLOT_OF[input]))
            return ROCKCAT_ERR_UNSUPPORTED;
        rockcat_macro copy = *m;
        copy.profile = static_cast<uint8_t>(index);
        copy.button = static_cast<uint8_t>(layer * INPUTS + SLOT_OF[input]);
        if (s[3] == G_MACRO)
            put_macro(s, m->mode);
        for (rockcat_macro &old : macros)
            if (old.button == copy.button) {
                old = copy;
                return ROCKCAT_OK;
            }
        macros.push_back(copy);
        return ROCKCAT_OK;
    }
};

rockcat_profile *new_profile(const device_desc *desc, int index) { return new air_profile(desc, index); }

int get_active(rockcat_device *dev, uint8_t *profile, uint8_t *count)
{
    const conversation alone(dev);
    if (!alone.ok)
        return ROCKCAT_ERR_BUSY;
    uint8_t in[2] = {};
    const int r = ask(dev, CMD_PROFILE, in, sizeof in);
    if (r != ROCKCAT_OK)
        return r;
    if (profile)
        *profile = in[0];
    if (count)
        *count = in[1];
    return in[0] < PROFILES ? ROCKCAT_OK : ROCKCAT_ERR_PROTOCOL;
}

int set_active(rockcat_device *dev, uint8_t profile)
{
    const conversation alone(dev);
    if (!alone.ok)
        return ROCKCAT_ERR_BUSY;
    if (profile >= PROFILES)
        return ROCKCAT_ERR_ARGUMENT;
    const uint8_t out[2] = {profile, PROFILES};
    const int r = tell(dev, CMD_PROFILE, out, sizeof out);
    return r == ROCKCAT_OK ? saved(dev) : r;
}

// [5 bytes, major, minor, revision16, build32]
int firmware(rockcat_device *dev, char *buf, size_t len)
{
    const conversation alone(dev);
    if (!alone.ok)
        return ROCKCAT_ERR_BUSY;
    int number = 0;
    const int r = firmware_number(dev, &number);
    if (r != ROCKCAT_OK)
        return r;
    std::snprintf(buf, len, "%d.%03d", number / 1000, number % 1000);
    return ROCKCAT_OK;
}

// the status has it, 49 04 tells the mouse to look at its battery again first
int battery(rockcat_device *dev, int *percent, int *charging)
{
    const conversation alone(dev);
    if (!alone.ok)
        return ROCKCAT_ERR_BUSY;
    const uint8_t look = 0x04;
    uint8_t in[3] = {};
    int r = tell(dev, CMD_MISC, &look, 1);
    if (r == ROCKCAT_OK)
        r = ask(dev, CMD_STATUS, in, sizeof in);
    if (r != ROCKCAT_OK)
        return r;
    *percent = std::min<int>(in[2], 100);
    *charging = in[1] == 0;
    return ROCKCAT_OK;
}

// what Swarm calls energy saving. for the whole mouse and not per profile. 49 01 is a factory reset, so watch that first byte
int energy_saving_get(rockcat_device *dev, int *on)
{
    const conversation alone(dev);
    if (!alone.ok)
        return ROCKCAT_ERR_BUSY;
    uint8_t in[4] = {};
    const int r = ask(dev, CMD_STATUS, in, sizeof in);
    if (r == ROCKCAT_OK)
        *on = in[3] == 0xff;
    return r;
}

int energy_saving_set(rockcat_device *dev, bool on)
{
    const conversation alone(dev);
    if (!alone.ok)
        return ROCKCAT_ERR_BUSY;
    const uint8_t out[2] = {0x08, static_cast<uint8_t>(on ? 0xff : 0)};
    const int r = tell(dev, CMD_MISC, out, sizeof out);
    return r == ROCKCAT_OK ? saved(dev) : r;
}

// [11 0d mode, 14 x ms, checksum], left and right are the first two. Swarm sets those and writes a 10 into all the others while its
// at it, here the rest stays what it is
constexpr size_t DEBOUNCE_SIZE = 0x13, D_LEFT = 3, D_RIGHT = 4;

int debounce_read(rockcat_device *dev, uint8_t *rec)
{
    const int r = ask(dev, CMD_DEBOUNCE, rec, DEBOUNCE_SIZE);
    if (r != ROCKCAT_OK)
        return r;
    if (rec[0] != 0x11 || rec[1] != 0x0d)
        return ROCKCAT_ERR_PROTOCOL;
    return checksum_ok(rec, DEBOUNCE_SIZE) ? ROCKCAT_OK : ROCKCAT_ERR_CHECKSUM;
}

// bytes 4 to 6 of the status: ff = warn, ff = show the charge, and below how much it warns (ff = 10)
int battery_lights(rockcat_device *dev, uint8_t *three)
{
    uint8_t in[7] = {};
    const int r = ask(dev, CMD_STATUS, in, sizeof in);
    std::memcpy(three, in + 4, 3);
    return r;
}

int device_get(rockcat_device *dev, rockcat_device_setting which, int *value)
{
    const conversation alone(dev);
    if (!alone.ok)
        return ROCKCAT_ERR_BUSY;
    uint8_t rec[DEBOUNCE_SIZE] = {}, lights[3] = {};
    int r = ROCKCAT_ERR_UNSUPPORTED;
    switch (which) {
    case ROCKCAT_DEVICE_CLICK_DEBOUNCE:
        r = debounce_read(dev, rec);
        *value = rec[D_LEFT];
        break;
    case ROCKCAT_DEVICE_BATTERY_WARNING:
        r = battery_lights(dev, lights);
        *value = lights[0] != 0xff ? 0 : lights[2] == 0xff ? 10 : lights[2];
        break;
    case ROCKCAT_DEVICE_CHARGE_LIGHT:
        r = battery_lights(dev, lights);
        *value = lights[1] == 0xff;
        break;
    default:
        break;
    }
    return r;
}

int device_set(rockcat_device *dev, rockcat_device_setting which, int value)
{
    const conversation alone(dev);
    if (!alone.ok)
        return ROCKCAT_ERR_BUSY;
    if (which == ROCKCAT_DEVICE_CLICK_DEBOUNCE) {
        if (value < 0 || value > 10)
            return ROCKCAT_ERR_ARGUMENT;
        uint8_t rec[DEBOUNCE_SIZE] = {};
        int r = debounce_read(dev, rec);
        if (r != ROCKCAT_OK)
            return r;
        rec[D_LEFT] = rec[D_RIGHT] = static_cast<uint8_t>(value);
        put_checksum(rec, sizeof rec);
        r = tell(dev, CMD_DEBOUNCE, rec, sizeof rec);
        return r == ROCKCAT_OK ? saved(dev) : r;
    }
    if (which != ROCKCAT_DEVICE_BATTERY_WARNING && which != ROCKCAT_DEVICE_CHARGE_LIGHT)
        return ROCKCAT_ERR_UNSUPPORTED;
    uint8_t lights[3] = {};
    int r = battery_lights(dev, lights);
    if (r != ROCKCAT_OK)
        return r;
    if (which == ROCKCAT_DEVICE_CHARGE_LIGHT) {
        if (value != 0 && value != 1)
            return ROCKCAT_ERR_ARGUMENT;
        lights[1] = value ? 0xff : 0;
    } else {
        if (value != 0 && value != 10 && value != 20 && value != 30)
            return ROCKCAT_ERR_ARGUMENT;
        lights[0] = value ? 0xff : 0;
        if (value)
            lights[2] = value == 10 ? 0xff : static_cast<uint8_t>(value);
    }
    // all three go together. (the dll sends 20 and 30 as 20 and 30 hex, the firmware only knows 14 and 1e)
    const uint8_t out[4] = {0x09, lights[0], lights[1], lights[2]};
    r = tell(dev, CMD_MISC, out, sizeof out);
    return r == ROCKCAT_OK ? saved(dev) : r;
}

// ---- the sensor, [what a b]: 0 = very low, 1 = low, 2 = goes by what the calibration measured (a and b)
enum : uint8_t { SENSOR_VERY_LOW = 0, SENSOR_LOW = 1, SENSOR_CALIBRATED = 2 };
constexpr uint8_t CALIBRATION_START = 0xff, CALIBRATION_KEEP = 1, CALIBRATION_DROP = 0, EVENT_CALIBRATION = 0x30;

int sensor_write(rockcat_device *dev, uint8_t what, uint8_t action)
{
    const conversation alone(dev);
    if (!alone.ok)
        return ROCKCAT_ERR_BUSY;
    const uint8_t out[2] = {what, action};
    return tell(dev, CMD_SENSOR, out, sizeof out);
}

int sensor_read(rockcat_device *dev, rockcat_tdcu *out)
{
    const conversation alone(dev);
    if (!alone.ok)
        return ROCKCAT_ERR_BUSY;
    uint8_t in[3] = {};
    const int r = ask(dev, CMD_SENSOR, in, sizeof in);
    if (r == ROCKCAT_OK)
        *out = rockcat_tdcu{in[0], 0, get16(in + 1)};
    return r;
}

int calibration_start(rockcat_device *dev)
{
    // only a verdict that comes after the start counts
    uint8_t junk[64];
    for (int i = 0; i < 256 && dev->io->read(junk, sizeof junk, 0) > 0; ++i) {
    }
    return sensor_write(dev, SENSOR_CALIBRATED, CALIBRATION_START);
}

// [08 00 30 01] = it worked, ff = it didnt
int calibration_poll(rockcat_device *dev, int *finished)
{
    *finished = 0;
    uint8_t in[64];
    for (int i = 0; i < 256; ++i) {
        const int n = dev->io->read(in, sizeof in, 0);
        if (n <= 0)
            return n;
        if (n < 4 || in[0] != REPORT_EVENT || in[2] != EVENT_CALIBRATION)
            continue;
        if (in[3] != 1)
            return ROCKCAT_ERR_REJECTED;
        *finished = 1;
    }
    return ROCKCAT_OK;
}

int calibration_finish(rockcat_device *dev, int save) { return sensor_write(dev, SENSOR_CALIBRATED, save ? CALIBRATION_KEEP : CALIBRATION_DROP); }
int calibration_off(rockcat_device *dev) { return sensor_write(dev, SENSOR_VERY_LOW, 0); }

int lift_off_get(rockcat_device *dev, int *level)
{
    rockcat_tdcu t{};
    const int r = sensor_read(dev, &t);
    *level = t.mode == SENSOR_VERY_LOW ? ROCKCAT_LIFT_OFF_EXTRA_LOW : t.mode == SENSOR_LOW ? ROCKCAT_LIFT_OFF_LOW : ROCKCAT_LIFT_OFF_CALIBRATED;
    return r;
}

int lift_off_set(rockcat_device *dev, int level) { return sensor_write(dev, level == ROCKCAT_LIFT_OFF_LOW ? SENSOR_LOW : SENSOR_VERY_LOW, 0); }

calibration_ops air_calibration()
{
    calibration_ops c{sensor_read, calibration_start, calibration_poll, calibration_finish, calibration_off, lift_off_get, lift_off_set};
    c.lift_off_levels = 1u << ROCKCAT_LIFT_OFF_EXTRA_LOW | 1u << ROCKCAT_LIFT_OFF_LOW;
    return c;
}
const calibration_ops CALIBRATION = air_calibration();

// is the mouse connected to the dongle, ROCKCAT_ERR_ASLEEP = no
int peer(rockcat_device *dev)
{
    const int r = why_silent(dev);
    return r == ROCKCAT_ERR_BUSY ? ROCKCAT_OK : r;
}

// [64 00 percent 00] from the dongle, Swarm only looks at the third one. it keeps saying the last number when the mouse is gone
int signal_strength(rockcat_device *dev, int *percent)
{
    const conversation alone(dev);
    if (!alone.ok)
        return ROCKCAT_ERR_BUSY;
    int r = peer(dev);
    if (r == ROCKCAT_OK)
        r = send(dev, 0, CMD_SIGNAL, OP_READ);
    uint8_t in[FRAME_SIZE];
    if (r == ROCKCAT_OK)
        r = receive(dev, CMD_SIGNAL, WRITE_MS, 20, in);
    if (r == ROCKCAT_OK)
        *percent = std::min<int>(in[HEAD + 2], 100);
    return r;
}

// from the dll, 06 00 01 06. Swarm asks 20 times in half a second if its done, here it gets a bit longer. anything but a yes is a no
int pair(rockcat_device *dev)
{
    const conversation alone(dev);
    if (!alone.ok)
        return ROCKCAT_ERR_BUSY;
    int r = send(dev, 0, CMD_PAIR, OP_WRITE);
    uint8_t in[FRAME_SIZE];
    for (int i = 0; r == ROCKCAT_OK && i < PAIR_POLLS; ++i) {
        r = receive(dev, CMD_PAIR, PAIR_POLL_MS, 1, in);
        if (r != ROCKCAT_ERR_BUSY)
            return r;
        r = ROCKCAT_OK;
    }
    return r == ROCKCAT_OK ? ROCKCAT_ERR_ASLEEP : r;
}

// [4e 01 01 01 ff] and the lights are the pcs, the same with zeros gives them back
int host(rockcat_device *dev, bool on, bool wait)
{
    const conversation alone(dev);
    if (!alone.ok)
        return ROCKCAT_ERR_BUSY;
    const uint8_t v = on ? 1 : 0;
    const uint8_t out[4] = {v, v, v, 0xff};
    return wait ? tell(dev, CMD_HOST, out, sizeof out) : send(dev, target(dev), CMD_HOST, OP_WRITE, out, sizeof out);
}

int direct_begin(rockcat_device *dev) { return host(dev, true, true); }
int direct_end(rockcat_device *dev) { return host(dev, false, true); }
int direct_switch(rockcat_device *dev, bool on) { return host(dev, on, false); }
int direct_active(rockcat_device *) { return 1; }

// seven rgb and nobody waits for a yes. the two places without a light get the colour of the wheel, in case there is one after all
int direct_frame(rockcat_device *dev, const rockcat_color *colors, int count)
{
    const conversation alone(dev);
    if (!alone.ok)
        return ROCKCAT_ERR_BUSY;
    if (!colors || count != LEDS)
        return ROCKCAT_ERR_ARGUMENT;
    uint8_t out[3 * PLACES];
    for (int i = 0; i < PLACES; ++i) {
        const rockcat_color &c = colors[i >= 1 && i <= LEDS ? i - 1 : 0];
        out[3 * i] = static_cast<uint8_t>((c.r * c.a + 127) / 255);
        out[3 * i + 1] = static_cast<uint8_t>((c.g * c.a + 127) / 255);
        out[3 * i + 2] = static_cast<uint8_t>((c.b * c.a + 127) / 255);
    }
    const int r = send(dev, target(dev), CMD_FRAME, OP_WRITE, out, sizeof out);
    dev->side_last_ms = now_ms();
    return r;
}

// [08 00 what value], 30 bytes, on the same interface as everything else. profile and dpi are from the dll
bool decode_event(const uint8_t *in, int n, rockcat_event *ev)
{
    if (n < 4 || in[0] != REPORT_EVENT)
        return false;
    // the profile counts from 0 here and the dpi level from 1, dont look at me
    if (in[2] == 0x01)
        *ev = rockcat_event{ROCKCAT_EVENT_CHANGED, in[3] + 1, 0};
    else if (in[2] == 0xb0)
        *ev = rockcat_event{ROCKCAT_EVENT_CHANGED, in[3], 0};
    else
        return false;
    return true;
}

const char *input_label(int input)
{
    static const char *names[INPUTS] = {"Left button",       "Right button",     "Wheel click",       "Tilt left",        "Tilt right",
                                        "Wheel up",          "Wheel down",       "DPI up",            "DPI down",         "Upper thumb front",
                                        "Upper thumb back",  "Lower thumb front", "Lower thumb back", "Thumb rest",       "Profile button"};
    return input >= 0 && input < INPUTS ? names[input] : "?";
}

const char *led_label(int led)
{
    static const char *names[LEDS] = {"Wheel", "Front left", "Front right", "Back left", "Back right"};
    return led >= 0 && led < LEDS ? names[led] : "?";
}

const char *layer_label(int layer) { return layer == 0 ? "Normal" : layer == 1 ? "Easy-Shift" : "?"; }

// next to a real one the preview blinked and beat too fast and the wave was too slow. by eye, nobody had a stopwatch
double tempo(int effect)
{
    return effect == ROCKCAT_EFFECT_BLINKING || effect == ROCKCAT_EFFECT_HEARTBEAT ? 0.5 : effect == ROCKCAT_EFFECT_COLORWAVE ? 2 : 1;
}

family_ops air_family(bool dongle)
{
    family_ops f{firmware,      get_active,    set_active,   new_profile, direct_begin, direct_frame, direct_end,
                 direct_switch, direct_active, decode_event, input_label, led_label,    layer_label};
    f.type_label = [](uint8_t type) { return type == ROCKCAT_BT_MACRO ? rockcat_button_type_name(type) : type_label(type); };
    f.type_settable = [](uint8_t type) { return type == ROCKCAT_BT_MACRO || type_settable(type); };
    f.battery = battery;
    f.energy_saving_get = energy_saving_get;
    f.energy_saving_set = energy_saving_set;
    f.device_get = device_get;
    f.device_set = device_set;
    f.calibration = &CALIBRATION;
    if (dongle) {
        f.signal = signal_strength;
        f.pair = pair;
    }
    f.tempo = tempo;
    // it says so itself when somebody switches the profile on it, and over the air an answer takes longer than a frame
    f.ask_every_s = 10;
    return f;
}
const family_ops AIR_FAMILY = air_family(true), CABLE_FAMILY = air_family(false);

constexpr uint64_t bit(int n) { return 1ull << n; }
constexpr uint64_t DRAWN = bit(ROCKCAT_EFFECT_AIMO) | bit(ROCKCAT_EFFECT_COLOR_FLOW) | MOUSE_MORE_EFFECTS;
constexpr uint64_t OWN = bit(ROCKCAT_EFFECT_OFF) | bit(ROCKCAT_EFFECT_FULLY_LIT) | bit(ROCKCAT_EFFECT_BLINKING) | bit(ROCKCAT_EFFECT_BREATHING) |
                         bit(ROCKCAT_EFFECT_HEARTBEAT) | bit(ROCKCAT_EFFECT_COLORWAVE);

#define AIR_CAPS(tested, firmware)                                                                                                  \
    {ROCKCAT_KIND_MOUSE, "kone-xp-air", tested, firmware,                                                                           \
     ROCKCAT_HAS_DPI | ROCKCAT_HAS_MACROS | ROCKCAT_HAS_EASYSHIFT | ROCKCAT_HAS_RGB | ROCKCAT_HAS_LED_BRIGHTNESS | ROCKCAT_HAS_DIRECT_LIGHT | ROCKCAT_HAS_ANGLE_SNAP | \
         ROCKCAT_HAS_CALIBRATION | ROCKCAT_HAS_CALIBRATION_OFF | ROCKCAT_HAS_LIFT_OFF,                                                 \
     PROFILES, INPUTS, LAYERS, LEDS, 5, 50, 19000, 50, {125, 250, 500, 1000, 0}, OWN | DRAWN, DRAWN, 1, 11, ROCKCAT_EFFECT_FULLY_LIT}

std::unique_ptr<transport> air_door(std::unique_ptr<transport> hid, const char *path)
{
    return hid_is_bluetooth(path) ? transport_bluetooth(std::move(hid), path, REPORT_TUNNEL, REPORT_TUNNEL_OUT) : std::move(hid);
}

device_desc cable()
{
    device_desc d{PID_CABLE, "ROCCAT Kone XP Air (cable)", &CABLE_FAMILY, nullptr, REPORT_EVENT, AIR_CAPS(ROCKCAT_TESTED_HARDWARE, "0.030")};
    d.bluetooth_name = "ROCCAT Kone XP Air (bluetooth)";
    d.door = air_door;
    return d;
}

// found by the event report: interface 0 of the dongle has the tunnel too and even answers there, but only interface 2 has the events
const device_desc DEVICES[] = {
    {PID_DONGLE, "ROCCAT Kone XP Air", &AIR_FAMILY, nullptr, REPORT_EVENT, AIR_CAPS(ROCKCAT_TESTED_HARDWARE, "0.030")},
    cable(),
};
const device_registration reg(DEVICES, sizeof DEVICES / sizeof DEVICES[0]);

// ---- a pretend one behind a pretend dongle, answers like the real one did

struct air_sim {
    uint8_t settings[PROFILES][SETTINGS_SIZE] = {}, buttons[PROFILES][BUTTONS_SIZE] = {};
    uint8_t macros[PROFILES * SLOTS][MACRO_SIZE] = {};
    uint8_t active = 0, page[3] = {}, saving = 0xff, lights[3] = {0xff, 0xff, 0xff}, sensor[3] = {}, sensor_before[3] = {};
    uint8_t debounce[DEBOUNCE_SIZE] = {0x11, 0x0d, 0, 10, 10, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 0x6e, 0};
    bool verdict = false; // the calibration is through and nobody has heard yet
    uint8_t answer[FRAME_SIZE] = {};
    int pending = 0; // that many reads say "wait" first
    std::mutex lock;

    air_sim()
    {
        const uint16_t dpi[5] = {400, 800, 1200, 1600, 3200};
        const uint8_t effects[PROFILES] = {9, 9, 10, 3, 1};
        for (int p = 0; p < PROFILES; ++p) {
            uint8_t *s = settings[p], *b = buttons[p];
            const uint8_t start[] = {0x06, SETTINGS_SIZE, static_cast<uint8_t>(p), 0x06, 0x06, 0x1f, 0x01};
            std::memcpy(s, start, sizeof start);
            for (int i = 0; i < 5; ++i) {
                put16(s + S_DPI_X + 2 * i, dpi[i]);
                put16(s + S_DPI_Y + 2 * i, dpi[i]);
            }
            s[S_POLLING] = 3;
            s[S_EFFECT] = effects[p];
            s[S_SPEED] = 6;
            s[S_BRIGHTNESS] = 255;
            s[S_IDLE] = 5;
            for (int i = 0; i < PLACES; ++i) {
                const uint8_t light[LIGHT_STRIDE] = {0x14, 0xff, 0x00, 0x48, 0xff};
                std::memcpy(s + S_LIGHT + LIGHT_STRIDE * i, light, sizeof light);
            }
            put_checksum(s, SETTINGS_SIZE);
            b[0] = 0x07;
            b[1] = BUTTONS_SIZE;
            b[2] = static_cast<uint8_t>(p);
            std::memcpy(b + 3, FACTORY, sizeof FACTORY);
            put_checksum(b, BUTTONS_SIZE);
        }
    }

    void say(const uint8_t *data, size_t len)
    {
        answer[4] = static_cast<uint8_t>(len);
        std::memcpy(answer + HEAD, data, len);
    }

    int set_feature(const uint8_t *buf, size_t len)
    {
        if (len != FRAME_SIZE || buf[0] != REPORT_TUNNEL || buf[4] > CHUNK)
            return ROCKCAT_ERR_IO;
        std::memset(answer, 0, sizeof answer);
        const uint8_t head[4] = {REPORT_TUNNEL, buf[1], buf[2], STATUS_OK};
        std::memcpy(answer, head, sizeof head);
        pending = 1;
        const uint8_t cmd = buf[2], *data = buf + HEAD;
        const size_t n = buf[4], at = page[0] * CHUNK;
        const bool big = cmd == CMD_SETTINGS || cmd == CMD_BUTTONS;
        const size_t size = cmd == CMD_SETTINGS ? SETTINGS_SIZE : BUTTONS_SIZE;
        uint8_t *macro = page[1] < PROFILES && page[2] < SLOTS ? macros[page[1] * SLOTS + page[2]] : nullptr;
        const uint8_t signal[] = {0x64, 0, 97, 0}, here[] = {0, 0, 0, 0, 0, 0, 0, 0, 1};
        if (buf[1] == 0) {
            if (buf[3] == OP_READ && cmd == CMD_SIGNAL)
                say(signal, sizeof signal);
            else if (buf[3] == OP_PEER)
                say(here, sizeof here);
        } else if (buf[3] == OP_READ) {
            const uint8_t status[] = {1, 1, 80, saving, lights[0], lights[1], lights[2], 0x14, 0x32, 0x50, 0x14, 0x32, 0x50};
            const uint8_t version[] = {0, 0xb5, 0xaa, 0x04, 0, 0, 0, 3, 0, 0, 0, 0, 0};
            const uint8_t profile[] = {active, PROFILES};
            if (big && at < size && page[1] < PROFILES)
                say((cmd == CMD_SETTINGS ? settings[page[1]] : buttons[page[1]]) + at, std::min(CHUNK, size - at));
            else if (cmd == CMD_MACRO && macro && at < MACRO_SIZE)
                say(macro + at, std::min(CHUNK, MACRO_SIZE - at));
            else if (cmd == CMD_STATUS)
                say(status, sizeof status);
            else if (cmd == CMD_FIRMWARE)
                say(version, sizeof version);
            else if (cmd == CMD_PROFILE)
                say(profile, sizeof profile);
            else if (cmd == CMD_DEBOUNCE)
                say(debounce, sizeof debounce);
            else if (cmd == CMD_SENSOR)
                say(sensor, sizeof sensor);
        } else if (buf[3] == OP_WRITE && big && n == 2) {
            std::memcpy(page, data, 2);
        } else if (buf[3] == OP_WRITE && big && page[1] < PROFILES && at < size && n == std::min(CHUNK, size - at)) {
            std::memcpy((cmd == CMD_SETTINGS ? settings[page[1]] : buttons[page[1]]) + at, data, n);
        } else if (buf[3] == OP_WRITE && cmd == CMD_MACRO && n == 3) {
            std::memcpy(page, data, 3);
        } else if (buf[3] == OP_WRITE && cmd == CMD_MACRO && macro && at < MACRO_SIZE && n == std::min(CHUNK, MACRO_SIZE - at)) {
            std::memcpy(macro + at, data, n);
        } else if (buf[3] == OP_WRITE && cmd == CMD_PROFILE && data[0] < PROFILES) {
            active = data[0];
        } else if (buf[3] == OP_WRITE && cmd == CMD_MISC && n == 2 && data[0] == 0x08) {
            saving = data[1];
        } else if (buf[3] == OP_WRITE && cmd == CMD_MISC && n == 4 && data[0] == 0x09) {
            std::memcpy(lights, data + 1, 3);
        } else if (buf[3] == OP_WRITE && cmd == CMD_DEBOUNCE && n == DEBOUNCE_SIZE) {
            std::memcpy(debounce, data, n);
        } else if (buf[3] == OP_WRITE && cmd == CMD_SENSOR && n == 2 && data[0] < SENSOR_CALIBRATED) {
            sensor[0] = data[0];
        } else if (buf[3] == OP_WRITE && cmd == CMD_SENSOR && n == 2 && data[1] == CALIBRATION_START) {
            const uint8_t measured[3] = {SENSOR_CALIBRATED, 0x21, 0x43};
            std::memcpy(sensor_before, sensor, 3);
            std::memcpy(sensor, measured, 3);
            verdict = true;
        } else if (buf[3] == OP_WRITE && cmd == CMD_SENSOR && n == 2 && data[1] == CALIBRATION_DROP) {
            std::memcpy(sensor, sensor_before, 3);
        }
        return ROCKCAT_OK;
    }

    int get_feature(uint8_t *buf, size_t len)
    {
        if (buf[0] != REPORT_TUNNEL || len != FRAME_SIZE)
            return ROCKCAT_ERR_IO;
        const uint8_t wait[FRAME_SIZE] = {REPORT_TUNNEL};
        std::memcpy(buf, pending > 0 ? wait : answer, len);
        --pending;
        return static_cast<int>(len);
    }
};

struct door final : transport {
    static air_sim &shared()
    {
        static air_sim s;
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
    int read(uint8_t *buf, size_t len, int timeout_ms) override
    {
        {
            std::lock_guard<std::mutex> g(shared().lock);
            if (shared().verdict && len >= 4) {
                const uint8_t fine[4] = {REPORT_EVENT, 0, EVENT_CALIBRATION, 1};
                std::memcpy(buf, fine, sizeof fine);
                shared().verdict = false;
                return sizeof fine;
            }
        }
        transport::sleep_ms(timeout_ms);
        return 0;
    }
    void sleep_ms(int) override {}
};
const sim_registration sim({"kone-xp-air", PID_DONGLE, "ROCCAT Kone XP Air", 2, [] { return std::unique_ptr<transport>(new door); }});

} // namespace
