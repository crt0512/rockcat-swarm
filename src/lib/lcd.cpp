#include "lcd.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <map>
#include <mutex>
#include <thread>

std::function<void(const lcd_rows &)> lcd_show::listen;

namespace {

using clock_type = std::chrono::steady_clock;
constexpr int SECONDS = 5; // how long a line stays if nobody says otherwise
constexpr int SPEED = 3;
constexpr int REST_MS = 1000;  // a scrolling line stands still for that long where it starts, or nobody can read the first word
constexpr size_t GAP = 3;      // between the end and the start when it goes round
const char *const SCROLLS[] = {"left", "right", "bounce", "off"};

bool fits(int row, int line) { return row >= 0 && row < ROCKCAT_LCD_ROWS && line >= 0 && line < ROCKCAT_LCD_LINES; }

std::string line_key(int row, int line) { return "lcd" + std::to_string(row + 1) + "." + std::to_string(line + 1); }

// (in quotes in the file, so spaces in front are seen by whoever edits it by hand)
std::string line_of(const device_desc *d, int row, int line)
{
    const std::string s = config_get(d->pid, 0, line_key(row, line));
    return s.size() >= 2 && s.front() == '"' && s.back() == '"' ? s.substr(1, s.size() - 2) : s;
}

int seconds_of(const device_desc *d, int row)
{
    const int s = std::atoi(config_get(d->pid, 0, "lcd" + std::to_string(row + 1) + ".seconds").c_str());
    return s >= 1 && s <= 255 ? s : SECONDS;
}

int scroll_of(const device_desc *d, int row)
{
    const std::string s = config_get(d->pid, 0, "lcd" + std::to_string(row + 1) + ".scroll");
    for (int i = 0; i < 4; ++i)
        if (s == SCROLLS[i])
            return i;
    return ROCKCAT_LCD_SCROLL_LEFT;
}

bool centered_of(const device_desc *d, int row)
{
    return config_get(d->pid, 0, "lcd" + std::to_string(row + 1) + ".centered") == "1";
}

int speed_of(const device_desc *d)
{
    const int s = std::atoi(config_get(d->pid, 0, "lcd.speed").c_str());
    return s >= 1 && s <= ROCKCAT_LCD_SPEED_MAX ? s : SPEED;
}

// how busy the pc is. asked at most every 2 seconds, more often its only noise
struct load {
    std::mutex lock;
    clock_type::time_point asked{};
    unsigned long long busy = 0, all = 0;
    int cpu = 0, ram = 0;

    void look()
    {
        const auto now = clock_type::now();
        if (all && now - asked < std::chrono::seconds(2))
            return;
        const bool first = all == 0;
        asked = now;
        std::ifstream stat("/proc/stat");
        std::string name;
        unsigned long long v[8] = {}, sum = 0;
        stat >> name;
        for (unsigned long long &x : v) {
            stat >> x;
            sum += x;
        }
        const unsigned long long worked = sum - v[3] - v[4]; // idle and waiting for a disk
        if (sum > all)
            cpu = static_cast<int>(((first ? worked : worked - busy) * 100 + (sum - all) / 2) / (sum - all));
        cpu = std::clamp(cpu, 0, 100);
        busy = worked;
        all = std::max(sum, 1ull);
        std::ifstream mem("/proc/meminfo");
        unsigned long long total = 0, left = 0, kb = 0;
        std::string unit;
        while ((!total || !left) && mem >> name >> kb) {
            if (name == "MemTotal:")
                total = kb;
            else if (name == "MemAvailable:")
                left = kb;
            std::getline(mem, unit);
        }
        if (total)
            ram = static_cast<int>((total - std::min(left, total)) * 100 / total);
    }
};

int percent(bool of_cpu)
{
    static load l;
    std::lock_guard<std::mutex> g(l.lock);
    l.look();
    return of_cpu ? l.cpu : l.ram;
}

std::string clock_text(const std::string &format)
{
    const std::time_t t = std::time(nullptr);
    std::tm tm{};
    localtime_r(&t, &tm);
    char out[64];
    return std::string(out, std::strftime(out, sizeof out, format.c_str(), &tm));
}

// the display knows plain ascii and what it does with the rest is anybodys guess
std::string plain(const std::string &s)
{
    static const struct { const char *is, *as; } SWAPS[] = {{"\u00e4", "ae"}, {"\u00f6", "oe"}, {"\u00fc", "ue"}, {"\u00c4", "Ae"}, {"\u00d6", "Oe"},
                                                            {"\u00dc", "Ue"}, {"\u00df", "ss"}, {"\u00b0", ""}, {"\u20ac", "EUR"}};
    std::string out;
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        if (c < 0x80) {
            out += c >= 0x20 && c < 0x7f ? s[i] : ' ';
            ++i;
            continue;
        }
        const char *as = "?";
        size_t len = 1;
        while (i + len < s.size() && (static_cast<unsigned char>(s[i + len]) & 0xc0) == 0x80)
            ++len;
        for (const auto &w : SWAPS)
            if (s.compare(i, len, w.is) == 0)
                as = w.as;
        out += as;
        i += len;
    }
    return out;
}

