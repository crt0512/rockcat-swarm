// rockcat-swarm core library: finding and opening devices, raw report access, the bits every device shares.
//
// Report flow mirrors ROCCAT_Swarm_Monitor.exe (kone_aimo_base_device_c):
//   * every SetFeature is followed by polling report 0x04 until the device
//     reports "ready" (status byte 1) / "invalid" (2) instead of "busy" (3);
//   * per-profile data is read by first writing a 0x04 "select" report and
//     then fetching the data report with GetFeature.

#include "internal.h"
#include "kb_effects.h"

#include <dirent.h>
#include <map>
#include <sys/stat.h>
#include <mutex>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <string>
#include <vector>

namespace {

bool g_initialised = false;
std::mutex g_init_lock;

const char *env(const char *name)
{
    const char *v = std::getenv(name);
    return v && *v ? v : nullptr;
}

rockcat_device_info to_info(const hid_node &n, const char *name)
{
    rockcat_device_info info;
    std::memset(&info, 0, sizeof info);
    std::snprintf(info.path, sizeof info.path, "%s", n.path.c_str());
    info.vendor_id = n.vid;
    info.product_id = n.pid;
    info.release = n.release;
    info.interface_number = n.interface_number;
    std::snprintf(info.name, sizeof info.name, "%s", name);
    std::snprintf(info.serial, sizeof info.serial, "%s", n.serial.c_str());
    return info;
}

// every hidraw node of a ROCCAT device, supported or not. with ROCKCAT_REPLAY set the recording is the only device there is
std::vector<rockcat_device_info> scan_raw_now()
{
    std::vector<rockcat_device_info> found;
    if (const char *file = env("ROCKCAT_REPLAY")) {
        rockcat_device_info info;
        if (transport_replay(file, &info))
            found.push_back(info);
        return found;
    }
    if (const char *names = env("ROCKCAT_SIM")) {
        // (one, or several with commas)
        std::stringstream all(names);
        for (std::string name; std::getline(all, name, ',');) {
            rockcat_device_info info;
            if (transport_sim(name, &info))
                found.push_back(info);
        }
        return found;
    }
    for (const hid_node &n : hid_nodes(ROCKCAT_VID))
        found.push_back(to_info(n, n.product.c_str()));
    // of Turtle Beach only the ones in the table: they make all kinds of things that are none of our business
    for (const hid_node &n : hid_nodes(ROCKCAT_VID_TURTLE_BEACH))
        if (device_find(n.vid, n.pid))
            found.push_back(to_info(n, n.product.c_str()));
    // pretend devices somebody plugged in (the debug menu of the gui), next to the real ones
    for (const std::string &name : sims_plugged()) {
        rockcat_device_info info;
        if (transport_sim(name, &info))
            found.push_back(info);
    }
    return found;
}

// Collects the control interface of every supported device. When the report
// descriptor cannot be read the device's interface 0 is used as fallback.
std::vector<rockcat_device_info> scan_now(const std::vector<rockcat_device_info> &raw)
{
    std::vector<rockcat_device_info> found, fallback;
    // a matching node, whether the probe report is a feature report on it, and which usb device it belongs to
    struct hit {
        size_t at;
        bool feature;
        std::string usb;
    };
    std::vector<hit> hits;
    // neither a recording nor a simulated device has a report descriptor to look at
    const bool all_pretend = env("ROCKCAT_REPLAY") || env("ROCKCAT_SIM");
    for (rockcat_device_info info : raw) {
        const bool replay = all_pretend || std::strncmp(info.path, "sim:", 4) == 0;
        const device_desc *m = device_find(info.vendor_id, info.product_id);
        if (!m)
            continue;
        if (!replay)
            std::snprintf(info.name, sizeof info.name, "%s", info.interface_number < 0 && m->bluetooth_name ? m->bluetooth_name : m->name);
        if (m->interface_number >= 0) {
            if (replay || info.interface_number == m->interface_number)
                found.push_back(info);
            continue;
        }
        std::vector<uint8_t> ids;
        if (!replay)
            ids = hid_report_ids(info.path);
        if (replay || std::find(ids.begin(), ids.end(), m->probe_report) != ids.end()) {
            if (!replay) {
                const std::vector<uint8_t> feature = hid_feature_report_ids(info.path);
                hits.push_back({found.size(), std::find(feature.begin(), feature.end(), m->probe_report) != feature.end(),
                                hid_usb_device(info.path)});
            }
            found.push_back(info);
        } else if (info.interface_number == 0) {
            fallback.push_back(info);
        }
    }
    // the probe report id can also turn up as an input report on another interface (the Kain 120: report 4 is the mouse
    // on its keyboard interface and the control report on interface 3). where one node of a usb device has it as a
    // feature report, the others of that device that only have it some other way are not the device a second time
    std::vector<bool> drop(found.size(), false);
    for (const hit &h : hits)
        if (!h.feature && !h.usb.empty())
            for (const hit &o : hits)
                if (o.feature && o.usb == h.usb)
                    drop[h.at] = true;
    std::vector<rockcat_device_info> kept;
    for (size_t i = 0; i < found.size(); ++i)
        if (!drop[i])
            kept.push_back(found[i]);
    return kept.empty() ? fallback : kept;
}

// what /dev has in hidraw nodes right now: the name, inode and change time of each, and the pretend devices plugged in.
// the same as last time means nothing got plugged in or out or had its permissions changed, and the last scan still
// stands. a scan walks all of sysfs (libudev) and reads report descriptors, this is one directory read and a stat per
// node, so the gui can look every two seconds without that costing anything
std::string plug_signature()
{
    std::vector<std::string> nodes;
    if (DIR *d = opendir("/dev")) {
        while (dirent *e = readdir(d)) {
            if (std::strncmp(e->d_name, "hidraw", 6) != 0)
                continue;
            struct stat st;
            const std::string path = std::string("/dev/") + e->d_name;
            if (stat(path.c_str(), &st) != 0)
                continue;
            char line[320];
            std::snprintf(line, sizeof line, "%s %llu %lld.%09ld %o %u %u\n", e->d_name, static_cast<unsigned long long>(st.st_ino),
                          static_cast<long long>(st.st_ctim.tv_sec), st.st_ctim.tv_nsec, static_cast<unsigned>(st.st_mode),
                          static_cast<unsigned>(st.st_uid), static_cast<unsigned>(st.st_gid));
            nodes.push_back(line);
        }
        closedir(d);
    }
    std::sort(nodes.begin(), nodes.end());
    std::string sig;
    for (const std::string &n : nodes)
        sig += n;
    for (const std::string &name : sims_plugged())
        sig += "sim " + name + "\n";
    return sig;
}

struct scan_cache {
    std::mutex lock;
    bool valid = false;
    std::string signature;
    std::vector<rockcat_device_info> raw, supported;
};

scan_cache &cache()
{
    static scan_cache c;
    return c;
}

// both scans at once, or what the last one found when /dev looks the same. a recording or ROCKCAT_SIM is always looked at fresh
void scan_cached(std::vector<rockcat_device_info> *raw, std::vector<rockcat_device_info> *supported)
{
    if (env("ROCKCAT_REPLAY") || env("ROCKCAT_SIM")) {
        std::vector<rockcat_device_info> all = scan_raw_now();
        if (supported)
            *supported = scan_now(all);
        if (raw)
            *raw = all;
        return;
    }
    scan_cache &c = cache();
    std::lock_guard<std::mutex> g(c.lock);
    std::string sig = plug_signature();
    if (!c.valid || sig != c.signature) {
        c.raw = scan_raw_now();
        c.supported = scan_now(c.raw);
        // a node can appear between the signature and the scan, then the next call looks again
        c.signature = sig;
        c.valid = sig == plug_signature();
    }
    if (raw)
        *raw = c.raw;
    if (supported)
        *supported = c.supported;
}

std::vector<rockcat_device_info> scan_raw()
{
    std::vector<rockcat_device_info> out;
    scan_cached(&out, nullptr);
    return out;
}

std::vector<rockcat_device_info> scan()
{
    std::vector<rockcat_device_info> out;
    scan_cached(nullptr, &out);
    return out;
}

// real node, or the recording when ROCKCAT_REPLAY is set. ROCKCAT_CAPTURE writes everything that happens into a file
std::unique_ptr<transport> open_transport(rockcat_device_info &info)
{
    if (const char *file = env("ROCKCAT_REPLAY"))
        return transport_replay(file, nullptr);
    const bool pretend = std::strncmp(info.path, "sim:", 4) == 0;
    std::unique_ptr<transport> io = pretend ? transport_sim(info.path + 4, nullptr) : transport_open_hid(info.path);
    // under the recorder on purpose, so a recording of such a device plays back without whatever the door needs
    const device_desc *desc = device_find(info.vendor_id, info.product_id);
    if (io && !pretend && desc && desc->door)
        io = desc->door(std::move(io), info.path);
    if (io)
        if (const char *file = env("ROCKCAT_CAPTURE"))
            io = transport_record(std::move(io), file, info);
    return io;
}

int ensure_init()
{
    return rockcat_init();
}

} // namespace

