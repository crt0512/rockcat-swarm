// the threads that talk to the devices. everything that waits on usb (finding devices, opening one, reading and writing
// profiles, the sensor, backups) runs here, so the window never stops answering while a mouse takes its time.
// every device has a queue and a thread of its own: one that takes seconds to answer holds up nobody else. on one queue
// its one job after the other, a device must never hear from two callers at once, and the order matters (a profile switch
// right after SAVE reads what the save wrote)
//
// the rule for the rest of the gui: nothing on the gui thread calls a rockcat_* function that sends something to a
// device. it hands a job over here, and whatever the job found out goes into the widgets in `done`, back on the gui
// thread. by then another device can be on screen, so `done` looks at dev_gen first

#include "app.h"

#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

namespace gui {

namespace {

struct job {
    std::function<void()> work, done;
    app_state *s;
    std::string path;
    bool busy;
};

struct line {
    std::deque<job> queue;
    std::condition_variable wake;
};

// never destroyed, all of it: a program that exits without closing the window would otherwise trip over a thread that
// is still running, or hang in the destructor of the condition variable the thread waits on
struct shared {
    std::mutex lock;
    std::map<std::string, line> lines; // by device path, "" = looking for devices. each one here has a thread
    std::condition_variable gone;      // a thread ended
    bool stop = false;
};
shared &q()
{
    static shared *it = new shared;
    return *it;
}
// a device that gets plugged in again can have another path, and nobody needs the thread of the old one any more
constexpr std::chrono::seconds LINGER{10};

// gui thread only: the window is gone, outcomes that still come in have nobody to go to
bool g_dead = false;
bool g_shown = false;               // the pointer says busy
std::map<std::string, int> g_busy;  // jobs the pointer shows as busy that are not done yet, by device

// what a device does that isnt on screen is no reason to keep anybody waiting
void show_busy(app_state *s)
{
    const auto at = g_busy.find(s->dev ? s->info.path : s->connecting_path);
    const bool now = at != g_busy.end() && at->second > 0;
    GdkWindow *gw = s->window ? gtk_widget_get_window(s->window) : nullptr;
    if (now == g_shown || !gw)
        return;
    g_shown = now;
    // "progress" and not "wait": the window can still be used while the device works
    GdkCursor *c = now ? gdk_cursor_new_from_name(gdk_window_get_display(gw), "progress") : nullptr;
    gdk_window_set_cursor(gw, c);
    if (c)
        g_object_unref(c);
}

gboolean finish(gpointer data)
{
    auto *j = static_cast<job *>(data);
    if (!g_dead) {
        if (j->busy && --g_busy[j->path] <= 0)
            g_busy.erase(j->path);
        if (j->done)
            j->done();
        show_busy(j->s);
    }
    delete j;
    return G_SOURCE_REMOVE;
}

void run(std::string path)
{
    std::unique_lock<std::mutex> g(q().lock);
    line &mine = q().lines[path];
    for (;;) {
        mine.wake.wait_for(g, LINGER, [&] { return q().stop || !mine.queue.empty(); });
        if (mine.queue.empty()) {
            // nothing to do for a while, or stopping and everything that was handed over is done
            q().lines.erase(path);
            q().gone.notify_all();
            return;
        }
        job *j = new job(std::move(mine.queue.front()));
        mine.queue.pop_front();
        g.unlock();
        if (j->work)
            j->work();
        // G_PRIORITY_DEFAULT and not idle: the outcome should not wait behind redraws
        g_idle_add_full(G_PRIORITY_DEFAULT, finish, j, nullptr);
        g.lock();
    }
}

} // namespace

void device_job_at(app_state *s, const std::string &path, std::function<void()> work, std::function<void()> done, bool busy)
{
    if (g_dead)
        return;
    if (busy)
        ++g_busy[path];
    show_busy(s);
    std::lock_guard<std::mutex> g(q().lock);
    const bool fresh = !q().lines.count(path);
    line &l = q().lines[path];
    l.queue.push_back(job{std::move(work), std::move(done), s, path, busy});
    if (fresh)
        std::thread(run, path).detach();
    else
        l.wake.notify_one();
}

void device_job(app_state *s, std::function<void()> work, std::function<void()> done, bool busy)
{
    device_job_at(s, s->dev ? s->info.path : "", std::move(work), std::move(done), busy);
}

void device_jobs_finish()
{
    std::unique_lock<std::mutex> g(q().lock);
    q().stop = true;
    for (auto &l : q().lines)
        l.second.wake.notify_one();
    // whatever is still queued runs first (closing a device, a save somebody pressed just before quitting)
    q().gone.wait(g, [] { return q().lines.empty(); });
    g_dead = true;
}

} // namespace gui