// {time} and so on filled in, *moves = there was something like that in it
std::string filled(const std::string &text, int profile, int layer, bool *moves)
{
    std::string out;
    for (size_t i = 0; i < text.size();) {
        const size_t end = text[i] == '{' ? text.find('}', i) : std::string::npos;
        if (end == std::string::npos) {
            out += text[i++];
            continue;
        }
        const std::string what = text.substr(i + 1, end - i - 1);
        std::string with;
        if (what == "time")
            with = clock_text("%H:%M");
        else if (what == "date")
            with = clock_text("%d.%m.%Y");
        else if (what.size() > 1 && what[0] == '%')
            with = clock_text(what);
        else if (what == "cpu" || what == "ram")
            with = std::to_string(percent(what == "cpu")) + "%";
        else if (what == "profile" || what == "layer")
            with = std::to_string((what == "profile" ? profile : layer) + 1);
        else {
            out += text[i++]; // not one of those, then its just text
            continue;
        }
        if (moves)
            *moves = true;
        out += with;
        i = end + 1;
    }
    return plain(out);
}

std::string fit(std::string s, bool centered = false)
{
    // (one over goes to the right)
    if (centered && s.size() < ROCKCAT_LCD_WIDTH)
        s.insert(0, (ROCKCAT_LCD_WIDTH - s.size()) / 2, ' ');
    s.resize(ROCKCAT_LCD_WIDTH, ' ');
    return s;
}

std::string play_row(rockcat_lcd_player *p, const std::vector<std::string> &lines, int seconds, int scroll, bool centered, int speed, long long now, int profile,
                     int layer)
{
    p->moves = lines.size() > 1;
    if (lines.empty()) {
        p->started = 0;
        return fit("");
    }
    const int many = static_cast<int>(lines.size());
    const long long step = 1000 / std::clamp(speed, 1, static_cast<int>(ROCKCAT_LCD_SPEED_MAX));
    // both rows step on the same beat. one text brings both, so if each had its own the keyboard would get twice as many
    auto beat = [&](long long in) { return ((now + in) / step + 1) * step; };
    auto begin = [&](int line) {
        p->line = line;
        p->pos = p->once = 0;
        p->began = now;
        p->next = beat(REST_MS);
    };
    if (!p->started || p->line < 0 || p->line >= many) {
        begin(0);
        p->started = 1;
    }
    for (int tries = 0;; ++tries) {
        bool live = false;
        const std::string text = filled(lines[static_cast<size_t>(p->line)], profile, layer, &live);
        const int len = static_cast<int>(text.size()), over = len - ROCKCAT_LCD_WIDTH;
        const bool runs = over > 0 && scroll != ROCKCAT_LCD_SCROLL_OFF;
        const bool bounce = scroll == ROCKCAT_LCD_SCROLL_BOUNCE;
        const int round = bounce ? 2 * over : len + static_cast<int>(GAP);
        if (runs && now >= p->next) {
            // (the time or the load in it can make it shorter while it runs)
            p->pos = (p->pos + 1) % round;
            if (p->pos == 0)
                p->once = 1;
            p->next = beat(p->pos == 0 || (bounce && p->pos == over) ? REST_MS : 0);
        }
        if (many > 1 && tries == 0 && now - p->began >= seconds * 1000ll && (!runs || p->once)) {
            begin((p->line + 1) % many);
            continue;
        }
        p->moves = p->moves || live || runs;
        if (!runs)
            return fit(text, centered);
        const int pos = p->pos % round;
        if (bounce)
            return text.substr(static_cast<size_t>(pos <= over ? pos : round - pos), ROCKCAT_LCD_WIDTH);
        const std::string ring = text + std::string(GAP, ' ');
        const size_t from = static_cast<size_t>(scroll == ROCKCAT_LCD_SCROLL_RIGHT ? (round - pos) % round : pos);
        return (ring + ring).substr(from, ROCKCAT_LCD_WIDTH);
    }
}

