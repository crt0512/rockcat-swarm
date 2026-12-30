// the Advanced settings page: debounce, angle snapping, left handed, sensitivity, sensor and paddle calibration where the
// device has them, and the raw profile for everybody

#include "../app.h"

#include <cstring>
#include <memory>

namespace gui {

// what the sensor has right now: calibrated or not, and the lift-off distance. both live in the mouse and not in a
// profile, so they are read from it every time (on the device thread)
void update_tdcu_label(app_state *s)
{
    if (!s->dev || !s->tdcu_label)
        return;
    struct sensor {
        rockcat_tdcu t{};
        bool ok = false, has_level = false, has_laser = false;
        int level = 0, laser = 0, laser_now = 0;
    };
    auto got = std::make_shared<sensor>();
    rockcat_device *dev = s->dev;
    const bool lift_off = s->lift_off != nullptr;
    const int gen = s->dev_gen;
    device_job(s, [dev, lift_off, got] {
        got->ok = rockcat_read_tdcu(dev, &got->t) == ROCKCAT_OK;
        got->has_level = lift_off && rockcat_get_lift_off(dev, &got->level) == ROCKCAT_OK;
        got->has_laser = rockcat_get_laser_power(dev, &got->laser, &got->laser_now) == ROCKCAT_OK;
    }, [s, gen, got] {
        // the page got built again for another device meanwhile
        if (gen != s->dev_gen || !s->tdcu_label)
            return;
        const rockcat_tdcu &t = got->t;
        char msg[192];
        if (!got->ok)
            std::snprintf(msg, sizeof msg, "Could not read the sensor calibration");
        else if (t.value) // the Kone AIMO has a number for it, the Nyth hasnt
            std::snprintf(msg, sizeof msg, t.mode == 2 ? "Calibrated for your surface (value 0x%04x)"
                                                       : "Factory calibration (value 0x%04x)", t.value);
        else
            std::snprintf(msg, sizeof msg, t.mode == 2 ? "Calibrated for your surface" : "Factory calibration");
        // the first Kone: what its laser runs with. to look at, nothing sets it but the calibration
        if (got->ok && got->has_laser) {
            const size_t n = std::strlen(msg);
            if (got->laser_now != got->laser)
                std::snprintf(msg + n, sizeof msg - n, "\nLaser power 0x%02x for your surface, 0x%02x from the factory", got->laser_now, got->laser);
            else
                std::snprintf(msg + n, sizeof msg - n, "\nLaser power 0x%02x (factory)", got->laser);
        }
        gtk_label_set_text(GTK_LABEL(s->tdcu_label), msg);
        if (s->calib_off)
            gtk_widget_set_visible(s->calib_off, got->ok && t.mode == 2);
        if (got->has_level && s->lift_off) {
            s->updating = true;
            // calibrated is no choice, that comes out of the calibration. then theres nothing picked
            gtk_combo_box_set_active(GTK_COMBO_BOX(s->lift_off), -1);
            char id[4];
            std::snprintf(id, sizeof id, "%d", got->level);
            gtk_combo_box_set_active_id(GTK_COMBO_BOX(s->lift_off), id);
            s->updating = false;
        }
    }, false);
}

// the lift-off distance goes to the mouse right away, it isnt part of a profile and APPLY has nothing to do with it
void on_lift_off_changed(GtkComboBox *box, gpointer data)
{
    auto *s = static_cast<app_state *>(data);
    const char *id = gtk_combo_box_get_active_id(box);
    if (s->updating || !s->dev || !id)
        return;
    rockcat_device *dev = s->dev;
    const int level = std::atoi(id), gen = s->dev_gen;
    auto r = std::make_shared<int>(ROCKCAT_OK);
    device_job(s, [dev, level, r] { *r = rockcat_set_lift_off(dev, level); }, [s, gen, r] {
        if (gen != s->dev_gen)
            return;
        if (*r != ROCKCAT_OK)
            report_error(s, "Lift-off distance", *r);
        else
            set_status(s, "Lift-off distance set", "connected");
        update_tdcu_label(s);
    });
}

void on_calib_off(GtkButton *, gpointer data)
{
    auto *s = static_cast<app_state *>(data);
    if (!s->dev)
        return;
    rockcat_device *dev = s->dev;
    const int gen = s->dev_gen;
    auto r = std::make_shared<int>(ROCKCAT_OK);
    device_job(s, [dev, r] { *r = rockcat_calibration_off(dev); }, [s, gen, r] {
        if (gen != s->dev_gen)
            return;
        if (*r != ROCKCAT_OK)
            report_error(s, "Sensor calibration", *r);
        else
            set_status(s, "The sensor tracks the way it came from the factory again", "connected");
        update_tdcu_label(s);
    });
}

struct calib_state {
    app_state *app;
    rockcat_device *dev; // the mouse being calibrated. the window may let go of it meanwhile, then gen tells
    int gen;
    GtkWidget *dialog, *text, *progress, *start, *save, *discard;
    guint timer = 0;
    int ticks = 0;
    bool running = false;
    bool polling = false; // a look at how far it is is on the device thread
    int pending = 0;      // jobs on the device thread that come back to this
    bool closed = false;  // the dialog is gone, the last job to come back deletes this
    bool still = false;   // a mouse that has to lie still while it is calibrated (Tyon)
};

namespace {

// a job for the calibration dialog. the dialog can be closed while it runs, then done is skipped
void calib_job(calib_state *c, std::function<void()> work, std::function<void()> done)
{
    ++c->pending;
    device_job(c->app, std::move(work), [c, done] {
        --c->pending;
        if (!c->closed && done)
            done();
        else if (c->closed && c->pending == 0)
            delete c;
    }, false);
}

void calib_stop_timer(calib_state *c)
{
    if (c->timer)
        g_source_remove(c->timer);
    c->timer = 0;
}

} // namespace

void calib_set_text(calib_state *c, const char *t)
{
    gtk_label_set_text(GTK_LABEL(c->text), t);
}

gboolean calib_tick(gpointer data)
{
    auto *c = static_cast<calib_state *>(data);
    ++c->ticks;
    gtk_progress_bar_pulse(GTK_PROGRESS_BAR(c->progress));
    if (c->ticks < 10 || c->polling) // give the sensor a moment to enter calibration
        return G_SOURCE_CONTINUE;
    // the window let go of the mouse (unplugged, another device picked): it is closed or about to be
    if (c->gen != c->app->dev_gen) {
        c->timer = 0;
        c->running = false;
        calib_set_text(c, "The mouse is gone, calibration stopped.");
        return G_SOURCE_REMOVE;
    }
    c->polling = true;
    struct poll { int r = ROCKCAT_OK, finished = 0; };
    auto got = std::make_shared<poll>();
    rockcat_device *dev = c->dev;
    const bool too_long = c->ticks > 600;
    calib_job(c, [dev, got, too_long] {
        got->r = rockcat_calibration_poll(dev, &got->finished);
        if (got->r != ROCKCAT_OK || (too_long && !got->finished))
            rockcat_calibration_finish(dev, 0);
    }, [c, got, too_long] {
        c->polling = false;
        if (!c->running)
            return;
        if (got->r != ROCKCAT_OK || (too_long && !got->finished)) {
            calib_stop_timer(c);
            c->running = false;
            calib_set_text(c, got->r != ROCKCAT_OK ? "Calibration failed. Try again on a clean, even surface."
                                                   : "Calibration timed out and was discarded.");
            gtk_widget_set_sensitive(c->start, TRUE);
            return;
        }
        if (!got->finished)
            return;
        calib_stop_timer(c);
        gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(c->progress), 1.0);
        // the first Kone has it stored the moment it is done, there is no going back to the one before
        const bool kone_og = c->app->caps && std::strcmp(c->app->caps->family, "kone") == 0;
        calib_set_text(c, kone_og  ? "Calibration complete and in the mouse. Save keeps it. Discard switches the TCU off, "
                                     "the mouse then tracks the way it came from the factory."
                        : c->still ? "Calibration complete, the mouse is trying it out: move it around. Save it to the mouse, "
                                     "or discard it to keep the previous calibration."
                                   : "Calibration complete. Save it to the mouse, or discard it to keep the previous calibration.");
        gtk_widget_set_sensitive(c->save, TRUE);
        gtk_widget_set_sensitive(c->discard, TRUE);
    });
    return G_SOURCE_CONTINUE;
}