std::mutex &device_mutex(rockcat_device *dev)
{
    static std::mutex guard;
    static std::map<std::string, std::unique_ptr<std::mutex>> locks;
    std::lock_guard<std::mutex> g(guard);
    std::unique_ptr<std::mutex> &m = locks[dev ? dev->info.path : ""];
    if (!m)
        m.reset(new std::mutex);
    return *m;
}

rockcat_device *device_from_transport(std::unique_ptr<transport> io, const rockcat_device_info &info)
{
    if (!io)
        return nullptr;
    auto *dev = new rockcat_device;
    dev->io = std::move(io);
    dev->info = info;
    dev->desc = device_find(info.vendor_id, info.product_id);
    if (dev->desc)
        dev->wait.select_delay_ms = dev->desc->select_delay_ms;
    return dev;
}

extern "C" {

const char *rockcat_version(void)
{
    return ROCKCAT_VERSION_STRING;
}

const char *rockcat_strerror(int error)
{
    switch (error) {
    case ROCKCAT_OK:            return "success";
    case ROCKCAT_ERR_INIT:      return "failed to initialise hidapi";
    case ROCKCAT_ERR_NO_DEVICE: return "no supported ROCCAT device found";
    case ROCKCAT_ERR_ACCESS:    return "cannot open device (check udev permissions)";
    case ROCKCAT_ERR_IO:        return "HID feature report transfer failed";
    case ROCKCAT_ERR_BUSY:      return "device stayed busy";
    case ROCKCAT_ERR_REJECTED:  return "device rejected the data";
    case ROCKCAT_ERR_CHECKSUM:  return "checksum mismatch in data read from device";
    case ROCKCAT_ERR_ARGUMENT:  return "invalid argument";
    case ROCKCAT_ERR_PROTOCOL:  return "unexpected answer from device";
    case ROCKCAT_ERR_UNSUPPORTED: return "this device has no such thing";
    case ROCKCAT_ERR_ASLEEP:    return "the mouse doesnt answer its dongle, is it off or asleep?";
    case ROCKCAT_ERR_FIRMWARE:  return "its firmware has no room for a macro there (a Kone XP Air before 0.051: nothing on profile 5)";
    default:                   return "unknown error";
    }
}

int rockcat_init(void)
{
    std::lock_guard<std::mutex> g(g_init_lock);
    if (g_initialised)
        return ROCKCAT_OK;
    if (hid_backend_init() != ROCKCAT_OK)
        return ROCKCAT_ERR_INIT;
    g_initialised = true;
    return ROCKCAT_OK;
}

void rockcat_exit(void)
{
    std::lock_guard<std::mutex> g(g_init_lock);
    if (g_initialised)
        hid_backend_exit();
    g_initialised = false;
}

int rockcat_enumerate(rockcat_device_info *out, int max)
{
    int r = ensure_init();
    if (r != ROCKCAT_OK)
        return r;
    auto found = scan();
    for (int i = 0; i < static_cast<int>(found.size()) && i < max && out; ++i)
        out[i] = found[i];
    return static_cast<int>(found.size());
}

int rockcat_open(const char *path, rockcat_device **out)
{
    if (!out)
        return ROCKCAT_ERR_ARGUMENT;
    *out = nullptr;
    int r = ensure_init();
    if (r != ROCKCAT_OK)
        return r;

    auto found = scan();
    const rockcat_device_info *chosen = nullptr;
    for (const auto &i : found)
        if (!path || std::strcmp(path, i.path) == 0) {
            chosen = &i;
            break;
        }
    if (!chosen)
        return ROCKCAT_ERR_NO_DEVICE;

    rockcat_device_info info = *chosen;
    *out = device_from_transport(open_transport(info), info);
    return *out ? ROCKCAT_OK : ROCKCAT_ERR_ACCESS;
}

int rockcat_enumerate_raw(rockcat_device_info *out, int max)
{
    int r = ensure_init();
    if (r != ROCKCAT_OK)
        return r;
    auto found = scan_raw();
    for (int i = 0; i < static_cast<int>(found.size()) && i < max && out; ++i)
        out[i] = found[i];
    return static_cast<int>(found.size());
}

int rockcat_open_raw(const char *path, rockcat_device **out)
{
    if (!out || (!path && !env("ROCKCAT_REPLAY") && !env("ROCKCAT_SIM")))
        return ROCKCAT_ERR_ARGUMENT;
    *out = nullptr;
    int r = ensure_init();
    if (r != ROCKCAT_OK)
        return r;
    for (rockcat_device_info info : scan_raw())
        if (!path || std::strcmp(path, info.path) == 0) {
            *out = device_from_transport(open_transport(info), info);
            return *out ? ROCKCAT_OK : ROCKCAT_ERR_ACCESS;
        }
    return ROCKCAT_ERR_NO_DEVICE;
}

int rockcat_report_ids(const char *path, uint8_t *ids, int max)
{
    if (!path)
        return ROCKCAT_ERR_ARGUMENT;
    int r = ensure_init();
    if (r != ROCKCAT_OK)
        return r;
    std::vector<uint8_t> found = hid_report_ids(path);
    for (int i = 0; i < static_cast<int>(found.size()) && i < max && ids; ++i)
        ids[i] = found[i];
    return static_cast<int>(found.size());
}

int rockcat_replay_verdict(rockcat_device *dev, int finished)
{
    if (!dev || !dev->io)
        return ROCKCAT_ERR_ARGUMENT;
    return dev->io->verdict(finished != 0);
}

void rockcat_close(rockcat_device *dev)
{
    delete dev;
}

int rockcat_get_info(rockcat_device *dev, rockcat_device_info *info)
{
    if (!dev || !info)
        return ROCKCAT_ERR_ARGUMENT;
    *info = dev->info;
    return ROCKCAT_OK;
}

uint16_t rockcat_checksum(const uint8_t *buf, size_t len)
{
    uint16_t sum = 0;
    for (size_t i = 0; i < len; ++i)
        sum = static_cast<uint16_t>(sum + buf[i]);
    return sum;
}

int rockcat_feature_get(rockcat_device *dev, uint8_t *buf, size_t len)
{
    return get_raw(dev, buf, len);
}

int rockcat_feature_set(rockcat_device *dev, const uint8_t *buf, size_t len)
{
    return set_raw(dev, buf, len, true);
}

int rockcat_feature_send(rockcat_device *dev, const uint8_t *buf, size_t len)
{
    return set_raw(dev, buf, len, false);
}

int rockcat_feature_read(rockcat_device *dev, uint8_t *buf, size_t len)
{
    if (!dev || !dev->io || !buf || len == 0)
        return ROCKCAT_ERR_ARGUMENT;
    return dev->io->get_feature(buf, len);
}

int rockcat_read(rockcat_device *dev, uint8_t *buf, size_t len, int timeout_ms)
{
    if (!dev || !dev->io || !buf || len == 0)
        return ROCKCAT_ERR_ARGUMENT;
    return dev->io->read(buf, len, timeout_ms);
}

/* ---- settings ---------------------------------------------------------- */

int rockcat_polling_rate_hz(uint8_t rate)
{
    static const int hz[] = {125, 250, 500, 1000};
    return rate < 4 ? hz[rate] : 0;
}

const char *rockcat_effect_name(uint8_t effect)
{
    switch (effect) {
    case ROCKCAT_EFFECT_OFF:         return "Off";
    case ROCKCAT_EFFECT_FULLY_LIT:   return "Fully lit";
    case ROCKCAT_EFFECT_BLINKING:    return "Blinking";
    case ROCKCAT_EFFECT_BREATHING:   return "Breathing";
    case ROCKCAT_EFFECT_HEARTBEAT:   return "Heartbeat";
    case ROCKCAT_EFFECT_COLOR_CYCLE: return "Colour cycle";
    case ROCKCAT_EFFECT_SNAKE:       return "Snake";
    case ROCKCAT_EFFECT_BREATHING_2: return "Breathing 2.0";
    case ROCKCAT_EFFECT_HEARTBEAT_2: return "Heartbeat 2.0";
    case ROCKCAT_EFFECT_AIMO:        return "AIMO";
    case ROCKCAT_EFFECT_COLORWAVE:   return "Colorwave";
    case ROCKCAT_EFFECT_FADE:        return "Fade FX";
    case ROCKCAT_EFFECT_EQUALIZER:   return "Equalizer";
    case ROCKCAT_EFFECT_RIPPLE:      return "Ripple FX";
    case ROCKCAT_EFFECT_WAVE:        return "Wave";
    case ROCKCAT_EFFECT_HEATMAP:     return "Heatmap";
    case ROCKCAT_EFFECT_GAME_PRESET: return "Game preset";
    case ROCKCAT_EFFECT_FIRE:        return "Fire";
    case ROCKCAT_EFFECT_DRIP:        return "Drip";
    case ROCKCAT_EFFECT_COLOR_FLOW:  return "Colour flow, smooth";
    case ROCKCAT_EFFECT_IMPULSE:     return "Impulse";
    case ROCKCAT_EFFECT_LASER:       return "Laser";
    case ROCKCAT_EFFECT_FERROFLUID:  return "Ferrofluid";
    case ROCKCAT_EFFECT_WATER:       return "Water waves";
    case ROCKCAT_EFFECT_RAIN:        return "Rain and snow";
    case ROCKCAT_EFFECT_CRT:         return "CRT";
    case ROCKCAT_EFFECT_GIF:         return "GIF";
    case ROCKCAT_EFFECT_LUA:         return "Lua script";
    case ROCKCAT_EFFECT_SPOTLIGHT:   return "Spotlight";
    case ROCKCAT_EFFECT_STROBE:      return "Strobe";
    case ROCKCAT_EFFECT_BANNER:      return "Text banner";
    case ROCKCAT_EFFECT_SNAIL:       return "Snail";
    case ROCKCAT_EFFECT_RADAR:       return "Radar";
    case ROCKCAT_EFFECT_SCANNING:    return "Scanning";
    default:                        return nullptr;
    }
}

int rockcat_effect_is_software(uint8_t effect)
{
    return effect == ROCKCAT_EFFECT_HEARTBEAT || effect == ROCKCAT_EFFECT_BREATHING_2 ||
           effect == ROCKCAT_EFFECT_HEARTBEAT_2 || effect == ROCKCAT_EFFECT_AIMO;
}

const char *rockcat_effect_color(int index, rockcat_color *out)
{
    // the palette a Suora FX comes with, the blue is the keyboards idea of blue
    static const struct { const char *name; rockcat_color c; } COLORS[ROCKCAT_EFFECT_COLORS] = {
        {"Red", {255, 255, 0, 0}},    {"Green", {255, 0, 255, 0}},     {"Yellow", {255, 255, 255, 0}}, {"Blue", {255, 0, 0x64, 255}},
        {"Cyan", {255, 0, 255, 255}}, {"Magenta", {255, 255, 0, 255}}, {"White", {255, 255, 255, 255}}, {"All of them in turn", {255, 255, 255, 255}}};
    if (index < 0 || index >= ROCKCAT_EFFECT_COLORS)
        return nullptr;
    if (out)
        *out = COLORS[index].c;
    return COLORS[index].name;
}

int rockcat_effect_takes(const rockcat_caps *caps, int effect, rockcat_setting which)
{
    const device_desc *d = device_of(caps);
    return d && d->family->effect_takes ? d->family->effect_takes(effect, which) : 1;
}

uint64_t rockcat_engine_effects(const rockcat_caps *caps)
{
    if (!caps)
        return 0;
    if (!caps->software_effects || !(caps->features & ROCKCAT_HAS_DIRECT_LIGHT))
        return caps->software_effects;
    // the Kone AIMO has a worker of its own that draws every effect the mouse has, AIMO stored meanwhile
    // (the Vulcan TKL has AIMO as its carrier too, but it is a keyboard and drawn like the others)
    if (caps->carrier_effect == ROCKCAT_EFFECT_AIMO && caps->kind == ROCKCAT_KIND_MOUSE)
        return caps->effects & ~(uint64_t(1) << ROCKCAT_EFFECT_OFF);
    // one colour for the whole board: nothing that runs over the keys or starts at one
    const uint64_t places = uint64_t(1) << ROCKCAT_EFFECT_FADE | uint64_t(1) << ROCKCAT_EFFECT_RIPPLE | uint64_t(1) << ROCKCAT_EFFECT_WAVE;
    return caps->software_effects | (caps->effects & KB_FX_LOOKALIKES & ~(caps->features & ROCKCAT_DIRECT_ONE_COLOUR ? places : 0));
}

} // extern "C"
