// a mouse on bluetooth is a hidraw node like any other, up to its feature reports: bluez (seen on 5.82, fixed in 5.85) answers the kernel with
// a request number cut down to 8 bits, the kernel waits for the real one, and after 5 seconds everybody gives up. the mouse did answer though.
// so out goes an output report, those need no answer, and the feature report gets read from bluez itself over dbus. it lets anybody read them.
// writing them there is a no (NotAuthorized), otherwise the hidraw node wouldnt be needed at all

#include "transport.h"

#include <cstdio>
#include <cstring>

namespace {

std::string sysfs_line(const std::string &path, const char *key)
{
    const size_t slash = path.rfind('/');
    const std::string file = "/sys/class/hidraw/" + (slash == std::string::npos ? path : path.substr(slash + 1)) + "/device/uevent";
    std::string out;
    if (FILE *f = std::fopen(file.c_str(), "r")) {
        char line[256];
        const size_t n = std::strlen(key);
        while (std::fgets(line, sizeof line, f))
            if (std::strncmp(line, key, n) == 0 && line[n] == '=') {
                out = line + n + 1;
                while (!out.empty() && out.back() == '\n')
                    out.pop_back();
                break;
            }
        std::fclose(f);
    }
    return out;
}

} // namespace

// (0005 is the bus number of bluetooth, usb is 0003)
bool hid_is_bluetooth(const std::string &path)
{
    return sysfs_line(path, "HID_ID").compare(0, 5, "0005:") == 0;
}

#ifdef ROCKCAT_HAVE_SDBUS

#include <map>
#include <mutex>
#include <strings.h>
// libsystemd and elogind have it in the same place, basu doesnt
#if __has_include(<systemd/sd-bus.h>) && !defined ROCKCAT_BASU
#include <systemd/sd-bus.h>
#else
#include <basu/sd-bus.h>
#endif

namespace {

constexpr const char *BLUEZ = "org.bluez";
constexpr const char *CHARACTERISTIC = "org.bluez.GattCharacteristic1", *DESCRIPTOR = "org.bluez.GattDescriptor1";
// a hid report, and the note next to it that says [report id, 1 input 2 output 3 feature]
constexpr const char *UUID_REPORT = "00002a4d-", *UUID_REFERENCE = "00002908-";
// a read takes 40 ms. a mouse that just went away would take 30 s
constexpr uint64_t PATIENCE_US = 2 * 1000 * 1000;

struct gatt_thing {
    std::string interface, uuid, address;
    std::vector<uint8_t> value;
};

int read_string(sd_bus_message *m, std::string *out)
{
    const char *s = nullptr;
    int r = sd_bus_message_enter_container(m, 'v', "s");
    if (r >= 0 && (r = sd_bus_message_read(m, "s", &s)) >= 0)
        *out = s;
    return r < 0 ? r : sd_bus_message_exit_container(m);
}

int read_bytes(sd_bus_message *m, std::vector<uint8_t> *out)
{
    const void *data = nullptr;
    size_t n = 0;
    int r = sd_bus_message_enter_container(m, 'v', "ay");
    if (r >= 0 && (r = sd_bus_message_read_array(m, 'y', &data, &n)) >= 0)
        out->assign(static_cast<const uint8_t *>(data), static_cast<const uint8_t *>(data) + n);
    return r < 0 ? r : sd_bus_message_exit_container(m);
}

int read_properties(sd_bus_message *m, gatt_thing *t)
{
    int r = sd_bus_message_enter_container(m, 'a', "{sv}");
    while (r >= 0 && (r = sd_bus_message_enter_container(m, 'e', "sv")) > 0) {
        const char *key = "";
        r = sd_bus_message_read(m, "s", &key);
        if (r >= 0)
            r = !std::strcmp(key, "UUID")      ? read_string(m, &t->uuid)
                : !std::strcmp(key, "Address") ? read_string(m, &t->address)
                : !std::strcmp(key, "Value")   ? read_bytes(m, &t->value)
                                               : sd_bus_message_skip(m, "v");
        if (r >= 0)
            r = sd_bus_message_exit_container(m);
    }
    return r < 0 ? r : sd_bus_message_exit_container(m);
}

// everything bluez knows, only the three kinds of things that matter here are kept
std::map<std::string, gatt_thing> bluez_objects(sd_bus *bus)
{
    std::map<std::string, gatt_thing> out;
    sd_bus_message *m = nullptr;
    int r = sd_bus_call_method(bus, BLUEZ, "/", "org.freedesktop.DBus.ObjectManager", "GetManagedObjects", nullptr, &m, "");
    if (r >= 0)
        r = sd_bus_message_enter_container(m, 'a', "{oa{sa{sv}}}");
    while (r >= 0 && (r = sd_bus_message_enter_container(m, 'e', "oa{sa{sv}}")) > 0) {
        const char *path = "";
        r = sd_bus_message_read(m, "o", &path);
        if (r >= 0)
            r = sd_bus_message_enter_container(m, 'a', "{sa{sv}}");
        while (r >= 0 && (r = sd_bus_message_enter_container(m, 'e', "sa{sv}")) > 0) {
            const char *interface = "";
            r = sd_bus_message_read(m, "s", &interface);
            if (r >= 0 && (!std::strcmp(interface, "org.bluez.Device1") || !std::strcmp(interface, CHARACTERISTIC) || !std::strcmp(interface, DESCRIPTOR))) {
                gatt_thing t;
                t.interface = interface;
                r = read_properties(m, &t);
                out[path] = t;
            } else if (r >= 0) {
                r = sd_bus_message_skip(m, "a{sv}");
            }
            if (r >= 0)
                r = sd_bus_message_exit_container(m);
        }
        if (r >= 0)
            r = sd_bus_message_exit_container(m);
        if (r >= 0)
            r = sd_bus_message_exit_container(m);
    }
    sd_bus_message_unref(m);
    return out;
}

bool read_value(sd_bus *bus, const std::string &path, const char *interface, std::vector<uint8_t> *out)
{
    sd_bus_message *m = nullptr;
    const void *data = nullptr;
    size_t n = 0;
    int r = sd_bus_call_method(bus, BLUEZ, path.c_str(), interface, "ReadValue", nullptr, &m, "a{sv}", 0);
    if (r >= 0)
        r = sd_bus_message_read_array(m, 'y', &data, &n);
    if (r >= 0)
        out->assign(static_cast<const uint8_t *>(data), static_cast<const uint8_t *>(data) + n);
    sd_bus_message_unref(m);
    return r >= 0;
}

bool starts_with(const std::string &s, const std::string &with) { return s.compare(0, with.size(), with) == 0; }

std::string find_feature(sd_bus *bus, const std::string &address, uint8_t id)
{
    const std::map<std::string, gatt_thing> all = bluez_objects(bus);
    std::string device;
    for (const auto &o : all)
        if (!o.second.address.empty() && strcasecmp(o.second.address.c_str(), address.c_str()) == 0)
            device = o.first + "/";
    if (device.empty())
        return "";
    for (const auto &o : all) {
        if (!starts_with(o.first, device) || o.second.interface != DESCRIPTOR || !starts_with(o.second.uuid, UUID_REFERENCE))
            continue;
        const std::string above = o.first.substr(0, o.first.rfind('/'));
        const auto report = all.find(above);
        if (report == all.end() || !starts_with(report->second.uuid, UUID_REPORT))
            continue;
        // bluez remembers it once somebody asked
        std::vector<uint8_t> note = o.second.value;
        if (note.size() != 2 && !read_value(bus, o.first, DESCRIPTOR, &note))
            continue;
        if (note.size() == 2 && note[0] == id && note[1] == 3)
            return above;
    }
    return "";
}

// looking for it can take a third of a second, and the gui opens a device all the time
std::mutex g_found_lock;
std::map<std::string, std::string> g_found;

struct bluetooth_transport final : transport {
    std::unique_ptr<transport> hid;
    std::string address;
    uint8_t feature, output;
    sd_bus *bus = nullptr;