void on_calib_start(GtkButton *, gpointer data)
{
    auto *c = static_cast<calib_state *>(data);
    if (c->gen != c->app->dev_gen)
        return;
    gtk_widget_set_sensitive(c->start, FALSE);
    rockcat_device *dev = c->dev;
    auto r = std::make_shared<int>(ROCKCAT_OK);
    calib_job(c, [dev, r] { *r = rockcat_calibration_start(dev); }, [c, r] {
        if (*r != ROCKCAT_OK) {
            calib_set_text(c, rockcat_strerror(*r));
            gtk_widget_set_sensitive(c->start, TRUE);
            return;
        }
        c->running = true;
        c->ticks = 0;
        calib_set_text(c, c->still ? "Calibrating\u2026 dont touch the mouse."
                                   : "Calibrating\u2026 keep moving the mouse in large circles and figure-eights.");
        c->timer = g_timeout_add(100, calib_tick, c);
    });
}

void calib_finish(calib_state *c, bool save)
{
    if (c->gen != c->app->dev_gen) {
        gtk_widget_destroy(c->dialog);
        return;
    }
    gtk_widget_set_sensitive(c->save, FALSE);
    gtk_widget_set_sensitive(c->discard, FALSE);
    rockcat_device *dev = c->dev;
    auto r = std::make_shared<int>(ROCKCAT_OK);
    calib_job(c, [dev, save, r] { *r = rockcat_calibration_finish(dev, save ? 1 : 0); }, [c, save, r] {
        c->running = false;
        if (*r != ROCKCAT_OK)
            report_error(c->app, "Calibration", *r);
        else
            set_status(c->app, save ? "Sensor calibration saved" : "Sensor calibration discarded", "connected");
        gtk_widget_destroy(c->dialog);
    });
}

