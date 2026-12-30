// the Valo (1e7d:3201), the 2009 one with the LCD. docs/protocol/valo.md has what it speaks, tried on a real one with firmware 1.93
// no feature reports at all, it wants control requests with made up report types. hidraw cant send those, so they go through usbfs
// the library gets to see made up reports in place of them (same trick as the first Kone), so recordings and the pretend keyboard work like for everybody else
// works: brightness, contrast, when the keys go dark, dead keys, the Esc switch, the profiles and the macro keys
// the macros live on the pc and the pc types them (host_keys.cpp): storing one on the keyboard wants a wIndex that names an interface this thing doesnt have,
// and the kernel wont let that through. same story with the text on the LCD, thats what the little kernel driver in driver/valo-lcd is for

#include "../host_keys.h"
#include "../internal.h"
#include "../keyboards.h"
#include "../lcd.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <dirent.h>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <linux/usbdevice_fs.h>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/utsname.h>
#include <thread>
#include <unistd.h>

#include "valo_keys.inc"

namespace {

constexpr int PROFILES = 5, LAYERS = 4, KEYS = 41, LEVEL_MAX = 5;

// the made up reports, the id and then the data. everything that can be read comes in one go: getting at it costs the media keys a tenth of a second
constexpr uint8_t R_STATE = 0x10, R_SETTINGS = 0x11, R_ACTIVE = 0x12, R_CONTRAST = 0x13, R_ESC = 0x14, R_WHERE = 0x15;
constexpr size_t FW_SIZE = 2, SETTINGS_SIZE = 16, ACTIVE_SIZE = 13, WHERE_SIZE = 24, FLAGS = PROFILES * LAYERS;
enum : size_t { AT_FW = 1, AT_SETTINGS = AT_FW + FW_SIZE, AT_ACTIVE = AT_SETTINGS + SETTINGS_SIZE, AT_CONTRAST = AT_ACTIVE + ACTIVE_SIZE, AT_ESC, AT_WHERE, STATE_SIZE = AT_WHERE + FLAGS };
// inside the settings
enum : size_t { S_LOGO = 2, S_LCD = 3, S_KEYS = 4, S_DIM = 5, S_OFF = 6, S_ENABLED = 11, S_SUM = 14 };
// inside the profiles: which one is active, then number and layer of each
enum : size_t { A_ACTIVE = 2, A_LAYERS = 4 };
constexpr uint8_t KEYS_MASK = 0x1f;

// what may go out, and nothing else ever does. 1e5b (firmware) and 065b (the factory tests, one of them wipes the flash) are missing on purpose
struct command {
    uint8_t report;
    uint16_t value;
    size_t size;
};
constexpr command WRITES[] = {{R_SETTINGS, 0x005b, SETTINGS_SIZE}, {R_ACTIVE, 0x045b, ACTIVE_SIZE}, {R_CONTRAST, 0x015b, 1}, {R_ESC, 0x055b, 1}, {R_WHERE, 0x095b, WHERE_SIZE}};

using clock_type = std::chrono::steady_clock;

struct valo_door final : transport {
    std::unique_ptr<transport> hid;
    std::string node; // /dev/bus/usb/...
    // opening the thing asks for ten different numbers in a row, thats one trip and not ten
    uint8_t kept[STATE_SIZE] = {};
    clock_type::time_point kept_at{};
    bool have = false;

