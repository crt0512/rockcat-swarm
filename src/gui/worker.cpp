// the thread that talks to the devices. everything that waits on usb (finding devices, opening one, reading and writing
// profiles, the sensor, backups) runs here, one job after the other, so the window never stops answering while a mouse
// takes its time. one thread and not one per job: a device must never hear from two callers at once, and the order
// matters (a profile switch right after SAVE reads what the save wrote)
//
// the rule for the rest of the gui: nothing on the gui thread calls a rockcat_* function that sends something to a
// device. it hands a job over here, and whatever the job found out goes into the widgets in `done`, back on the gui thread

#include "app.h"

#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

namespace gui {

namespace {

struct job {
    std::function<void()> work, done;
    app_state *s;
    bool busy;
};

// never destroyed, all of it: a program that exits without closing the window would otherwise trip over a thread that
// is still joinable, or hang in the destructor of the condition variable the thread waits on
struct shared {
    std::mutex lock;
    std::condition_variable wake;
    std::deque<job> queue;
    std::thread *thread = nullptr;
    bool stop = false;
};
shared &q()
{
    static shared *it = new shared;
    return *it;
}
// gui thread only: the window is gone, outcomes that still come in have nobody to go to
bool g_dead = false;
int g_busy = 0; // jobs the pointer shows as busy that are not done yet

void show_busy(app_state *s, int change)
{
    const bool was = g_busy > 0;
    g_busy += change;
    if (was == (g_busy > 0) || !s->window)
        return;
    GdkWindow *gw = gtk_widget_get_window(s->window);
    if (!gw)
        return;
    // "progress" and not "wait": the window can still be used while the device works
    GdkCursor *c = g_busy > 0 ? gdk_cursor_new_from_name(gdk_window_get_display(gw), "progress") : nullptr;
    gdk_window_set_cursor(gw, c);
    if (c)
        g_object_unref(c);
}

gboolean finish(gpointer data)
{
    auto *j = static_cast<job *>(data);
    if (!g_dead) {
        if (j->busy)
            show_busy(j->s, -1);
        if (j->done)
            j->done();
    }
    delete j;
    return G_SOURCE_REMOVE;
}

void run()
{
    for (;;) {
        job *j = nullptr;
        {
            std::unique_lock<std::mutex> g(q().lock);
            q().wake.wait(g, [] { return q().stop || !q().queue.empty(); });
            if (q().queue.empty())
                return; // stopping, and everything that was handed over is done
            j = new job(std::move(q().queue.front()));
            q().queue.pop_front();
        }
        if (j->work)
            j->work();
        // G_PRIORITY_DEFAULT and not idle: the outcome should not wait behind redraws
        g_idle_add_full(G_PRIORITY_DEFAULT, finish, j, nullptr);
    }
}

} // namespace

void device_job(app_state *s, std::function<void()> work, std::function<void()> done, bool busy)
{
    if (g_dead)
        return;
    if (busy)
        show_busy(s, +1);
    std::lock_guard<std::mutex> g(q().lock);
    if (!q().thread)
        q().thread = new std::thread(run);
    q().queue.push_back(job{std::move(work), std::move(done), s, busy});
    q().wake.notify_one();
}

void device_jobs_finish()
{
    {
        std::lock_guard<std::mutex> g(q().lock);
        q().stop = true;
        q().wake.notify_one();
    }
    // whatever is still queued runs first (closing a device, a save somebody pressed just before quitting)
    if (q().thread && q().thread->joinable())
        q().thread->join();
    g_dead = true;
}

} // namespace gui