void on_calib_save(GtkButton *, gpointer data) { calib_finish(static_cast<calib_state *>(data), true); }
void on_calib_discard(GtkButton *, gpointer data) { calib_finish(static_cast<calib_state *>(data), false); }

void on_calib_destroy(GtkWidget *, gpointer data)
{
    auto *c = static_cast<calib_state *>(data);
    calib_stop_timer(c);
    // closed mid-way: keep the old calibration. (the device closes on the same thread, after this)
    if (c->running && c->gen == c->app->dev_gen) {
        rockcat_device *dev = c->dev;
        device_job(c->app, [dev] { rockcat_calibration_finish(dev, 0); }, {}, false);
    }
    c->running = false;
    update_tdcu_label(c->app);
    c->closed = true;
    if (c->pending == 0)
        delete c;
}

void on_calibrate(GtkButton *, gpointer data)
{
    auto *s = static_cast<app_state *>(data);
    if (!s->dev)
        return;
    // (the Nyth wants slow circles, roccat-tools says so. it takes about 8 s there)
    const bool nyth = s->caps && std::strcmp(s->caps->family, "nyth") == 0;
    // (the Tyon takes pictures of the surface with its sensor and has to lie still for them)
    // (and the first Kone holds still for five seconds while the kernel driver counts)
    const bool still = s->caps && (std::strcmp(s->caps->family, "tyon") == 0 || std::strcmp(s->caps->family, "kone") == 0);
    auto *c = new calib_state;
    c->app = s;
    c->dev = s->dev;
    c->gen = s->dev_gen;
    c->still = still;
    c->dialog = gtk_dialog_new();
    gtk_window_set_title(GTK_WINDOW(c->dialog), "Sensor calibration");
    gtk_window_set_transient_for(GTK_WINDOW(c->dialog), GTK_WINDOW(s->window));
    gtk_window_set_modal(GTK_WINDOW(c->dialog), TRUE);
    gtk_window_set_default_size(GTK_WINDOW(c->dialog), 460, -1);
    add_class(c->dialog, "rockcat");
    GtkWidget *area = gtk_dialog_get_content_area(GTK_DIALOG(c->dialog));
    gtk_container_set_border_width(GTK_CONTAINER(area), 16);
    gtk_box_set_spacing(GTK_BOX(area), 12);
    gtk_box_pack_start(GTK_BOX(area), title_label(nyth || still ? "TRACKING CONTROL UNIT" : "TRACKING & DISTANCE CONTROL UNIT"), FALSE, FALSE, 0);
    c->text = label(still ? "Put the mouse on the surface you play on and take your hand off it. Press START and "
                            "leave the mouse alone until calibration completes (a few seconds)."
                    : nyth ? "Put the mouse on the surface you play on. Press START, then keep moving the mouse "
                           "in slow circles until calibration completes (about 10 s)."
                         : "Put the mouse on the surface you play on. Press START, then keep moving the mouse "
                           "in large circles and figure-eights until calibration completes (about 10-20 s).");
    gtk_label_set_line_wrap(GTK_LABEL(c->text), TRUE);
    gtk_box_pack_start(GTK_BOX(area), c->text, FALSE, FALSE, 0);
    c->progress = gtk_progress_bar_new();
    gtk_box_pack_start(GTK_BOX(area), c->progress, FALSE, FALSE, 0);
    GtkWidget *bb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    c->start = gtk_button_new_with_label("START");
    add_class(c->start, "suggested-action");
    c->save = gtk_button_new_with_label("SAVE");
    c->discard = gtk_button_new_with_label("DISCARD");
    gtk_widget_set_sensitive(c->save, FALSE);
    gtk_widget_set_sensitive(c->discard, FALSE);
    gtk_box_pack_start(GTK_BOX(bb), c->start, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(bb), c->save, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(bb), c->discard, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(area), bb, FALSE, FALSE, 0);
    g_signal_connect(c->start, "clicked", G_CALLBACK(on_calib_start), c);
    g_signal_connect(c->save, "clicked", G_CALLBACK(on_calib_save), c);
    g_signal_connect(c->discard, "clicked", G_CALLBACK(on_calib_discard), c);
    g_signal_connect(c->dialog, "destroy", G_CALLBACK(on_calib_destroy), c);
    gtk_widget_show_all(c->dialog);
}