    // interface 0 are the media keys, 1 is where the typing happens. so 0 gets borrowed from the kernel for as long as it takes and typing never notices
    struct loan {
        int fd = -1, error = ROCKCAT_OK;
        explicit loan(const std::string &path)
        {
            fd = ::open(path.c_str(), O_RDWR | O_CLOEXEC);
            if (fd < 0) {
                error = errno == EACCES || errno == EPERM ? ROCKCAT_ERR_ACCESS : ROCKCAT_ERR_IO;
                return;
            }
            // the LCD doesnt come through here but its a request too, and one of those in the middle of a save is what must not happen
            for (int i = 0; flock(fd, LOCK_EX | LOCK_NB) < 0; ++i) {
                if (i == 2000) {
                    ::close(fd);
                    fd = -1;
                    error = ROCKCAT_ERR_BUSY;
                    return;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
            usbdevfs_disconnect_claim want{};
            want.interface = 0;
            want.flags = USBDEVFS_DISCONNECT_CLAIM_IF_DRIVER;
            std::snprintf(want.driver, sizeof want.driver, "usbhid");
            // somebody else (the gui while the cli runs) may have it right now, and keep it for as long as a write takes
            for (int i = 0; ioctl(fd, USBDEVFS_DISCONNECT_CLAIM, &want) < 0; ++i) {
                if (errno != EBUSY || i == 200) {
                    ::close(fd);
                    fd = -1;
                    error = ROCKCAT_ERR_IO;
                    return;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
            }
        }
        ~loan()
        {
            if (fd < 0)
                return;
            unsigned interface = 0;
            ioctl(fd, USBDEVFS_RELEASEINTERFACE, &interface);
            // and the kernel gets it back, otherwise no volume keys until its plugged in again
            usbdevfs_ioctl back{};
            back.ifno = 0;
            back.ioctl_code = USBDEVFS_CONNECT;
            ioctl(fd, USBDEVFS_IOCTL, &back);
            ::close(fd);
        }
        loan(const loan &) = delete;
        loan &operator=(const loan &) = delete;

        bool request(uint8_t type, uint8_t what, uint16_t value, uint8_t *data, size_t size)
        {
            usbdevfs_ctrltransfer t{};
            t.bRequestType = type;
            t.bRequest = what;
            t.wValue = value;
            t.wIndex = 0;
            t.wLength = static_cast<uint16_t>(size);
            t.timeout = 2000;
            t.data = data;
            return ioctl(fd, USBDEVFS_CONTROL, &t) == static_cast<int>(size);
        }
        bool get(uint16_t value, uint8_t *data, size_t size) { return request(0xa1, 0x01, value, data, size); }
        // 1 = done, 2 = wrong checksum, 3 = still at it. 0 = it didnt answer, or never got done
        uint8_t settle()
        {
            const auto until = clock_type::now() + std::chrono::seconds(6);
            uint8_t status = 0;
            while (get(0x025b, &status, 1)) {
                if (status != 3)
                    return status;
                if (clock_type::now() > until)
                    break;
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
            return 0;
        }
        int send(uint16_t value, const uint8_t *data, size_t size, std::chrono::milliseconds wait)
        {
            uint8_t out[WHERE_SIZE];
            std::memcpy(out, data, size);
            if (settle() == 0 || !request(0x21, 0x09, value, out, size))
                return ROCKCAT_ERR_IO;
            std::this_thread::sleep_for(wait);
            const uint8_t status = settle();
            if (status == 1)
                return ROCKCAT_OK;
            return status == 0 ? ROCKCAT_ERR_IO : ROCKCAT_ERR_PROTOCOL;
        }
        // DONT ask it anything while it saves. it wipes a page of its flash (1 s) and writes it again from memory, and any request in the middle of that cuts
        // the writing off: 13 of 14 saves were broken with asking for the status, 0 of 14 without. and with a broken page it wakes up with factory settings
        int save(uint16_t value, const uint8_t *data, size_t size) { return send(value, data, size, std::chrono::milliseconds(1600)); }

        // everything that can be read. false = didnt answer. one load gets the whole page, so *whole says if all of it is there
        bool load(uint8_t *s, bool *whole)
        {
            const uint8_t zero = 0;
            uint8_t stamp[20], where[WHERE_SIZE];
            // it says its done before it even started, and what it hands out until then is whatever was in that memory before, the LCD text for one.
            // after 10 ms 5 of 27 were right, after 100 all 67
            if (send(0xaa5b, &zero, 1, std::chrono::milliseconds(150)) != ROCKCAT_OK)
                return false;
            s[0] = R_STATE;
            if (!get(0x005b, s + AT_SETTINGS, SETTINGS_SIZE) || !get(0x055b, s + AT_ACTIVE, ACTIVE_SIZE) || !get(0x0a5b, stamp, sizeof stamp) ||
                !get(0x0b5b, where, sizeof where) || !get(0x075b, s + AT_FW, FW_SIZE) || !get(0x015b, s + AT_CONTRAST, 1) || !get(0x065b, s + AT_ESC, 1))
                return false;
            *whole = s[AT_SETTINGS] == SETTINGS_SIZE && s[AT_ACTIVE + 1] == ACTIVE_SIZE && summed(stamp, sizeof stamp) && summed(where, sizeof where);
            std::memcpy(s + AT_WHERE, where + 2, FLAGS);
            return true;
        }
        static bool summed(const uint8_t *data, size_t size)
        {
            unsigned sum = 0;
            for (size_t i = 0; i < size - 2; ++i)
                sum += data[i];
            return data[0] == size && (data[size - 2] | data[size - 1] << 8) == static_cast<int>(sum & 0xffff);
        }
        // same, but it doesnt leave with half a page. the keyboard saves by itself too (1.5 s after its brightness or profile keys) and that can get cut off just
        // the same. its memory is still fine then and every save writes everything, so sending it the Esc switch it already has is enough.
        // but only if its the same half page every time: one that looks different on every look was read wrong, and thats no reason to write anything
        int load_whole(uint8_t *s)
        {
            bool whole = false, saved = false;
            uint8_t before[STATE_SIZE] = {};
            for (int i = 0, same = 0; i < 8; ++i) {
                if (!load(s, &whole))
                    return ROCKCAT_ERR_IO;
                if (whole)
                    return ROCKCAT_OK;
                same = i > 0 && std::memcmp(before, s, STATE_SIZE) == 0 ? same + 1 : 0;
                std::memcpy(before, s, STATE_SIZE);
                if (i == 0) // maybe it was only in the middle of something
                    std::this_thread::sleep_for(std::chrono::milliseconds(1600));
                else if (same >= 2 && !saved) {
                    if (s[AT_ESC] > 1 || save(0x055b, s + AT_ESC, 1) != ROCKCAT_OK)
                        return ROCKCAT_ERR_IO;
                    saved = true;
                }
            }
            return ROCKCAT_ERR_PROTOCOL;
        }
    };

    int reload(loan &usb)
    {
        uint8_t s[STATE_SIZE];
        const int r = usb.load_whole(s);
        have = r == ROCKCAT_OK;
        if (have) {
            std::memcpy(kept, s, sizeof kept);
            kept_at = clock_type::now();
        }
        return r;
    }

    int get_feature(uint8_t *buf, size_t len) override
    {
        if (buf[0] != R_STATE || len != STATE_SIZE)
            return ROCKCAT_ERR_ARGUMENT;
        if (!have || clock_type::now() - kept_at > std::chrono::milliseconds(700)) {
            loan usb(node);
            const int r = usb.fd < 0 ? usb.error : reload(usb);
            if (r != ROCKCAT_OK)
                return r;
        }
        std::memcpy(buf, kept, sizeof kept);
        return static_cast<int>(len);
    }

    int set_feature(const uint8_t *buf, size_t len) override
    {
        for (const command &c : WRITES) {
            if (c.report != buf[0])
                continue;
            if (len != c.size + 1)
                return ROCKCAT_ERR_ARGUMENT;
            have = false;
            loan usb(node);
            if (usb.fd < 0)
                return usb.error;
            const int r = usb.save(c.value, buf + 1, c.size);
            return r == ROCKCAT_OK ? reload(usb) : r;
        }
        return ROCKCAT_ERR_UNSUPPORTED;
    }

    int read(uint8_t *buf, size_t len, int timeout_ms) override { return hid->read(buf, len, timeout_ms); }
};

int number_in(const std::string &file)
{
    int v = -1;
    if (FILE *f = std::fopen(file.c_str(), "r")) {
        if (std::fscanf(f, "%d", &v) != 1)
            v = -1;
        std::fclose(f);
    }
    return v;
}

// the usb device behind a hidraw node, "" if its gone
std::string usb_node(const std::string &path)
{
    const std::string usb = hid_usb_device(path);
    const int bus = usb.empty() ? -1 : number_in(usb + "/busnum"), number = usb.empty() ? -1 : number_in(usb + "/devnum");
    if (bus < 0 || number < 0)
        return "";
    char node[64];
    std::snprintf(node, sizeof node, "/dev/bus/usb/%03d/%03d", bus, number);
    return node;
}

// the file of the kernel driver that belongs to a hidraw node, "" without the driver
std::string lcd_file(const std::string &path)
{
    const std::string dir = "/sys/class/hidraw/" + path.substr(path.rfind('/') + 1) + "/device/misc";
    std::string found;
    if (DIR *d = opendir(dir.c_str())) {
        while (const dirent *e = readdir(d))
            if (std::strncmp(e->d_name, "valo_lcd", 8) == 0)
                found = std::string("/dev/") + e->d_name;
        closedir(d);
    }
    return found;
}

int lcd_state(const std::string &path)
{
    const std::string file = lcd_file(path);
    if (!file.empty())
        return access(file.c_str(), W_OK) == 0 ? ROCKCAT_LCD_READY : ROCKCAT_LCD_NO_ACCESS;
    // loaded and it still doesnt have the keyboard, or its there and only has to be loaded
    if (access("/sys/module/rockcat_valo", F_OK) == 0)
        return ROCKCAT_LCD_NOT_LOADED;
    utsname kernel{};
    uname(&kernel);
    std::ifstream modules(std::string("/lib/modules/") + kernel.release + "/modules.dep");
    // (every line starts with the file of a module, what it needs comes after the colon)
    for (std::string line; std::getline(modules, line);)
        if (line.compare(0, line.find(':'), "rockcat_valo.ko") == 0 || line.substr(0, line.find(':')).find("/rockcat_valo.ko") != std::string::npos)
            return ROCKCAT_LCD_NOT_LOADED;
    return access("/var/lib/dkms/rockcat-valo", F_OK) == 0 ? ROCKCAT_LCD_NOT_BUILT : ROCKCAT_LCD_NO_DRIVER;
}

int lcd_send(const std::string &path, const lcd_rows &rows)
{
    const std::string file = lcd_file(path), node = usb_node(path);
    if (file.empty())
        return ROCKCAT_ERR_UNSUPPORTED;
    // per row its number and three times "which text" and the text. ff = not used, the keyboard would take turns by itself but it starts over every time
    // something is sent, so its only ever given one
    uint8_t text[104];
    std::memset(text, ' ', sizeof text);
    for (size_t r = 0; r < rows.size(); ++r) {
        uint8_t *at = text + r * 52;
        at[0] = static_cast<uint8_t>(r);
        at[1] = 0;
        at[18] = at[35] = 0xff;
        std::memcpy(at + 2, rows[r].data(), std::min<size_t>(rows[r].size(), ROCKCAT_LCD_WIDTH));
    }
    // nobody may be saving right now (see loan)
    const int usb = ::open(node.c_str(), O_RDONLY | O_CLOEXEC);
    if (usb >= 0 && flock(usb, LOCK_EX | LOCK_NB) < 0) {
        ::close(usb);
        return ROCKCAT_ERR_BUSY;
    }
    int r = ROCKCAT_OK;
    const int fd = ::open(file.c_str(), O_WRONLY | O_CLOEXEC);
    if (fd < 0)
        r = errno == EACCES || errno == EPERM ? ROCKCAT_ERR_ACCESS : ROCKCAT_ERR_IO;
    else if (::write(fd, text, sizeof text) != static_cast<ssize_t>(sizeof text))
        r = ROCKCAT_ERR_IO;
    if (fd >= 0)
        ::close(fd);
    if (usb >= 0)
        ::close(usb);
    return r;
}

// after a key that changes something it saves: starts 1.5 s later and takes 1.3. while a macro is recorded the LCD is its own
int lcd_quiet(const uint8_t *in, int n)
{
    if (n != 12)
        return 0;
    switch (in[9]) {
    case 0x05: return in[10] == 1 ? 300000 : 4000;
    case 0x01:
    case 0x02:
    case 0x07:
    case 0x08:
    case 0x09:
    case 0x0a:
    case 0x0b: return 4000;
    default:   return 0;
    }
}
const lcd_ops LCD = {lcd_send, lcd_state, lcd_quiet, {{"     ROCCAT     ", " SET THE RULES  "}}};

std::unique_ptr<transport> open_door(std::unique_ptr<transport> hid, const char *path)
{
    const std::string node = usb_node(path);
    if (node.empty())
        return nullptr;
    if (access(node.c_str(), R_OK | W_OK) != 0)
        std::fprintf(stderr, "rockcat: the Valo needs %s too and im not allowed to touch it. udev rules up to date? then plug it in again\n", node.c_str());
    auto *door = new valo_door;
    door->hid = std::move(hid);
    door->node = node;
    return std::unique_ptr<transport>(door);
}

int read_state(rockcat_device *dev, uint8_t *state)
{
    state[0] = R_STATE;
    const int r = get_raw(dev, state, STATE_SIZE);
    if (r != ROCKCAT_OK)
        return r;
    return state[AT_SETTINGS] == SETTINGS_SIZE && state[AT_ACTIVE + A_ACTIVE] < PROFILES ? ROCKCAT_OK : ROCKCAT_ERR_PROTOCOL;
}

int write_settings(rockcat_device *dev, const uint8_t *settings)
{
    uint8_t rep[1 + SETTINGS_SIZE] = {R_SETTINGS};
    std::memcpy(rep + 1, settings, SETTINGS_SIZE);
    // (the one that was read is no good: turning the brightness on the keyboard doesnt update it)
    unsigned sum = 0;
    for (size_t i = 0; i < S_SUM; ++i)
        sum += settings[i];
    rep[1 + S_SUM] = static_cast<uint8_t>(sum);
    rep[2 + S_SUM] = static_cast<uint8_t>(sum >> 8);
    return set_raw(dev, rep, sizeof rep, false);
}

int write_active(rockcat_device *dev, const uint8_t *active)
{
    uint8_t rep[1 + ACTIVE_SIZE] = {R_ACTIVE};
    std::memcpy(rep + 1, active, ACTIVE_SIZE);
    // reads as 00 0d, wants to be written as 0d 00. dont ask me
    rep[1] = ACTIVE_SIZE;
    rep[2] = 0;
    // a real one had a 70 as the layer of a profile nobody ever used. it would look up its macro keys way past the end of the list with that
    for (int i = 0; i < PROFILES; ++i)
        if (rep[1 + A_LAYERS + 2 * i] >= LAYERS)
            rep[1 + A_LAYERS + 2 * i] = 0;
    const int r = set_raw(dev, rep, sizeof rep, false);
    // the keyboard only tells when its own keys switch something. this is for whoever plays the macros (noted() further down), in this program or another one
    if (r == ROCKCAT_OK) {
        std::string note = std::to_string(rep[1 + A_ACTIVE]);
        for (int i = 0; i < PROFILES; ++i)
            note += " " + std::to_string(rep[1 + A_LAYERS + 2 * i]);
        config_set(dev->desc->pid, 0, "active", note);
    }
    return r;
}

int write_byte(rockcat_device *dev, uint8_t report, uint8_t value)
{
    const uint8_t rep[2] = {report, value};
    return set_raw(dev, rep, sizeof rep, false);
}

// per layer: 1 = the keyboard does the macro keys itself, 0 = it only says which one it was and the pc has to do the rest
int write_where(rockcat_device *dev, const uint8_t *flags)
{
    uint8_t rep[1 + WHERE_SIZE] = {R_WHERE, WHERE_SIZE};
    unsigned sum = WHERE_SIZE;
    for (size_t i = 0; i < FLAGS; ++i)
        sum += rep[3 + i] = flags[i];
    rep[WHERE_SIZE - 1] = static_cast<uint8_t>(sum);
    rep[WHERE_SIZE] = static_cast<uint8_t>(sum >> 8);
    return set_raw(dev, rep, sizeof rep, false);
}

// out of the box, the same on every layer: shift + the number row on the upper keys, ctrl + the number row on the lower ones, media and programs on the six
// with the shapes, nothing on the left. out of the firmware (0x8532)
rockcat_assignment factory(int key)
{
    constexpr uint8_t ROW[] = {0x35, 0x1e, 0x1f, 0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x2d, 0x2e};
    constexpr uint8_t UPPER[] = {0xc1, 0xc2, ROCKCAT_KF_PLAY_PAUSE, ROCKCAT_KF_STOP, ROCKCAT_KF_MUTE};
    constexpr uint8_t LOWER[] = {ROCKCAT_KF_APP_EMAIL, 0xc5, ROCKCAT_KF_OPEN_PLAYER, ROCKCAT_KF_NEXT_TRACK, ROCKCAT_KF_PREV_TRACK};
    if (key >= 36)
        return {ROCKCAT_KF_DISABLED, 0, 0};
    const int at = key % 18;
    if (at < 13)
        return {ROCKCAT_KF_SHORTCUT, static_cast<uint8_t>(key < 18 ? 2 : 1), ROW[at]};
    return {(key < 18 ? UPPER : LOWER)[at - 13], 0, 0};
}

bool same(const rockcat_assignment &a, const rockcat_assignment &b)
{
    return a.type == b.type && a.param1 == b.param1 && a.param2 == b.param2;
}

constexpr size_t OLD_PAYLOAD = 1 + SETTINGS_SIZE + 2; // backups from before the macro keys

// the settings count for the whole keyboard and not for a profile (device_get and device_set further down). they are in here for backups: whoever restores
// a profile wants the keyboard back the way it was. only whats different gets written, so restoring all five doesnt write everything five times
struct valo_profile final : rockcat_profile {
    uint8_t layer = 0, settings[SETTINGS_SIZE] = {}, contrast = 0, esc = 0;
    rockcat_assignment keys[LAYERS][KEYS];
    std::map<int, rockcat_macro> macros; // by layer * KEYS + key
    bool keys_known = true;              // false after an old backup: whats there stays

    valo_profile(const device_desc *d, int i) : rockcat_profile(d, i) { reset_inputs(); }
    rockcat_profile *clone() const override { return new valo_profile(*this); }

    size_t layer_at() const { return AT_ACTIVE + A_LAYERS + 2 * static_cast<size_t>(index); }

    int read(rockcat_device *dev) override
    {
        uint8_t s[STATE_SIZE];
        const int r = read_state(dev, s);
        if (r != ROCKCAT_OK)
            return r;
        layer = s[layer_at()];
        std::memcpy(settings, s + AT_SETTINGS, SETTINGS_SIZE);
        contrast = s[AT_CONTRAST];
        esc = s[AT_ESC];
        load_keys();
        return ROCKCAT_OK;
    }

    // the keys as text for the config: "layer.key type p1 p2" and for a macro "loop mode name set steps", names in hex. only what isnt factory
    std::string keys_text() const
    {
        std::string out;
        char t[64];
        auto hex = [&](const char *name) {
            out += ' ';
            for (; *name; ++name) {
                std::snprintf(t, sizeof t, "%02x", static_cast<unsigned char>(*name));
                out += t;
            }
            out += '.'; // so an empty one is still a word
        };
        for (int l = 0; l < LAYERS; ++l)
            for (int k = 0; k < KEYS; ++k) {
                const rockcat_assignment &a = keys[l][k];
                if (same(a, factory(k)))
                    continue;
                std::snprintf(t, sizeof t, "%s%d.%d %d %d %d", out.empty() ? "" : ";", l, k, a.type, a.param1, a.param2);
                out += t;
                const auto m = macros.find(l * KEYS + k);
                if (a.type != ROCKCAT_KF_MACRO || m == macros.end())
                    continue;
                std::snprintf(t, sizeof t, " %d %d", m->second.loop, m->second.mode);
                out += t;
                hex(m->second.name);
                hex(m->second.set_name);
                for (int i = 0; i < m->second.count; ++i) {
                    const rockcat_keystroke &step = m->second.keys[i];
                    std::snprintf(t, sizeof t, " %02x%c%d", step.key, step.action == ROCKCAT_KEY_PRESS ? '+' : '-', step.delay_ms);
                    out += t;
                }
            }
        return out;
    }

    // false = thats no such text, nothing changed then
    bool keys_from(const std::string &text)
    {
        valo_profile got(desc, index);
        std::istringstream all(text);
        std::string one;
        while (std::getline(all, one, ';')) {
            std::istringstream in(one);
            int l = -1, k = -1, type = -1, p1 = 0, p2 = 0, loop = 0, mode = 0;
            char dot = 0;
            if (!(in >> l >> dot >> k >> type >> p1 >> p2) || dot != '.' || !known(l, k) || (type | p1 | p2) < 0 || (type | p1 | p2) > 255)
                return false;
            got.keys[l][k] = {static_cast<uint8_t>(type), static_cast<uint8_t>(p1), static_cast<uint8_t>(p2)};
            if ((in >> std::ws).eof())
                continue;
            if (!(in >> loop >> mode))
                return false;
            rockcat_macro m{};
            m.loop = static_cast<uint8_t>(loop);
            m.mode = static_cast<uint8_t>(mode);
            std::string name, set, step;
            if (loop < 0 || loop > 255 || mode < 0 || mode > ROCKCAT_MACRO_INFINITE || !(in >> name >> set) || !unhex(name, m.name, sizeof m.name) || !unhex(set, m.set_name, sizeof m.set_name))
                return false;
            while (in >> step) {
                unsigned key = 0, delay = 0;
                char how = 0;
                if (m.count >= ROCKCAT_MACRO_KEYSTROKES || std::sscanf(step.c_str(), "%2x%c%u", &key, &how, &delay) != 3 || (how != '+' && how != '-') || delay > 65535)
                    return false;
                m.keys[m.count++] = {static_cast<uint8_t>(key), static_cast<uint8_t>(how == '+' ? ROCKCAT_KEY_PRESS : ROCKCAT_KEY_RELEASE), static_cast<uint16_t>(delay)};
            }
            got.macros[l * KEYS + k] = m;
        }
        std::copy(&got.keys[0][0], &got.keys[0][0] + LAYERS * KEYS, &keys[0][0]);
        macros.swap(got.macros);
        return true;
    }

    static bool unhex(const std::string &in, char *out, size_t size)
    {
        size_t n = 0;
        for (size_t i = 0; i + 1 < in.size() && n + 1 < size; i += 2) {
            unsigned c = 0;
            if (std::sscanf(in.c_str() + i, "%2x", &c) != 1)
                return false;
            out[n++] = static_cast<char>(c);
        }
        out[n] = 0;
        return !in.empty() && in.back() == '.';
    }

    void load_keys()
    {
        reset_inputs();
        if (!keys_from(config_get(desc->pid, static_cast<uint8_t>(index), "keys")))
            std::fprintf(stderr, "rockcat: cant read the macro keys of profile %d in %s, using the factory ones\n", index + 1, rockcat_config_dir());
    }

    // a layer with something of its own on it belongs to the pc. the last profile is the one the keyboard does by itself out of the box
    bool on_pc(int l) const
    {
        for (int k = 0; k < KEYS; ++k)
            if (!same(keys[l][k], factory(k)))
                return true;
        return false;
    }

    static bool known(int l, int k) { return l >= 0 && l < LAYERS && k >= 0 && k < KEYS; }

    int get_input(int l, int k, rockcat_assignment *a) const override
    {
        if (!a || !known(l, k))
            return ROCKCAT_ERR_ARGUMENT;
        *a = keys[l][k];
        return ROCKCAT_OK;
    }

    int set_input(int l, int k, const rockcat_assignment *a) override
    {
        if (!a || !known(l, k) || !settable(a->type))
            return ROCKCAT_ERR_ARGUMENT;
        keys[l][k] = *a;
        keys_known = true;
        return ROCKCAT_OK;
    }

    int factory_input(int l, int k, rockcat_assignment *a) const override
    {
        if (!a || !known(l, k))
            return ROCKCAT_ERR_ARGUMENT;
        *a = factory(k);
        return ROCKCAT_OK;
    }

    int reset_inputs() override
    {
        for (auto &l : keys)
            for (int k = 0; k < KEYS; ++k)
                l[k] = factory(k);
        macros.clear();
        keys_known = true;
        return ROCKCAT_OK;
    }

    int get_macro(rockcat_device *, int l, int k, rockcat_macro *m) const override
    {
        if (!m || !known(l, k))
            return ROCKCAT_ERR_ARGUMENT;
        const auto it = macros.find(l * KEYS + k);
        *m = it == macros.end() ? rockcat_macro{} : it->second;
        m->profile = static_cast<uint8_t>(index);
        m->button = static_cast<uint8_t>(k);
        return ROCKCAT_OK;
    }

    int set_macro(int l, int k, const rockcat_macro *m) override
    {
        if (!m || !known(l, k) || m->count > ROCKCAT_MACRO_KEYSTROKES || m->mode > ROCKCAT_MACRO_INFINITE)
            return ROCKCAT_ERR_ARGUMENT;
        macros[l * KEYS + k] = *m;
        return ROCKCAT_OK;
    }

    // what the pc can do for a key. the rest of the Ryos list (Easy-Shift, timers, its lights) means nothing here
    static bool settable(uint8_t t)
    {
        return !RYOS_FAMILY.type_is_function(t) || t == ROCKCAT_KF_DISABLED || (t >= ROCKCAT_KF_PROFILE_UP && t <= ROCKCAT_KF_SHORTCUT) || t == ROCKCAT_KF_MACRO ||
               (t >= ROCKCAT_KF_APP_EMAIL && t <= ROCKCAT_KF_MUTE);
    }

    int write(rockcat_device *dev) override
    {
        uint8_t s[STATE_SIZE];
        int r = read_state(dev, s);
        if (r == ROCKCAT_OK && std::memcmp(settings, s + AT_SETTINGS, S_SUM) != 0)
            r = write_settings(dev, settings);
        if (r == ROCKCAT_OK && contrast != s[AT_CONTRAST])
            r = write_byte(dev, R_CONTRAST, contrast);
        if (r == ROCKCAT_OK && esc != s[AT_ESC])
            r = write_byte(dev, R_ESC, esc);
        // a real one had a 70 as the layer of a profile nobody ever used. nothing worth putting back
        if (r == ROCKCAT_OK && layer < LAYERS && layer != s[layer_at()]) {
            s[layer_at()] = layer;
            r = write_active(dev, s + AT_ACTIVE);
        }
        if (r != ROCKCAT_OK || !keys_known)
            return r;
        const std::string text = keys_text();
        const uint8_t me = static_cast<uint8_t>(index);
        if (text != config_get(desc->pid, me, "keys") && !config_set(desc->pid, me, "keys", text))
            return ROCKCAT_ERR_IO;
        uint8_t flags[FLAGS];
        std::memcpy(flags, s + AT_WHERE, FLAGS);
        for (int l = 0; l < LAYERS; ++l) {
            uint8_t &f = flags[index * LAYERS + l];
            f = on_pc(l) ? 0 : index == PROFILES - 1 ? 1 : f;
        }
        return std::memcmp(flags, s + AT_WHERE, FLAGS) != 0 ? write_where(dev, flags) : r;
    }

    int set_index(int i) override
    {
        if (i < 0 || i >= PROFILES)
            return ROCKCAT_ERR_ARGUMENT;
        index = i;
        return ROCKCAT_OK;
    }

    void export_payload(std::vector<uint8_t> &out) const override
    {
        out.push_back(layer);
        out.insert(out.end(), settings, settings + SETTINGS_SIZE);
        out.push_back(contrast);
        out.push_back(esc);
        const std::string text = keys_text();
        out.insert(out.end(), text.begin(), text.end());
    }

    int import_payload(const uint8_t *buf, size_t len) override
    {
        const uint8_t *s = buf + 1;
        if (len < OLD_PAYLOAD || s[0] != SETTINGS_SIZE || s[1] != 0 || s[S_LOGO] > LEVEL_MAX || s[S_LCD] > LEVEL_MAX || s[S_KEYS] > LEVEL_MAX ||
            buf[OLD_PAYLOAD - 2] > LEVEL_MAX || buf[OLD_PAYLOAD - 1] > 1)
            return ROCKCAT_ERR_ARGUMENT;
        if (len > OLD_PAYLOAD && !keys_from(std::string(buf + OLD_PAYLOAD, buf + len)))
            return ROCKCAT_ERR_ARGUMENT;
        layer = buf[0];
        std::memcpy(settings, s, SETTINGS_SIZE);
        contrast = buf[OLD_PAYLOAD - 2];
        esc = buf[OLD_PAYLOAD - 1];
        keys_known = len > OLD_PAYLOAD;
        return ROCKCAT_OK;
    }

    int get_int(rockcat_setting, int *) const override { return ROCKCAT_ERR_UNSUPPORTED; }
    int set_int(rockcat_setting, int) override { return ROCKCAT_ERR_UNSUPPORTED; }
};

rockcat_profile *new_profile(const device_desc *desc, int index) { return new valo_profile(desc, index); }

// where a setting of the whole keyboard sits in the state, and how far it goes
struct place {
    size_t at;
    int min, max;
};
bool find_place(rockcat_device_setting which, place *p)
{
    switch (which) {
    case ROCKCAT_DEVICE_KEY_LIGHT:    *p = {AT_SETTINGS + S_KEYS, 0, LEVEL_MAX}; return true;
    case ROCKCAT_DEVICE_LOGO_LIGHT:   *p = {AT_SETTINGS + S_LOGO, 0, LEVEL_MAX}; return true;
    case ROCKCAT_DEVICE_LCD_LIGHT:    *p = {AT_SETTINGS + S_LCD, 0, LEVEL_MAX}; return true;
    case ROCKCAT_DEVICE_LCD_CONTRAST: *p = {AT_CONTRAST, 0, LEVEL_MAX}; return true;
    // (nobody knows what a 0 does to it)
    case ROCKCAT_DEVICE_DIM_AFTER:    *p = {AT_SETTINGS + S_DIM, 1, 255}; return true;
    case ROCKCAT_DEVICE_OFF_AFTER:    *p = {AT_SETTINGS + S_OFF, 1, 255}; return true;
    case ROCKCAT_DEVICE_LOCKED_KEYS:  *p = {AT_SETTINGS + S_ENABLED, 0, KEYS_MASK}; return true;
    case ROCKCAT_DEVICE_ESC_SWAP:     *p = {AT_ESC, 0, 1}; return true;
    default:                          return false;
    }
}

int device_get(rockcat_device *dev, rockcat_device_setting which, int *value)
{
    place p;
    if (!find_place(which, &p))
        return ROCKCAT_ERR_UNSUPPORTED;
    uint8_t s[STATE_SIZE];
    const int r = read_state(dev, s);
    if (r == ROCKCAT_OK)
        *value = which == ROCKCAT_DEVICE_LOCKED_KEYS ? ~s[p.at] & KEYS_MASK : s[p.at];
    return r;
}

int device_set(rockcat_device *dev, rockcat_device_setting which, int value)
{
    place p;
    if (!find_place(which, &p))
        return ROCKCAT_ERR_UNSUPPORTED;
    if (value < p.min || value > p.max)
        return ROCKCAT_ERR_ARGUMENT;
    uint8_t s[STATE_SIZE];
    const int r = read_state(dev, s);
    if (r != ROCKCAT_OK)
        return r;
    // the keyboard counts the keys that work, everybody else the ones that dont
    const uint8_t byte = static_cast<uint8_t>(which == ROCKCAT_DEVICE_LOCKED_KEYS ? (s[p.at] & ~KEYS_MASK) | (~value & KEYS_MASK) : value);
    if (s[p.at] == byte)
        return ROCKCAT_OK;
    if (which == ROCKCAT_DEVICE_LCD_CONTRAST)
        return write_byte(dev, R_CONTRAST, byte);
    if (which == ROCKCAT_DEVICE_ESC_SWAP)
        return write_byte(dev, R_ESC, byte);
    s[p.at] = byte;
    return write_settings(dev, s + AT_SETTINGS);
}

// c1 00 = 193, that goes as 1.93 with all the others
int firmware(rockcat_device *dev, char *buf, size_t len)
{
    uint8_t s[STATE_SIZE];
    const int r = read_state(dev, s);
    if (r == ROCKCAT_OK) {
        const int v = s[AT_FW] | s[AT_FW + 1] << 8;
        std::snprintf(buf, len, "%d.%02d", v / 100, v % 100);
    }
    return r;
}

int get_active(rockcat_device *dev, uint8_t *profile, uint8_t *count)
{
    uint8_t s[STATE_SIZE];
    const int r = read_state(dev, s);
    if (r != ROCKCAT_OK)
        return r;
    if (profile)
        *profile = s[AT_ACTIVE + A_ACTIVE];
    if (count)
        *count = PROFILES;
    return ROCKCAT_OK;
}

int set_active(rockcat_device *dev, uint8_t profile)
{
    if (profile >= PROFILES)
        return ROCKCAT_ERR_ARGUMENT;
    uint8_t s[STATE_SIZE];
    const int r = read_state(dev, s);
    if (r != ROCKCAT_OK || s[AT_ACTIVE + A_ACTIVE] == profile)
        return r;
    s[AT_ACTIVE + A_ACTIVE] = profile;
    return write_active(dev, s + AT_ACTIVE);
}

// the lights cant be drawn on, they have one brightness and thats it
int direct_begin(rockcat_device *) { return ROCKCAT_ERR_UNSUPPORTED; }
int direct_frame(rockcat_device *, const rockcat_color *, int) { return ROCKCAT_ERR_UNSUPPORTED; }
int direct_end(rockcat_device *) { return ROCKCAT_ERR_UNSUPPORTED; }
int direct_switch(rockcat_device *, bool) { return ROCKCAT_ERR_UNSUPPORTED; }
int direct_active(rockcat_device *) { return 0; }
const char *no_label(int) { return "?"; }
const char *input_label(int i) { return i >= 0 && i < KEYS ? VALO_LABELS[i] : "?"; }
const char *layer_label(int i)
{
    static const char *const NAMES[LAYERS] = {"Layer 1", "Layer 2", "Layer 3", "Layer 4"};
    return i >= 0 && i < LAYERS ? NAMES[i] : "?";
}
// the names are the ones of the Ryos, without what this one cant do
const char *type_label(uint8_t t) { return valo_profile::settable(t) ? RYOS_FAMILY.type_label(t) : "?"; }
bool type_is_function(uint8_t t) { return RYOS_FAMILY.type_is_function(t); }

// a key report with four more bytes behind it that the descriptor swears are constant. [.. type a b]
bool decode_event(const uint8_t *in, int n, rockcat_event *ev)
{
    if (n != 12)
        return false;
    switch (in[9]) {
    case 0x01: // profile
    case 0x02: // layer
    case 0x0a: // brightness
        *ev = rockcat_event{ROCKCAT_EVENT_CHANGED, 0, 0};
        return true;
    case 0x03: // a macro key, from 1. it never says when its let go
        *ev = rockcat_event{ROCKCAT_EVENT_HOST_ACTION, in[10], 1};
        return true;
    default:
        return false;
    }
}

// the same report for the one who plays the macros. everything counts from 1 in there
bool host_decode(const uint8_t *in, int n, host_key_event *ev)
{
    if (n != 12)
        return false;
    const int v = in[10] - 1;
    switch (in[9]) {
    case 0x01: *ev = {host_key_event::PROFILE, v}; return v >= 0 && v < PROFILES;
    case 0x02: *ev = {host_key_event::LAYER, v}; return v >= 0 && v < LAYERS;
    case 0x03: *ev = {host_key_event::KEY, v}; return v >= 0 && v < KEYS;
    // the stop key, down (1) and up (0)
    case 0x0d: *ev = {host_key_event::STOP, 0}; return in[10] == 1;
    default:   return false;
    }
}

int host_where(rockcat_device *dev, int *profile, std::vector<int> *layers)
{
    uint8_t s[STATE_SIZE];
    const int r = read_state(dev, s);
    if (r != ROCKCAT_OK)
        return r;
    *profile = s[AT_ACTIVE + A_ACTIVE];
    layers->clear();
    for (int i = 0; i < PROFILES; ++i)
        layers->push_back(s[AT_ACTIVE + A_LAYERS + 2 * i] < LAYERS ? s[AT_ACTIVE + A_LAYERS + 2 * i] : 0);
    return ROCKCAT_OK;
}

bool host_noted(const device_desc *desc, std::string *last, int *profile, std::vector<int> *layers)
{
    const std::string note = config_get(desc->pid, 0, "active");
    // (an old one says nothing: the keyboard may have been switched with its own keys since)
    if (note.empty() || note == *last)
        return false;
    *last = note;
    std::istringstream in(note);
    int p = -1, l[PROFILES];
    in >> p;
    for (int &v : l)
        if (!(in >> v) || v < 0 || v >= LAYERS)
            return false;
    if (p < 0 || p >= PROFILES)
        return false;
    *profile = p;
    layers->assign(l, l + PROFILES);
    return true;
}

rockcat_profile *host_load(const device_desc *desc, int index)
{
    auto *p = new valo_profile(desc, index);
    p->load_keys();
    return p;
}
const host_key_ops HOST_KEYS = {host_decode, host_where, host_noted, host_load};

family_ops valo_ops()
{
    family_ops f = {firmware,      get_active,    set_active,   new_profile, direct_begin, direct_frame, direct_end,
                    direct_switch, direct_active, decode_event, input_label, no_label,     layer_label};
    f.type_label = type_label;
    f.type_is_function = type_is_function;
    f.type_settable = valo_profile::settable;
    f.host_keys = &HOST_KEYS;
    f.lcd = &LCD;
    f.device_get = device_get;
    f.device_set = device_set;
    return f;
}
const family_ops VALO_FAMILY = valo_ops();

const keyboard_layout VALO_KEYBOARD = {VALO_REGIONS, static_cast<int>(sizeof VALO_REGIONS / sizeof VALO_REGIONS[0]), 1400, 573};

device_desc valo_desc()
{
    device_desc d = {0x3201, "ROCCAT Valo", &VALO_FAMILY, nullptr, 0,
                     {ROCKCAT_KIND_KEYBOARD, "valo", ROCKCAT_TESTED_HARDWARE, "1.93", ROCKCAT_HAS_MACROS | ROCKCAT_HAS_HOST_KEYS | ROCKCAT_HAS_LCD, PROFILES, KEYS, LAYERS, 0, 0, 0, 0, 0, {0}, 0, 0, 0, 0, -1}};
    d.interface_number = 1; // where the keys and the events come from
    d.no_key_events = true;
    d.door = open_door;
    d.keyboard = &VALO_KEYBOARD;
    return d;
}
const device_desc DEVICES[] = {valo_desc()};
const device_registration reg(DEVICES, 1);

// a pretend one, with what the real one answered. as picky about the checksum too
struct valo_sim final : transport {
    struct state {
        uint8_t s[STATE_SIZE] = {R_STATE, 0xc1, 0x00,
                                 0x10, 0x00, 5, 5, 5, 0x32, 0x32, 0xc8, 0x00, 0xc8, 0x00, 0x1f, 0x00, 0x00, 0x8e, 0x00,
                                 0x00, 0x0d, 4, 0, 0, 1, 0, 2, 0, 3, 0x70, 4, 0,
                                 5, 0,
                                 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1};
        std::vector<std::vector<uint8_t>> said;
        std::mutex lock;
    };
    static state &shared()
    {
        static state one;
        return one;
    }
    int get_feature(uint8_t *buf, size_t len) override
    {
        if (buf[0] != R_STATE || len != STATE_SIZE)
            return ROCKCAT_ERR_IO;
        std::lock_guard<std::mutex> g(shared().lock);
        std::memcpy(buf, shared().s, len);
        return static_cast<int>(len);
    }
    int set_feature(const uint8_t *buf, size_t len) override
    {
        std::lock_guard<std::mutex> g(shared().lock);
        uint8_t *s = shared().s;
        if (buf[0] == R_SETTINGS && len == 1 + SETTINGS_SIZE) {
            unsigned sum = 0;
            for (size_t i = 0; i < S_SUM; ++i)
                sum += buf[1 + i];
            if ((buf[1 + S_SUM] | buf[2 + S_SUM] << 8) != static_cast<int>(sum))
                return ROCKCAT_ERR_PROTOCOL;
            std::memcpy(s + AT_SETTINGS, buf + 1, SETTINGS_SIZE);
        } else if (buf[0] == R_ACTIVE && len == 1 + ACTIVE_SIZE && buf[1] == ACTIVE_SIZE && buf[2] == 0) {
            std::memcpy(s + AT_ACTIVE + A_ACTIVE, buf + 1 + A_ACTIVE, ACTIVE_SIZE - A_ACTIVE);
        } else if (buf[0] == R_CONTRAST && len == 2) {
            s[AT_CONTRAST] = buf[1];
        } else if (buf[0] == R_ESC && len == 2) {
            s[AT_ESC] = buf[1];
        } else if (buf[0] == R_WHERE && len == 1 + WHERE_SIZE && valo_door::loan::summed(buf + 1, WHERE_SIZE)) {
            std::memcpy(s + AT_WHERE, buf + 3, FLAGS);
        } else if (buf[0] == 0x1f && len == 3) {
            // only the pretend one takes this: somebody pressed something on it, [1f type data]
            shared().said.push_back({0, 0, 0, 0, 0, 0, 0, 0, 0, buf[1], buf[2], 0});
            if (buf[1] == 0x01)
                s[AT_ACTIVE + A_ACTIVE] = static_cast<uint8_t>(buf[2] - 1);
            if (buf[1] == 0x02)
                s[AT_ACTIVE + A_LAYERS + 2 * s[AT_ACTIVE + A_ACTIVE]] = static_cast<uint8_t>(buf[2] - 1);
        } else {
            return ROCKCAT_ERR_IO;
        }
        return ROCKCAT_OK;
    }
    int read(uint8_t *buf, size_t len, int timeout_ms) override
    {
        for (int waited = 0;; waited += 5) {
            {
                std::lock_guard<std::mutex> g(shared().lock);
                if (!shared().said.empty()) {
                    const size_t n = std::min(len, shared().said.front().size());
                    std::memcpy(buf, shared().said.front().data(), n);
                    shared().said.erase(shared().said.begin());
                    return static_cast<int>(n);
                }
            }
            if (waited >= timeout_ms)
                return 0;
            transport::sleep_ms(5);
        }
    }
    void sleep_ms(int) override {}
};
const sim_registration sim({"valo", 0x3201, "ROCCAT Valo", 1, [] { return std::unique_ptr<transport>(new valo_sim); }});

} // namespace