// what every keyboard with an engine in here has on it, by path. the engine has a handle of its own, so this is where the others look
std::mutex on_lock;
std::map<std::string, lcd_rows> on_it;

const lcd_ops *ops_of(const rockcat_device *dev) { return dev && dev->desc ? dev->desc->family->lcd : nullptr; }

} // namespace

struct lcd_show::inside {
    const device_desc *desc;
    std::string path;
    std::mutex lock;
    std::condition_variable wake;
    bool quit = false;
    clock_type::time_point leave_alone{};
    std::atomic<int> profile{0}, layer{0};
    std::thread worker;

    int send(const lcd_rows &rows)
    {
        const int r = give(rows);
        if (r == ROCKCAT_OK) {
            std::lock_guard<std::mutex> g(on_lock);
            on_it[path] = rows;
        }
        return r;
    }

    int give(const lcd_rows &rows)
    {
        if (path.compare(0, 4, "sim:") == 0) {
            if (listen)
                listen(rows);
            return ROCKCAT_OK;
        }
        return desc->family->lcd->show(path, rows);
    }

    void run()
    {
        std::vector<std::string> lines[ROCKCAT_LCD_ROWS];
        bool centered[ROCKCAT_LCD_ROWS] = {};
        int stays[ROCKCAT_LCD_ROWS] = {}, scroll[ROCKCAT_LCD_ROWS] = {}, speed = SPEED;
        rockcat_lcd_player play[ROCKCAT_LCD_ROWS] = {};
        long long stamp = -1;
        lcd_rows shown;
        bool ours = false, moving = false, told = false; // ours = something of the user is on it right now
        auto sent = clock_type::now(), next = sent;

        std::unique_lock<std::mutex> g(lock);
        while (!wake.wait_for(g, std::chrono::milliseconds(moving ? 20 : 200), [this] { return quit; })) {
            const auto now = clock_type::now();
            // it may have shown something of its own meanwhile
            if (now < leave_alone) {
                shown = {};
                continue;
            }
            if (now < next)
                continue;
            g.unlock();
            if (const long long is = config_stamp(desc->pid); is != stamp) {
                stamp = is;
                std::vector<std::string> fresh[ROCKCAT_LCD_ROWS];
                bool changed = false;
                for (int r = 0; r < ROCKCAT_LCD_ROWS; ++r) {
                    for (int l = 0; l < ROCKCAT_LCD_LINES; ++l)
                        if (std::string s = line_of(desc, r, l); !s.empty())
                            fresh[r].push_back(std::move(s));
                    changed = changed || fresh[r] != lines[r] || stays[r] != seconds_of(desc, r) || scroll[r] != scroll_of(desc, r) || centered[r] != centered_of(desc, r);
                    centered[r] = centered_of(desc, r);
                    scroll[r] = scroll_of(desc, r);
                    lines[r] = std::move(fresh[r]);
                    stays[r] = seconds_of(desc, r);
                }
                speed = speed_of(desc);
                if (changed)
                    for (rockcat_lcd_player &p : play)
                        p = {};
            }
            const bool any = !lines[0].empty() || !lines[1].empty();
            if (any || ours) {
                lcd_rows rows = desc->family->lcd->idle;
                bool moves = false;
                const long long ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count();
                for (int r = 0; any && r < ROCKCAT_LCD_ROWS; ++r) {
                    rows[static_cast<size_t>(r)] = play_row(&play[r], lines[r], stays[r], scroll[r], centered[r], speed, ms, profile, layer);
                    moves = moves || play[r].moves;
                }
                moving = moves;
                // now and then without a reason too. a text gets lost if somebody presses caps lock in the wrong moment, and nobody finds out
                if (rows != shown || now - sent > std::chrono::seconds(60)) {
                    const int r = send(rows);
                    if (r == ROCKCAT_OK) {
                        shown = rows;
                        sent = now;
                        ours = any;
                    } else if (r != ROCKCAT_ERR_BUSY) {
                        if (!told)
                            std::fprintf(stderr, r == ROCKCAT_ERR_UNSUPPORTED ? "rockcat: the LCD text needs the kernel driver (driver/valo-lcd)\n"
                                                                              : "rockcat: the keyboard doesnt take the LCD text: %s\n", rockcat_strerror(r));
                        told = true;
                        next = now + std::chrono::seconds(5);
                    }
                }
            }
            g.lock();
        }
        const bool may = clock_type::now() >= leave_alone;
        g.unlock();
        if (ours && moving && may)
            send(desc->family->lcd->idle);
    }
};