// the paddle calibration dialog (Tyon): the library says which of the three steps it is at and how far along, this
// shows it. closing the dialog any other way than SAVE leaves the mouse as it was
struct paddle_state {
    app_state *app;
    rockcat_device *dev;
    int gen;
    GtkWidget *dialog, *text, *progress, *where, *start, *save;
    guint timer = 0;
    int ticks = 0, heard = 0;
    bool running = false, polling = false, closed = false;
    int pending = 0;
};

namespace {

void paddle_job(paddle_state *c, std::function<void()> work, std::function<void()> done)
{
    ++c->pending;
    device_job(c->app, std::move(work), [c, done] {
        --c->pending;
        if (!c->closed && done)
            done();
        else if (c->closed && c->pending == 0)
            delete c;
    }, false);
}

void paddle_stop_timer(paddle_state *c)
{
    if (c->timer)
        g_source_remove(c->timer);
    c->timer = 0;
}

// stopped without a result: the mouse goes out of calibration and keeps what it had
void paddle_give_up(paddle_state *c, const char *why)
{
    paddle_stop_timer(c);
    c->running = false;
    rockcat_device *dev = c->dev;
    if (c->gen == c->app->dev_gen)
        paddle_job(c, [dev] { rockcat_paddle_calibration_finish(dev, 0); }, {});
    gtk_label_set_text(GTK_LABEL(c->text), why);
    gtk_widget_set_sensitive(c->start, TRUE);
}

} // namespace

gboolean paddle_tick(gpointer data)
{
    auto *c = static_cast<paddle_state *>(data);
    if (c->polling)
        return G_SOURCE_CONTINUE;
    if (c->gen != c->app->dev_gen) {
        c->timer = 0;
        c->running = false;
        gtk_label_set_text(GTK_LABEL(c->text), "The mouse is gone, calibration stopped.");
        return G_SOURCE_REMOVE;
    }
    ++c->ticks;
    c->polling = true;
    struct poll { int r = ROCKCAT_OK; rockcat_paddle pad{}; };
    auto got = std::make_shared<poll>();
    rockcat_device *dev = c->dev;
    paddle_job(c, [dev, got] { got->r = rockcat_paddle_calibration_poll(dev, &got->pad); }, [c, got] {
        c->polling = false;
        if (!c->running)
            return;
        const rockcat_paddle &pad = got->pad;
        c->heard += pad.position >= 0;
        if (got->r != ROCKCAT_OK) {
            paddle_give_up(c, "Could not read the paddle. Nothing was changed.");
        } else if (c->ticks > 30 && !c->heard) {
            paddle_give_up(c, "The mouse sends no paddle positions. Nothing was changed.");
        } else if (c->ticks > 600) {
            paddle_give_up(c, "That took too long. Nothing was changed.");
        } else if (pad.phase == ROCKCAT_PADDLE_DONE) {
            paddle_stop_timer(c);
            gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(c->progress), 1.0);
            char msg[160];
            std::snprintf(msg, sizeof msg, "Done: rest %d, up %d, down %d. Save it to the mouse, or close this to keep what it had.",
                          pad.rest, pad.up, pad.down);
            gtk_label_set_text(GTK_LABEL(c->text), msg);
            gtk_widget_set_sensitive(c->save, TRUE);
        } else {
            static const char *const what[] = {"Take your thumb off the paddle.", "Push the paddle all the way up and hold it there.",
                                               "Push the paddle all the way down and hold it there."};
            gtk_label_set_text(GTK_LABEL(c->text), what[pad.phase]);
            gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(c->progress), pad.progress / 100.0);
        }
        if (pad.position >= 0)
            gtk_level_bar_set_value(GTK_LEVEL_BAR(c->where), pad.position);
    });
    return G_SOURCE_CONTINUE;
}

