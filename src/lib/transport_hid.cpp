// the real thing: hidraw through hidapi. this is the only file that includes hidapi

#include "transport.h"

#include <hidapi/hidapi.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <dirent.h>
#include <mutex>
#include <thread>

void transport::sleep_ms(int ms)
{
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

namespace {

// hidapi keeps the error of the last open in one place for the whole program and frees the one before, so two threads
// opening something at the same time trip over each other. talking to a device that is open is fine
std::mutex hid_lock;

hid_device *open_path(const std::string &path)
{
    std::lock_guard<std::mutex> g(hid_lock);
    return hid_open_path(path.c_str());
}

std::string narrow(const wchar_t *src)
{
    std::string out;
    for (; src && *src; ++src)
        out += *src < 0x80 ? static_cast<char>(*src) : '?';
    return out;
}

struct hid_transport final : transport {
    hid_device *hid;
    explicit hid_transport(hid_device *h) : hid(h) {}
    ~hid_transport() override { hid_close(hid); }

    int get_feature(uint8_t *buf, size_t len) override
    {
        int r = hid_get_feature_report(hid, buf, len);
        return r < 0 ? ROCKCAT_ERR_IO : r;
    }
    int set_feature(const uint8_t *buf, size_t len) override
    {
        return hid_send_feature_report(hid, buf, len) < 0 ? ROCKCAT_ERR_IO : ROCKCAT_OK;
    }
    int read(uint8_t *buf, size_t len, int timeout_ms) override
    {
        int r = hid_read_timeout(hid, buf, len, timeout_ms);
        return r < 0 ? ROCKCAT_ERR_IO : r;
    }
    int write(const uint8_t *buf, size_t len) override
    {
        return hid_write(hid, buf, len) < 0 ? ROCKCAT_ERR_IO : ROCKCAT_OK;
    }
};

} // namespace

int hid_backend_init()
{
    return hid_init() == 0 ? ROCKCAT_OK : ROCKCAT_ERR_INIT;
}

void hid_backend_exit()
{
    hid_exit();
}

std::vector<hid_node> hid_nodes(uint16_t vid)
{
    std::vector<hid_node> out;
    std::lock_guard<std::mutex> g(hid_lock);
    hid_device_info *all = hid_enumerate(vid, 0);
    for (hid_device_info *d = all; d; d = d->next) {
        // hidraw lists one entry per top level collection of the same node, we want the node once
        bool seen = std::any_of(out.begin(), out.end(), [&](const hid_node &n) { return n.path == d->path; });
        if (seen)
            continue;
        hid_node n;
        n.path = d->path;
        n.product = narrow(d->product_string);
        n.serial = narrow(d->serial_number);
        n.vid = d->vendor_id;
        n.pid = d->product_id;
        n.release = d->release_number;
        n.interface_number = d->interface_number;
        out.push_back(n);
    }
    hid_free_enumeration(all);
    return out;
}

// the report descriptor out of sysfs (/sys/class/hidraw/hidrawN/device/report_descriptor): no need to open the device for
// it, which takes up to 50 ms on some mice and wants permission to the node. empty when sysfs doesnt have it
static std::vector<unsigned char> sysfs_descriptor(const std::string &path)
{
    std::vector<unsigned char> desc;
    const size_t slash = path.rfind('/');
    const std::string file = "/sys/class/hidraw/" + (slash == std::string::npos ? path : path.substr(slash + 1)) + "/device/report_descriptor";
    if (FILE *f = std::fopen(file.c_str(), "rb")) {
        desc.resize(HID_API_MAX_REPORT_DESCRIPTOR_SIZE);
        desc.resize(std::fread(desc.data(), 1, desc.size(), f));
        std::fclose(f);
    }
    return desc;
}

// every report id the descriptor declares, and the ones of them a Feature item uses
static void report_ids(const std::string &path, std::vector<uint8_t> *all, std::vector<uint8_t> *feature)
{
    std::vector<unsigned char> desc = sysfs_descriptor(path);
    if (desc.empty()) {
        hid_device *h = open_path(path);
        if (!h)
            return;
        desc.resize(HID_API_MAX_REPORT_DESCRIPTOR_SIZE);
        int got = hid_get_report_descriptor(h, desc.data(), desc.size());
        hid_close(h);
        desc.resize(got > 0 ? static_cast<size_t>(got) : 0);
    }
    auto add = [](std::vector<uint8_t> *to, uint8_t id) {
        if (to && std::find(to->begin(), to->end(), id) == to->end())
            to->push_back(id);
    };
    const int len = static_cast<int>(desc.size());
    int current = -1; // the report id the items below belong to
    for (int i = 0; i < len;) {
        unsigned char prefix = desc[i];
        if (prefix == 0xfe) { // long item
            if (i + 1 >= len)
                break;
            i += 3 + desc[i + 1];
            continue;
        }
        int size = prefix & 0x03;
        if (size == 3)
            size = 4;
        // global item "Report ID" is 0x85 <id>, main item "Feature" is 0xb0 to 0xb3
        if ((prefix & 0xfc) == 0x84 && size == 1 && i + 1 < len) {
            current = desc[i + 1];
            add(all, desc[i + 1]);
        } else if ((prefix & 0xfc) == 0xb0 && current >= 0) {
            add(feature, static_cast<uint8_t>(current));
        }
        i += 1 + size;
    }
}

std::vector<uint8_t> hid_report_ids(const std::string &path)
{
    std::vector<uint8_t> ids;
    report_ids(path, &ids, nullptr);
    return ids;
}

std::vector<uint8_t> hid_feature_report_ids(const std::string &path)
{
    std::vector<uint8_t> ids;
    report_ids(path, nullptr, &ids);
    return ids;
}

// /sys/class/hidraw/hidrawN/device is the hid device, two levels up is the usb device (".../2-8.3.2")
std::string hid_usb_device(const std::string &path)
{
    const size_t slash = path.rfind('/');
    const std::string link = "/sys/class/hidraw/" + (slash == std::string::npos ? path : path.substr(slash + 1)) + "/device";
    char *real = realpath(link.c_str(), nullptr);
    if (!real)
        return "";
    std::string dev(real);
    std::free(real);
    for (int up = 0; up < 2; ++up) {
        const size_t at = dev.rfind('/');
        if (at == std::string::npos)
            return "";
        dev.resize(at);
    }
    return dev;
}

std::unique_ptr<transport> transport_open_hid(const std::string &path)
{
    hid_device *h = open_path(path);
    if (!h)
        return nullptr;
    return std::unique_ptr<transport>(new hid_transport(h));
}

// /sys/class/hidraw/hidrawN/device points at the hid device, whose parent is the usb interface (".../2-4.3:1.1"), whose
// parent is the usb device. a sibling is a hidraw node under the same usb device on the interface ":1.<n>"
std::string hid_sibling(const std::string &path, int interface_number)
{
    auto usb_interface_of = [](const std::string &node) -> std::string {
        const size_t slash = node.rfind('/');
        const std::string link = "/sys/class/hidraw/" + (slash == std::string::npos ? node : node.substr(slash + 1)) + "/device";
        char *real = realpath(link.c_str(), nullptr);
        if (!real)
            return "";
        std::string hid(real);
        std::free(real);
        const size_t up = hid.rfind('/');
        return up == std::string::npos ? "" : hid.substr(0, up);
    };
    const std::string mine = usb_interface_of(path);
    const size_t colon = mine.rfind(':'), up = mine.rfind('/');
    if (mine.empty() || colon == std::string::npos || up == std::string::npos || colon < up)
        return "";
    const std::string usb_device = mine.substr(0, up);
    // ":1.1" -> ":1.3": the configuration stays, the interface number changes
    const size_t dot = mine.rfind('.');
    if (dot == std::string::npos || dot < colon)
        return "";
    const std::string wanted = mine.substr(0, dot + 1) + std::to_string(interface_number);
    DIR *dir = opendir("/sys/class/hidraw");
    if (!dir)
        return "";
    std::string found;
    while (dirent *e = readdir(dir)) {
        const std::string name = e->d_name;
        if (name.compare(0, 6, "hidraw") != 0)
            continue;
        const std::string iface = usb_interface_of(name);
        if (iface == wanted && iface.compare(0, usb_device.size(), usb_device) == 0) {
            found = "/dev/" + name;
            break;
        }
    }
    closedir(dir);
    return found;
}