lcd_show::lcd_show(const device_desc *desc, const std::string &path) : in(new inside)
{
    in->desc = desc;
    in->path = path;
    {
        std::lock_guard<std::mutex> g(on_lock);
        on_it[path] = desc->family->lcd->idle;
    }
    in->worker = std::thread([this] { in->run(); });
}

lcd_show::~lcd_show()
{
    {
        std::lock_guard<std::mutex> g(in->lock);
        in->quit = true;
    }
    in->wake.notify_all();
    in->worker.join();
    std::lock_guard<std::mutex> g(on_lock);
    on_it.erase(in->path);
}

void lcd_show::at(int profile, int layer)
{
    in->profile = profile;
    in->layer = layer;
}

void lcd_show::heard(const uint8_t *data, int n)
{
    const int ms = in->desc->family->lcd->quiet(data, n);
    if (ms <= 0)
        return;
    std::lock_guard<std::mutex> g(in->lock);
    in->leave_alone = clock_type::now() + std::chrono::milliseconds(ms);
}

int rockcat_lcd_state(rockcat_device *dev)
{
    if (!dev)
        return ROCKCAT_ERR_ARGUMENT;
    if (!ops_of(dev))
        return ROCKCAT_ERR_UNSUPPORTED;
    const std::string path = dev->info.path;
    if (path.compare(0, 4, "sim:") != 0)
        return ops_of(dev)->state(path);
    // a pretend keyboard has a pretend driver, to see what the others look like
    const char *pretend = std::getenv("ROCKCAT_SIM_LCD");
    return pretend ? std::clamp(std::atoi(pretend), static_cast<int>(ROCKCAT_LCD_READY), static_cast<int>(ROCKCAT_LCD_NO_ACCESS)) : static_cast<int>(ROCKCAT_LCD_READY);
}

int rockcat_lcd_shown(rockcat_device *dev, char out[ROCKCAT_LCD_ROWS][ROCKCAT_LCD_WIDTH + 1])
{
    if (!dev || !out)
        return ROCKCAT_ERR_ARGUMENT;
    if (!ops_of(dev))
        return ROCKCAT_ERR_UNSUPPORTED;
    std::lock_guard<std::mutex> g(on_lock);
    const auto it = on_it.find(dev->info.path);
    if (it == on_it.end())
        return ROCKCAT_ERR_BUSY;
    for (size_t r = 0; r < ROCKCAT_LCD_ROWS; ++r)
        std::snprintf(out[r], ROCKCAT_LCD_WIDTH + 1, "%s", it->second[r].c_str());
    return ROCKCAT_OK;
}

int rockcat_lcd_get_line(rockcat_device *dev, int row, int line, char *buf, size_t len)
{
    if (!dev || !buf || !len || !fits(row, line))
        return ROCKCAT_ERR_ARGUMENT;
    if (!ops_of(dev))
        return ROCKCAT_ERR_UNSUPPORTED;
    std::snprintf(buf, len, "%s", line_of(dev->desc, row, line).c_str());
    return ROCKCAT_OK;
}

int rockcat_lcd_set_line(rockcat_device *dev, int row, int line, const char *text)
{
    if (!dev || !text || !fits(row, line) || std::strlen(text) >= ROCKCAT_LCD_TEXT)
        return ROCKCAT_ERR_ARGUMENT;
    if (!ops_of(dev))
        return ROCKCAT_ERR_UNSUPPORTED;
    std::string s = text;
    for (char &c : s)
        if (static_cast<unsigned char>(c) < 0x20)
            c = ' ';
    return config_set(dev->desc->pid, 0, line_key(row, line), s.empty() ? "" : "\"" + s + "\"") ? ROCKCAT_OK : ROCKCAT_ERR_IO;
}

int rockcat_lcd_get_seconds(rockcat_device *dev, int row, int *seconds)
{
    if (!dev || !seconds || !fits(row, 0))
        return ROCKCAT_ERR_ARGUMENT;
    if (!ops_of(dev))
        return ROCKCAT_ERR_UNSUPPORTED;
    *seconds = seconds_of(dev->desc, row);
    return ROCKCAT_OK;
}