void on_paddle_start(GtkButton *, gpointer data)
{
    auto *c = static_cast<paddle_state *>(data);
    if (c->gen != c->app->dev_gen)
        return;
    gtk_widget_set_sensitive(c->start, FALSE);
    gtk_widget_set_sensitive(c->save, FALSE);
    rockcat_device *dev = c->dev;
    auto r = std::make_shared<int>(ROCKCAT_OK);
    paddle_job(c, [dev, r] { *r = rockcat_paddle_calibration_start(dev); }, [c, r] {
        if (*r != ROCKCAT_OK) {
            gtk_label_set_text(GTK_LABEL(c->text), rockcat_strerror(*r));
            gtk_widget_set_sensitive(c->start, TRUE);
            return;
        }
        c->running = true;
        c->ticks = c->heard = 0;
        c->timer = g_timeout_add(100, paddle_tick, c);
    });
}

void on_paddle_save(GtkButton *, gpointer data)
{
    auto *c = static_cast<paddle_state *>(data);
    if (c->gen != c->app->dev_gen) {
        gtk_widget_destroy(c->dialog);
        return;
    }
    gtk_widget_set_sensitive(c->save, FALSE);
    rockcat_device *dev = c->dev;
    auto r = std::make_shared<int>(ROCKCAT_OK);
    paddle_job(c, [dev, r] { *r = rockcat_paddle_calibration_finish(dev, 1); }, [c, r] {
        c->running = false;
        if (*r != ROCKCAT_OK)
            report_error(c->app, "Paddle calibration", *r);
        else
            set_status(c->app, "Paddle calibration saved", "connected");
        gtk_widget_destroy(c->dialog);
    });
}

void on_paddle_destroy(GtkWidget *, gpointer data)
{
    auto *c = static_cast<paddle_state *>(data);
    paddle_stop_timer(c);
    // closed before SAVE: out of calibration, the mouse keeps what it had
    if (c->running && c->gen == c->app->dev_gen) {
        rockcat_device *dev = c->dev;
        device_job(c->app, [dev] { rockcat_paddle_calibration_finish(dev, 0); }, {}, false);
    }
    c->running = false;
    c->closed = true;
    if (c->pending == 0)
        delete c;
}

