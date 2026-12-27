// see reports.h. the status wait mirrors ROCCAT_Swarm_Monitor.exe: every SetFeature is followed by polling report 04
// until the device says "ready" (1) or "invalid" (2) instead of "busy" (3)

#include "internal.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

int get_raw(rockcat_device *dev, uint8_t *buf, size_t len)
{
    if (!dev || !dev->io || !buf || len == 0)
        return ROCKCAT_ERR_ARGUMENT;
    uint8_t id = buf[0];
    int r = dev->io->get_feature(buf, len);
    if (r < 0)
        return r;
    if (buf[0] != id)
        return ROCKCAT_ERR_PROTOCOL;
    return ROCKCAT_OK;
}

int wait_ready(rockcat_device *dev)
{
    return wait_ready_after(dev, dev->wait.first_delay_ms);
}

// last = the status that ended the wait
static int wait_status(rockcat_device *dev, int first_delay_ms, uint8_t *last)
{
    dev->io->sleep_ms(first_delay_ms);
    for (int i = 0; i < dev->wait.max_polls; ++i) {
        uint8_t status[3] = {REPORT_CONTROL, 0, 0};
        int r = dev->io->get_feature(status, sizeof status);
        if (r < 0)
            return r;
        *last = status[1];
        switch (status[1]) {
        case 3: // busy
            dev->io->sleep_ms(dev->wait.poll_delay_ms);
            continue;
        case 2:
            return ROCKCAT_ERR_REJECTED;
        default:
            return ROCKCAT_OK;
        }
    }
    return ROCKCAT_ERR_BUSY;
}

int wait_ready_after(rockcat_device *dev, int first_delay_ms)
{
    uint8_t last = 0;
    return wait_status(dev, first_delay_ms, &last);
}

int set_raw(rockcat_device *dev, const uint8_t *buf, size_t len, bool wait)
{
    if (!dev || !dev->io || !buf || len == 0)
        return ROCKCAT_ERR_ARGUMENT;
    int r = dev->io->set_feature(buf, len);
    if (r < 0)
        return r;
    return wait ? wait_ready(dev) : ROCKCAT_OK;
}

// status 4 after a select ("critical" in roccat-tools) means it was not taken: a Sova MK says that to the first select
// after a write, still busy saving, and then hands out whatever was selected before. so that one gets sent again. a device
// that says 4 for no reason gets the old behaviour after the third try (go ahead and read)
int select_data(rockcat_device *dev, uint8_t a, uint8_t b)
{
    const uint8_t sel[3] = {REPORT_CONTROL, a, b};
    int r = ROCKCAT_OK;
    for (int attempt = 0; attempt < 3; ++attempt) {
        r = set_raw(dev, sel, sizeof sel, false);
        if (r != ROCKCAT_OK)
            return r;
        uint8_t last = 0;
        r = wait_status(dev, dev->wait.select_delay_ms, &last);
        if (r != ROCKCAT_OK || last != 4)
            return r;
    }
    return r;
}

int park_effect(rockcat_device *dev, bool host, bool aimo_too)
{
    const device_desc *desc = dev->desc;
    const uint16_t pid = desc->pid;
    // the profile it was parked in can be another one than the one active now
    int index = -1, parked = -1;
    for (int i = 0; i < desc->caps.profile_count && index < 0; ++i) {
        const std::string kept = config_get(pid, static_cast<uint8_t>(i), "parked_effect");
        if (!kept.empty()) {
            index = i;
            parked = std::atoi(kept.c_str());
        }
    }
    if (host) {
        uint8_t active = 0;
        int r = desc->family->get_active(dev, &active, nullptr);
        if (r != ROCKCAT_OK)
            return r;
        if (index >= 0 && index != active) {
            r = park_effect(dev, false, aimo_too);
            if (r != ROCKCAT_OK)
                return r;
        }
        index = active;
    } else if (index < 0) {
        return ROCKCAT_OK;
    }
    const uint8_t slot = static_cast<uint8_t>(index);
    std::unique_ptr<rockcat_profile> p(desc->family->new_profile(desc, index));
    int stored = 0;
    int r = p->read_light(dev);
    if (r == ROCKCAT_OK)
        r = p->get_int(ROCKCAT_SET_EFFECT, &stored);
    if (r != ROCKCAT_OK)
        return r;
    if (host) {
        if (stored == desc->caps.carrier_effect || (aimo_too && stored == ROCKCAT_EFFECT_AIMO))
            return ROCKCAT_OK;
        config_set(pid, slot, "parked_effect", std::to_string(stored));
        r = p->set_int(ROCKCAT_SET_EFFECT, desc->caps.carrier_effect);
    } else {
        config_set(pid, slot, "parked_effect", "");
        // somebody stored something else in the meantime, that one counts
        if (stored != desc->caps.carrier_effect)
            return ROCKCAT_OK;
        if (p->set_int(ROCKCAT_SET_EFFECT, parked) != ROCKCAT_OK)
            r = p->set_int(ROCKCAT_SET_EFFECT, ROCKCAT_EFFECT_FULLY_LIT);
    }
    return r == ROCKCAT_OK ? p->write(dev) : r;
}