int rockcat_lcd_set_seconds(rockcat_device *dev, int row, int seconds)
{
    if (!dev || !fits(row, 0) || seconds < 1 || seconds > 255)
        return ROCKCAT_ERR_ARGUMENT;
    if (!ops_of(dev))
        return ROCKCAT_ERR_UNSUPPORTED;
    return config_set(dev->desc->pid, 0, "lcd" + std::to_string(row + 1) + ".seconds", std::to_string(seconds)) ? ROCKCAT_OK : ROCKCAT_ERR_IO;
}

void rockcat_lcd_preview(const char *text, int centered, int profile, int layer, char out[ROCKCAT_LCD_WIDTH + 1])
{
    std::snprintf(out, ROCKCAT_LCD_WIDTH + 1, "%s", fit(filled(text ? text : "", profile, layer, nullptr), centered != 0).c_str());
}

int rockcat_lcd_get_scroll(rockcat_device *dev, int row, int *scroll)
{
    if (!dev || !scroll || !fits(row, 0))
        return ROCKCAT_ERR_ARGUMENT;
    if (!ops_of(dev))
        return ROCKCAT_ERR_UNSUPPORTED;
    *scroll = scroll_of(dev->desc, row);
    return ROCKCAT_OK;
}

int rockcat_lcd_set_scroll(rockcat_device *dev, int row, int scroll)
{
    if (!dev || !fits(row, 0) || scroll < 0 || scroll > ROCKCAT_LCD_SCROLL_OFF)
        return ROCKCAT_ERR_ARGUMENT;
    if (!ops_of(dev))
        return ROCKCAT_ERR_UNSUPPORTED;
    return config_set(dev->desc->pid, 0, "lcd" + std::to_string(row + 1) + ".scroll", SCROLLS[scroll]) ? ROCKCAT_OK : ROCKCAT_ERR_IO;
}

int rockcat_lcd_get_centered(rockcat_device *dev, int row, int *centered)
{
    if (!dev || !centered || !fits(row, 0))
        return ROCKCAT_ERR_ARGUMENT;
    if (!ops_of(dev))
        return ROCKCAT_ERR_UNSUPPORTED;
    *centered = centered_of(dev->desc, row);
    return ROCKCAT_OK;
}

int rockcat_lcd_set_centered(rockcat_device *dev, int row, int centered)
{
    if (!dev || !fits(row, 0))
        return ROCKCAT_ERR_ARGUMENT;
    if (!ops_of(dev))
        return ROCKCAT_ERR_UNSUPPORTED;
    return config_set(dev->desc->pid, 0, "lcd" + std::to_string(row + 1) + ".centered", centered ? "1" : "0") ? ROCKCAT_OK : ROCKCAT_ERR_IO;
}

int rockcat_lcd_get_speed(rockcat_device *dev, int *speed)
{
    if (!dev || !speed)
        return ROCKCAT_ERR_ARGUMENT;
    if (!ops_of(dev))
        return ROCKCAT_ERR_UNSUPPORTED;
    *speed = speed_of(dev->desc);
    return ROCKCAT_OK;
}

int rockcat_lcd_set_speed(rockcat_device *dev, int speed)
{
    if (!dev || speed < 1 || speed > ROCKCAT_LCD_SPEED_MAX)
        return ROCKCAT_ERR_ARGUMENT;
    if (!ops_of(dev))
        return ROCKCAT_ERR_UNSUPPORTED;
    return config_set(dev->desc->pid, 0, "lcd.speed", std::to_string(speed)) ? ROCKCAT_OK : ROCKCAT_ERR_IO;
}

void rockcat_lcd_play(rockcat_lcd_player *play, const char *const lines[ROCKCAT_LCD_LINES], int seconds, int scroll, int centered, int speed, long long now_ms,
                      int profile, int layer, char out[ROCKCAT_LCD_WIDTH + 1])
{
    std::vector<std::string> on;
    for (int l = 0; l < ROCKCAT_LCD_LINES; ++l)
        if (lines[l] && lines[l][0])
            on.push_back(lines[l]);
    std::snprintf(out, ROCKCAT_LCD_WIDTH + 1, "%s", play_row(play, on, seconds, scroll, centered != 0, speed, now_ms, profile, layer).c_str());
}