    bluetooth_transport(std::unique_ptr<transport> h, std::string a, uint8_t f, uint8_t o)
        : hid(std::move(h)), address(std::move(a)), feature(f), output(o)
    {
    }
    ~bluetooth_transport() override { sd_bus_flush_close_unref(bus); }

    std::string characteristic(bool again)
    {
        std::lock_guard<std::mutex> g(g_found_lock);
        std::string &known = g_found[address];
        if (again || known.empty())
            known = find_feature(bus, address, feature);
        return known;
    }

    int get_feature(uint8_t *buf, size_t len) override
    {
        if (len < 2 || buf[0] != feature)
            return ROCKCAT_ERR_UNSUPPORTED;
        if (!bus) {
            if (sd_bus_open_system(&bus) < 0)
                return ROCKCAT_ERR_IO;
            sd_bus_set_method_call_timeout(bus, PATIENCE_US);
        }
        std::vector<uint8_t> got;
        for (int i = 0; i < 2; ++i) {
            const std::string at = characteristic(i > 0);
            if (at.empty() || !read_value(bus, at, CHARACTERISTIC, &got))
                continue;
            // no report id in front over the air
            const size_t n = got.size() < len - 1 ? got.size() : len - 1;
            std::memcpy(buf + 1, got.data(), n);
            return static_cast<int>(n + 1);
        }
        return ROCKCAT_ERR_IO;
    }

    int set_feature(const uint8_t *buf, size_t len) override
    {
        if (len < 2 || buf[0] != feature)
            return ROCKCAT_ERR_UNSUPPORTED;
        std::vector<uint8_t> out(buf, buf + len);
        out[0] = output;
        return hid->write(out.data(), out.size());
    }

    int read(uint8_t *buf, size_t len, int timeout_ms) override { return hid->read(buf, len, timeout_ms); }
    int write(const uint8_t *buf, size_t len) override { return hid->write(buf, len); }
};

} // namespace

std::unique_ptr<transport> transport_bluetooth(std::unique_ptr<transport> hid, const std::string &path, uint8_t feature, uint8_t output)
{
    return std::unique_ptr<transport>(new bluetooth_transport(std::move(hid), sysfs_line(path, "HID_UNIQ"), feature, output));
}

#else

// built without libsystemd, elogind and basu: straight through the kernel, thats fine from bluez 5.85 on
std::unique_ptr<transport> transport_bluetooth(std::unique_ptr<transport> hid, const std::string &, uint8_t, uint8_t)
{
    return hid;
}

#endif