void on_paddle_calibrate(GtkButton *, gpointer data)
{
    auto *s = static_cast<app_state *>(data);
    if (!s->dev)
        return;
    auto *c = new paddle_state;
    c->app = s;
    c->dev = s->dev;
    c->gen = s->dev_gen;
    c->dialog = gtk_dialog_new();
    gtk_window_set_title(GTK_WINDOW(c->dialog), "Paddle calibration");
    gtk_window_set_transient_for(GTK_WINDOW(c->dialog), GTK_WINDOW(s->window));
    gtk_window_set_modal(GTK_WINDOW(c->dialog), TRUE);
    gtk_window_set_default_size(GTK_WINDOW(c->dialog), 460, -1);
    add_class(c->dialog, "rockcat");
    GtkWidget *area = gtk_dialog_get_content_area(GTK_DIALOG(c->dialog));
    gtk_container_set_border_width(GTK_CONTAINER(area), 16);
    gtk_box_set_spacing(GTK_BOX(area), 12);
    gtk_box_pack_start(GTK_BOX(area), title_label("X-CELERATOR PADDLE"), FALSE, FALSE, 0);
    c->text = label("The mouse learns where the paddle rests and how far it goes up and down. Press START and do what it "
                    "says here, three steps of a few seconds. The paddle does nothing else meanwhile.");
    gtk_label_set_line_wrap(GTK_LABEL(c->text), TRUE);
    gtk_box_pack_start(GTK_BOX(area), c->text, FALSE, FALSE, 0);
    c->progress = gtk_progress_bar_new();
    gtk_box_pack_start(GTK_BOX(area), c->progress, FALSE, FALSE, 0);
    // where the paddle is right now, so one sees the mouse listening
    c->where = gtk_level_bar_new_for_interval(0, 255);
    gtk_widget_set_tooltip_text(c->where, "Where the paddle is right now");
    gtk_box_pack_start(GTK_BOX(area), c->where, FALSE, FALSE, 0);
    GtkWidget *bb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    c->start = gtk_button_new_with_label("START");
    add_class(c->start, "suggested-action");
    c->save = gtk_button_new_with_label("SAVE");
    gtk_widget_set_sensitive(c->save, FALSE);
    gtk_box_pack_start(GTK_BOX(bb), c->start, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(bb), c->save, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(area), bb, FALSE, FALSE, 0);
    g_signal_connect(c->start, "clicked", G_CALLBACK(on_paddle_start), c);
    g_signal_connect(c->save, "clicked", G_CALLBACK(on_paddle_save), c);
    g_signal_connect(c->dialog, "destroy", G_CALLBACK(on_paddle_destroy), c);
    gtk_widget_show_all(c->dialog);
}

// all of these are kept on the pc, and whoever uses them looks again by itself
static void on_tuning(GtkRange *r, gpointer data)
{
    auto *s = static_cast<app_state *>(data);
    const int which = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(r), "tuning"));
    if (s->dev)
        rockcat_tuning_set(s->info.product_id, static_cast<rockcat_tuning>(which), static_cast<int>(gtk_range_get_value(r)));
}

static gchar *on_tuning_text(GtkScale *, gdouble v, gpointer unit)
{
    const int n = static_cast<int>(v);
    // (only the ones in seconds have a never)
    return n || std::strcmp(static_cast<const char *>(unit), "s") ? g_strdup_printf("%d %s", n, static_cast<const char *>(unit)) : g_strdup("never");
}

static GtkWidget *tuning_panel(app_state *s)
{
    static const struct { rockcat_tuning which; const char *name, *unit, *hint; } rows[] = {
        {ROCKCAT_TUNING_FPS, "ENGINE FRAMES", "fps", "More is smoother, if the device keeps up"},
        {ROCKCAT_TUNING_PROFILE_CHECK, "PROFILE CHECK", "s", "How often the engine asks which profile is active while it draws. With never, a switch on the device may go unnoticed"},
        {ROCKCAT_TUNING_SIGNAL_CHECK, "SIGNAL CHECK", "s", "How often the settings page asks for the signal while its open"},
        {ROCKCAT_TUNING_FRAME_GAP, "GAP AFTER A FRAME", "ms", "How long the dongle gets left alone after a frame. Below 5 it starts refusing things"},
    };
    GtkWidget *grid = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(grid), 12);
    gtk_grid_set_row_spacing(GTK_GRID(grid), 4);
    int line = 0;
    for (const auto &t : rows) {
        int v = 0, min = 0, max = 0, factory = 0;
        if (rockcat_tuning_get(s->info.product_id, t.which, &v, &min, &max, &factory) != ROCKCAT_OK)
            continue;
        GtkWidget *w = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, min, max, 1);
        gtk_widget_set_hexpand(w, TRUE);
        // the mark is where it starts out
        gtk_scale_add_mark(GTK_SCALE(w), factory, GTK_POS_BOTTOM, nullptr);
        gtk_range_set_value(GTK_RANGE(w), v);
        g_object_set_data(G_OBJECT(w), "rc-no-autoapply", GINT_TO_POINTER(1));
        g_object_set_data(G_OBJECT(w), "tuning", GINT_TO_POINTER(static_cast<int>(t.which)));
        g_signal_connect(w, "format-value", G_CALLBACK(on_tuning_text), const_cast<char *>(t.unit));
        g_signal_connect(w, "value-changed", G_CALLBACK(on_tuning), s);
        const bool mute = t.which == ROCKCAT_TUNING_FPS && s->info.product_id == 0x3a56;
        GtkWidget *h = label(mute ? "More is smoother, but the mute button only gets through between two frames. Up to 25 it reacts right away, "
                                    "faster than that it can get slow or stop working while the pc draws"
                                  : t.hint, "rc-hint");
        gtk_label_set_line_wrap(GTK_LABEL(h), TRUE);
        gtk_label_set_xalign(GTK_LABEL(h), 0);
        gtk_grid_attach(GTK_GRID(grid), label(t.name), 0, line, 1, 1);
        gtk_grid_attach(GTK_GRID(grid), w, 1, line++, 1, 1);
        gtk_grid_attach(GTK_GRID(grid), h, 1, line++, 1, 1);
    }
    return box_panel("ENGINE AND POLLING (all profiles, right away)", grid);
}