int info_firmware(rockcat_device *dev, uint8_t report, uint8_t size, char *buf, size_t len)
{
    uint8_t info[16] = {report};
    if (size <= sizeof info && get_raw(dev, info, size) == ROCKCAT_OK && info[1] == size && info[2])
        std::snprintf(buf, len, "%d.%02d", info[2] / 100, info[2] % 100);
    else
        std::snprintf(buf, len, "%x.%02x", dev->info.release >> 8, dev->info.release & 0xff);
    return ROCKCAT_OK;
}

void put_checksum(uint8_t *buf, size_t len)
{
    uint16_t sum = rockcat_checksum(buf, len - 2);
    buf[len - 2] = sum & 0xff;
    buf[len - 1] = sum >> 8;
}

bool checksum_ok(const uint8_t *buf, size_t len)
{
    uint16_t stored = buf[len - 2] | (buf[len - 1] << 8);
    return stored == rockcat_checksum(buf, len - 2);
}

uint16_t get16(const uint8_t *p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }

void put16(uint8_t *p, uint16_t v) { p[0] = v & 0xff; p[1] = v >> 8; }

namespace {

constexpr size_t HALF = 0x400, HALF_REPORT = HALF + 2;
// the macro inside the two halves. the Kone AIMO has the same thing behind a 3 byte header and with a checksum, here there is neither
enum : size_t { M_PROFILE = 0, M_BUTTON = 1, M_LOOP = 2, M_SET_NAME = 3, M_NAME = 43, M_COUNT = 75, M_KEYS = 77, M_SIZE = 77 + 4 * ROCKCAT_MACRO_KEYSTROKES };
static_assert(M_SIZE <= 2 * HALF, "a macro has to fit into its two halves");

} // namespace

namespace {

// the macro without whatever report it travels in: profile, slot, loop, the two names, count, keystrokes
// short names: the Tyon layout, see macro_form
constexpr size_t M_SHORT_SET_NAME = 27, M_SHORT_NAME = 51, M_SHORT_LEN = 24;

void macro_decode(const uint8_t *b, int profile, int slot, rockcat_macro *m, bool short_names = false)
{
    std::memset(m, 0, sizeof *m);
    // a slot nobody ever wrote to is erased flash, all ff. thats "no macro" and not 480 presses of key ff
    if (b[M_PROFILE] == 0xff && b[M_BUTTON] == 0xff) {
        m->profile = static_cast<uint8_t>(profile);
        m->button = static_cast<uint8_t>(slot);
        return;
    }
    m->profile = b[M_PROFILE];
    m->button = b[M_BUTTON];
    m->loop = b[M_LOOP];
    if (short_names) {
        std::memcpy(m->set_name, b + M_SHORT_SET_NAME, M_SHORT_LEN);
        std::memcpy(m->name, b + M_SHORT_NAME, M_SHORT_LEN);
    } else {
        std::memcpy(m->set_name, b + M_SET_NAME, 40);
        std::memcpy(m->name, b + M_NAME, 32);
    }
    m->count = std::min<uint16_t>(get16(b + M_COUNT), ROCKCAT_MACRO_KEYSTROKES);
    for (int k = 0; k < m->count; ++k) {
        const uint8_t *e = b + M_KEYS + 4 * k;
        m->keys[k] = rockcat_keystroke{e[0], e[1], get16(e + 2)};
    }
}

void macro_encode(const rockcat_macro &m, uint8_t *b, bool short_names = false)
{
    b[M_PROFILE] = m.profile;
    b[M_BUTTON] = m.button;
    b[M_LOOP] = m.loop;
    if (short_names) {
        std::memcpy(b + M_SHORT_SET_NAME, m.set_name, strnlen(m.set_name, M_SHORT_LEN - 1));
        std::memcpy(b + M_SHORT_NAME, m.name, strnlen(m.name, M_SHORT_LEN - 1));
    } else {
        std::memcpy(b + M_SET_NAME, m.set_name, strnlen(m.set_name, 40));
        std::memcpy(b + M_NAME, m.name, strnlen(m.name, 32));
    }
    put16(b + M_COUNT, m.count);
    for (int k = 0; k < m.count; ++k) {
        uint8_t *e = b + M_KEYS + 4 * k;
        e[0] = m.keys[k].key;
        e[1] = m.keys[k].action;
        put16(e + 2, m.keys[k].delay_ms);
    }
}

} // namespace