GtkWidget *build_advanced_page(app_state *s)
{
    const rockcat_caps *caps = s->caps;
    GtkWidget *page = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(page), 14);
    gtk_grid_set_row_spacing(GTK_GRID(page), 14);
    gtk_container_set_border_width(GTK_CONTAINER(page), 16);
    // small boxes two in a row, in the order they come. the wide ones go underneath
    gtk_grid_set_column_homogeneous(GTK_GRID(page), TRUE);
    int small = 0;
    GtkWidget *last = nullptr;
    auto place = [&](GtkWidget *panel) {
        gtk_widget_set_hexpand(panel, TRUE);
        gtk_grid_attach(GTK_GRID(page), panel, small % 2, small / 2, 1, 1);
        last = panel;
        ++small;
    };

    if (has_setting(s, ROCKCAT_SET_ANGLE_SNAPPING)) {
        GtkWidget *ab = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
        s->angle_snapping = gtk_switch_new();
        gtk_box_pack_start(GTK_BOX(ab), s->angle_snapping, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(ab), label("Straighten nearly horizontal / vertical movements", "rc-hint"), FALSE, FALSE, 0);
        place(box_panel("ANGLE SNAPPING", ab));
    }
    if (has_setting(s, ROCKCAT_SET_DEBOUNCE_MS)) {
        GtkWidget *db = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
        s->debounce = gtk_spin_button_new_with_range(0, 30, 1);
        gtk_box_pack_start(GTK_BOX(db), s->debounce, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(db), label("ms  (factory: 8)", "rc-hint"), FALSE, FALSE, 0);
        place(box_panel("DEBOUNCE TIME", db));
    }
    if (s->device_ints[ROCKCAT_DEVICE_CLICK_DEBOUNCE] >= 0) {
        GtkWidget *db = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
        static const char *const ms[] = {"0 ms", "1 ms", "2 ms", "3 ms", "4 ms", "5 ms", "6 ms", "7 ms", "8 ms", "9 ms", "10 ms"};
        static const int at[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
        GtkWidget *h = label("For left and right click, factory: 10. Too low and one click becomes two. Counts for all profiles, and right away.", "rc-hint");
        gtk_label_set_line_wrap(GTK_LABEL(h), TRUE);
        gtk_label_set_xalign(GTK_LABEL(h), 0);
        gtk_box_pack_start(GTK_BOX(db), device_choice(s, ROCKCAT_DEVICE_CLICK_DEBOUNCE, ms, at, 11), FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(db), h, TRUE, TRUE, 0);
        place(box_panel("DEBOUNCE TIME", db));
    }
    if (has_setting(s, ROCKCAT_SET_LEFT_HANDED)) {
        GtkWidget *lb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
        s->left_handed = gtk_switch_new();
        gtk_box_pack_start(GTK_BOX(lb), s->left_handed, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(lb), label("Swap what the mouse takes for its left and right side", "rc-hint"), FALSE, FALSE, 0);
        place(box_panel("LEFT HANDED", lb));
    }
    // one box alone in its row takes the whole row instead of leaving half of it empty
    if (small % 2 == 1 && last)
        gtk_container_child_set(GTK_CONTAINER(page), last, "width", 2, nullptr);
    int row = (small + 1) / 2;
    if (caps->software_effects)
        gtk_grid_attach(GTK_GRID(page), tuning_panel(s), 0, row++, 2, 1);

    if (caps->features & ROCKCAT_HAS_CALIBRATION) {
        GtkWidget *cb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
        s->calib_button = gtk_button_new_with_label("CALIBRATE SENSOR…");
        g_signal_connect(s->calib_button, "clicked", G_CALLBACK(on_calibrate), s);
        s->tdcu_label = label("", "rc-hint");
        gtk_box_pack_start(GTK_BOX(cb), s->calib_button, FALSE, FALSE, 0);
        if (caps->features & ROCKCAT_HAS_CALIBRATION_OFF) {
            s->calib_off = gtk_button_new_with_label("BACK TO FACTORY");
            gtk_widget_set_tooltip_text(s->calib_off, "Forget the calibration, the sensor tracks the way it came from the factory");
            g_signal_connect(s->calib_off, "clicked", G_CALLBACK(on_calib_off), s);
            // only there while there is a calibration to forget (update_tdcu_label)
            gtk_widget_set_no_show_all(s->calib_off, TRUE);
            gtk_box_pack_start(GTK_BOX(cb), s->calib_off, FALSE, FALSE, 0);
        }
        gtk_box_pack_start(GTK_BOX(cb), s->tdcu_label, FALSE, FALSE, 0);
        gtk_grid_attach(GTK_GRID(page), box_panel(caps->features & ROCKCAT_HAS_LIFT_OFF ? "SENSOR CALIBRATION (TCU)" : "SENSOR CALIBRATION (TDCU)", cb), 0, row++, 2, 1);
    }
    if (caps->features & ROCKCAT_HAS_LIFT_OFF) {
        GtkWidget *lb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
        s->lift_off = gtk_combo_box_text_new();
        const char *levels[] = {"Off", "Extra low", "Low", "Normal"};
        for (int i = 0; i < 4; ++i) {
            if (!(s->lift_off_levels >> i & 1))
                continue;
            char id[4];
            std::snprintf(id, sizeof id, "%d", i);
            gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(s->lift_off), id, levels[i]);
        }
        // the mouse keeps it for every profile, its no change to the profile being edited
        g_object_set_data(G_OBJECT(s->lift_off), "rc-no-autoapply", GINT_TO_POINTER(1));
        g_signal_connect(s->lift_off, "changed", G_CALLBACK(on_lift_off_changed), s);
        gtk_box_pack_start(GTK_BOX(lb), s->lift_off, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(lb), label("How high the mouse can be lifted before the sensor stops tracking. "
                                              "Set by the mouse for all profiles, right away.", "rc-hint"),
                           FALSE, FALSE, 0);
        gtk_grid_attach(GTK_GRID(page), box_panel("LIFT-OFF DISTANCE (DCU)", lb), 0, row++, 2, 1);
    }
    if (caps->features & ROCKCAT_HAS_PADDLE) {
        GtkWidget *pb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
        GtkWidget *go = gtk_button_new_with_label("CALIBRATE PADDLE…");
        g_signal_connect(go, "clicked", G_CALLBACK(on_paddle_calibrate), s);
        gtk_box_pack_start(GTK_BOX(pb), go, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(pb), label("Teaches the mouse where the thumb paddle rests and how far it goes. "
                                              "Worth doing when the paddle drifts or does not reach its ends.", "rc-hint"),
                           FALSE, FALSE, 0);
        gtk_grid_attach(GTK_GRID(page), box_panel("PADDLE (X-CELERATOR)", pb), 0, row++, 2, 1);
    }

    s->raw_view = gtk_text_view_new();
    gtk_text_view_set_editable(GTK_TEXT_VIEW(s->raw_view), FALSE);
    gtk_text_view_set_monospace(GTK_TEXT_VIEW(s->raw_view), TRUE);
    gtk_widget_set_hexpand(s->raw_view, TRUE);
    // on the Kone this always was the settings report with the buttons behind it and the title said only half of that
    gtk_grid_attach(GTK_GRID(page), box_panel(is_kone(s) ? "RAW SETTINGS REPORT 0x06 (as last read)" : "RAW PROFILE (as last read)", s->raw_view), 0, row++, 2, 1);
    return page;
}

} // namespace gui