int macro_halves_read(rockcat_device *dev, uint8_t report, int profile, int slot, rockcat_macro *m, const macro_form *form)
{
    std::vector<uint8_t> blob(2 * HALF, 0);
    const uint8_t selects[2] = {0x10, 0x20};
    for (int half = 0; half < 2; ++half) {
        int r = select_data(dev, static_cast<uint8_t>(profile | selects[half]), static_cast<uint8_t>(slot));
        if (r != ROCKCAT_OK)
            return r;
        std::vector<uint8_t> rep(HALF_REPORT, 0);
        rep[0] = report;
        r = get_raw(dev, rep.data(), rep.size());
        if (r != ROCKCAT_OK)
            return r;
        std::memcpy(blob.data() + half * HALF, rep.data() + 2, HALF);
    }
    // the Tyon cleans up what it hands out: a slot nobody wrote to comes back with zeros up front and a count of 480
    // in front of erased flash
    if (form && form->short_names && get16(blob.data() + M_COUNT) && blob[M_KEYS] == 0xff && blob[M_KEYS + 1] == 0xff)
        std::memset(blob.data(), 0xff, M_KEYS);
    macro_decode(blob.data(), profile, slot, m, form && form->short_names);
    return ROCKCAT_OK;
}

int macro_halves_write(rockcat_device *dev, uint8_t report, const rockcat_macro &m, const macro_form *form)
{
    std::vector<uint8_t> blob(2 * HALF, 0);
    uint8_t *b = blob.data();
    macro_encode(m, b, form && form->short_names);
    for (int half = 0; half < 2; ++half) {
        std::vector<uint8_t> rep(HALF_REPORT, 0);
        rep[0] = report;
        rep[1] = static_cast<uint8_t>(half + 1);
        std::memcpy(rep.data() + 2, b + half * HALF, HALF);
        int r = set_raw(dev, rep.data(), rep.size(), true);
        if (r != ROCKCAT_OK)
            return r;
        if (form)
            dev->io->sleep_ms(half == 0 ? form->half_delay_ms : form->done_delay_ms);
    }
    return ROCKCAT_OK;
}

int macro_single_read(rockcat_device *dev, uint8_t report, int profile, int slot, rockcat_macro *m)
{
    int r = select_data(dev, static_cast<uint8_t>(profile), static_cast<uint8_t>(slot));
    if (r != ROCKCAT_OK)
        return r;
    std::vector<uint8_t> rep(MACRO_SINGLE_SIZE, 0);
    rep[0] = report;
    r = get_raw(dev, rep.data(), rep.size());
    if (r != ROCKCAT_OK)
        return r;
    // erased flash has no checksum to speak of, a written macro has one
    if (!(rep[3] == 0xff && rep[4] == 0xff) && !checksum_ok(rep.data(), rep.size()))
        return ROCKCAT_ERR_CHECKSUM;
    macro_decode(rep.data() + 3, profile, slot, m);
    return ROCKCAT_OK;
}

int macro_single_write(rockcat_device *dev, uint8_t report, const rockcat_macro &m)
{
    std::vector<uint8_t> rep(MACRO_SINGLE_SIZE, 0);
    rep[0] = report;
    put16(rep.data() + 1, static_cast<uint16_t>(rep.size()));
    macro_encode(m, rep.data() + 3);
    put_checksum(rep.data(), rep.size());
    return set_raw(dev, rep.data(), rep.size(), true);
}
