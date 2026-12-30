// finding the device, reading and writing profiles, hotplug, and the buttons in the footer that do those things

#include "app.h"

#include <memory>

namespace gui {

// what a read of one profile came back with. frees the profile unless somebody took it, also when the outcome got thrown away
struct read_result {
    rockcat_profile *profile = nullptr;
    int r = ROCKCAT_OK;
    ~read_result() { rockcat_profile_free(profile); }
};

// a keyboard that some tool left in "the pc sets the lights" mode stays dark (or stuck on the last frame) through profile
// switches and applies, until somebody tells it to show its own profile again. the window does that whenever it reads or
// writes one, so opening the gui is always enough to get the lights back. not for devices the lighting engine draws on,
// those are the engines to manage
void lights_to_profile(app_state *s)
{
    if (!s->dev || !s->caps || is_kone(s) || !(s->caps->features & ROCKCAT_HAS_DIRECT_LIGHT))
        return;
    // with an engine on this keyboard its the engines call: it looks at the active profile again and either takes the
    // leds (wave, ripple, heatmap) or hands them back. without one we hand them back ourselves
    if (rockcat_engine *engine = keyboard_engine(s)) {
        rockcat_engine_reload(engine);
    } else {
        rockcat_device *dev = s->dev;
        device_job(s, [dev] { rockcat_direct_end(dev); }, {}, false);
    }
}

// the engine of the keyboard that is showing, nullptr if it has none
rockcat_engine *keyboard_engine(app_state *s)
{
    auto it = s->kb_engines.find(s->info.path);
    return it == s->kb_engines.end() ? nullptr : it->second;
}

// the dongle is there and its mouse isnt. nothing anybody has to do but move it, after_scan keeps asking
static void wait_for_mouse(app_state *s)
{
    s->asleep = true;
    set_status(s, "The mouse is off or asleep, move it and it loads on its own", "error");
}

// puts what was read into the widgets
void show_profile(app_state *s)
{
    s->asleep = false;
    lights_to_profile(s);
    s->loaded = true;
    fill(s);
    update_tdcu_label(s);
    char msg[96];
    std::snprintf(msg, sizeof msg, "Connected, editing profile %d", s->edit_profile + 1);
    set_status(s, msg, "connected");
}

void load_profile(app_state *s, bool keep_edits)
{
    if (!s->dev)
        return;
    rockcat_device *dev = s->dev;
    const int gen = s->dev_gen, index = s->edit_profile;
    auto res = std::make_shared<read_result>();
    device_job(s, [dev, index, res] { res->r = rockcat_profile_read(dev, index, &res->profile); },
               [s, gen, index, res, keep_edits] {
                   // another device or another profile by now, this one is nobodys business any more
                   if (gen != s->dev_gen || index != s->edit_profile)
                       return;
                   if (res->r != ROCKCAT_OK) {
                       if (res->r == ROCKCAT_ERR_IO)
                           disconnect(s, "Device disconnected");
                       else if (res->r == ROCKCAT_ERR_ASLEEP && !(keep_edits && s->dirty))
                           wait_for_mouse(s);
                       else
                           report_error(s, "Reading profile failed", res->r);
                       return;
                   }
                   if (keep_edits && s->dirty)
                       return;
                   rockcat_profile_free(s->profile);
                   s->profile = res->profile;
                   res->profile = nullptr;
                   show_profile(s);
                   s->dirty = false;
                   update_profile_buttons(s);
               });
}

// the picture next to the device name. comes out of the asset folder the build was pointed at, a device nobody added a picture for simply gets none
void show_device_icon(app_state *s, int pid)
{
    char path[96];
    std::snprintf(path, sizeof path, "/org/rockcat/swarm/assets/devices/%04x", art_pid(pid));
    GdkPixbuf *pix = pid < 0 ? nullptr : asset_pixbuf(path, 56, 56);
    gtk_image_set_from_pixbuf(GTK_IMAGE(s->device_icon), pix);
    gtk_widget_set_visible(s->device_icon, pix != nullptr);
    if (pix)
        g_object_unref(pix);
}

static void show_active_tab(app_state *s);

// everything connecting finds out on the thread of the device, for the gui thread to put on screen
struct connect_result {
    rockcat_device *dev = nullptr;
    int r = ROCKCAT_OK, read = ROCKCAT_OK;
    rockcat_device_info info{};
    const rockcat_caps *caps = nullptr;
    std::string firmware;
    int weight = -1;
    int battery = -1, charging = 0, energy_saving = -1, signal = -1;
    int device_ints[ROCKCAT_DEVICE_SETTING_COUNT] = {};
    unsigned lift_off_levels = 0;
    bool has_dongle = false;
    int active = 0, edit = 0;
    rockcat_profile *profile = nullptr;
    ~connect_result() { rockcat_profile_free(profile); }
};

// lets go of a device on its own thread, after whatever it still had to do there
static void close_later(app_state *s, rockcat_device *dev)
{
    rockcat_device_info info{};
    if (dev && rockcat_get_info(dev, &info) == ROCKCAT_OK)
        device_job_at(s, info.path, [dev] { rockcat_close(dev); }, {}, false);
}

// a device that takes its time (a keyboard in the middle of saving needs seconds): the window says so, or it looks like it hangs.
// everything else in it goes on working
static gboolean on_slow_answer(gpointer data)
{
    auto *s = static_cast<app_state *>(data);
    s->slow_source = 0;
    if (!s->connecting || s->dev)
        return G_SOURCE_REMOVE;
    s->slow_shown = true;
    s->caps = nullptr;
    std::memset(&s->info, 0, sizeof s->info);
    // who it is we know already, thats from looking for devices
    gtk_label_set_text(GTK_LABEL(s->device_label), "ONE MOMENT");
    show_device_icon(s, -1);
    for (const rockcat_device_info &d : s->devices)
        if (s->connecting_path == d.path) {
            gtk_label_set_text(GTK_LABEL(s->device_label), d.name);
            show_device_icon(s, d.product_id);
        }
    build_pages(s);
    set_controls_sensitive(s, false);
    set_status(s, "Waiting for the device to answer...", nullptr);
    return G_SOURCE_REMOVE;
}

void connect_device(app_state *s)
{
    if (s->dev || s->connecting)
        return;
    // nobody looked yet. comes back here once thats done
    if (!s->scanned) {
        refresh_device_list(s);
        return;
    }
    // the one that was picked in the list if its still there, else whatever comes first
    const rockcat_device_info *pick = s->devices.empty() ? nullptr : &s->devices[0];
    for (const rockcat_device_info &d : s->devices)
        if (s->want_path == d.path)
            pick = &d;
    if (!pick) {
        gtk_label_set_text(GTK_LABEL(s->device_label), "NO DEVICE");
        set_status(s, "Plug in a ROCCAT device (rockcat-cli list says which ones work)", nullptr);
        set_controls_sensitive(s, false);
        return;
    }
    s->connecting = true;
    s->connecting_path = pick->path;
    if (s->slow_source)
        g_source_remove(s->slow_source);
    s->slow_source = g_timeout_add(400, on_slow_answer, s);
    s->unsupported_pid = 0;
    s->unsupported_path.clear();
    const int seq = ++s->connect_seq;
    const std::string path = pick->path;
    const int want_profile = s->want_profile;
    auto res = std::make_shared<connect_result>();
    show_active_tab(s);
    device_job_at(s, path, [path, want_profile, res] {
        // to see what a slow one looks like: how many ms, or valo=6000 for only that one
        if (const char *slow = std::getenv("ROCKCAT_SIM_SLOW")) {
            const char *ms = std::strchr(slow, '=');
            if (!ms || path == "sim:" + std::string(slow, ms))
                g_usleep(static_cast<gulong>(std::max(0, std::atoi(ms ? ms + 1 : slow))) * 1000);
        }
        const int r = rockcat_open(path.c_str(), &res->dev);
        res->r = r;
        if (r != ROCKCAT_OK) {
            res->dev = nullptr;
            return;
        }
        rockcat_get_info(res->dev, &res->info);
        res->caps = rockcat_get_caps(res->dev);
        char fw[16] = "";
        // some never say (the Lua), then the buffer would show whatever was lying around
        if (rockcat_get_firmware_version(res->dev, fw, sizeof fw) != ROCKCAT_OK)
            std::snprintf(fw, sizeof fw, "unknown");
        res->firmware = fw;
        int grams = 0;
        if (rockcat_get_weight(res->dev, &grams) == ROCKCAT_OK)
            res->weight = grams;
        int percent = 0;
        if (rockcat_get_battery(res->dev, &percent, &res->charging) == ROCKCAT_OK)
            res->battery = percent;
        int saving = 0;
        if (rockcat_get_energy_saving(res->dev, &saving) == ROCKCAT_OK)
            res->energy_saving = saving;
        for (int i = 0; i < ROCKCAT_DEVICE_SETTING_COUNT; ++i)
            if (rockcat_device_get_int(res->dev, static_cast<rockcat_device_setting>(i), &res->device_ints[i]) != ROCKCAT_OK)
                res->device_ints[i] = -1;
        res->lift_off_levels = rockcat_lift_off_levels(res->dev);
        const int heard = rockcat_get_signal(res->dev, &res->signal);
        res->has_dongle = heard != ROCKCAT_ERR_UNSUPPORTED;
        if (heard != ROCKCAT_OK)
            res->signal = -1;
        const int profiles = res->caps ? std::max(0, std::min(N_PROFILES, res->caps->profile_count)) : N_PROFILES;
        uint8_t active = 0;
        if (rockcat_get_active_profile(res->dev, &active, nullptr) == ROCKCAT_OK && active < profiles)
            res->active = active;
        res->edit = want_profile >= 0 && want_profile < profiles ? want_profile : res->active;
        // a device we know by name only has no profile to read
        if (res->caps && res->caps->profile_count == 0)
            return;
        res->read = rockcat_profile_read(res->dev, res->edit, &res->profile);
    }, [s, seq, res] {
        // somebody closed it or picked another device while this was on its way
        if (seq != s->connect_seq) {
            close_later(s, res->dev);
            return;
        }
        s->connecting = false;
        if (s->slow_source)
            g_source_remove(s->slow_source);
        s->slow_source = 0;
        const bool waited = s->slow_shown;
        s->slow_shown = false;
        if (res->r != ROCKCAT_OK) {
            // the next try goes to the first one there is
            s->want_path.clear();
            show_active_tab(s);
            if (waited)
                build_pages(s);
            gtk_label_set_text(GTK_LABEL(s->device_label), "NO DEVICE");
            set_status(s, res->r == ROCKCAT_ERR_NO_DEVICE ? "Plug in a ROCCAT device (rockcat-cli list says which ones work)"
                                                          : rockcat_strerror(res->r),
                       res->r == ROCKCAT_ERR_NO_DEVICE ? nullptr : "error");
            set_controls_sensitive(s, false);
            return;
        }
        s->dev = res->dev;
        ++s->dev_gen;
        s->info = res->info;
        s->caps = res->caps;
        view_free(s->view);
        s->view = view_load(s->info.product_id);
        side_panel_free(s->side);
        s->side = side_panel_load(s->info.product_id);
        keyboard_free(s->kb);
        s->kb = nullptr;
        keyboard_load(s);
        s->firmware = res->firmware;
        s->weight_grams = res->weight;
        s->battery = res->battery;
        s->energy_saving = res->energy_saving;
        std::copy(std::begin(res->device_ints), std::end(res->device_ints), s->device_ints);
        s->lift_off_levels = res->lift_off_levels;
        s->signal = res->signal;
        s->has_dongle = res->has_dongle;
        s->charging = res->charging != 0;
        char title[128];
        std::snprintf(title, sizeof title, "%s   |   FW %s", s->info.name, s->firmware.c_str());
        gtk_label_set_text(GTK_LABEL(s->device_label), title);
        show_device_icon(s, s->info.product_id);
        s->active_profile = res->active;
        s->edit_profile = res->edit;
        s->want_profile = -1;
        refresh_device_list(s);
        gtk_widget_set_visible(s->activate_button, n_profiles(s) > 1);
        // a device we know by name only: its picture and what we know about it, no profile to read, nothing to send
        if (s->caps && s->caps->profile_count == 0) {
            rockcat_profile_free(s->profile);
            s->profile = nullptr;
            s->loaded = false;
            build_pages(s);
            update_profile_buttons(s);
            set_controls_sensitive(s, false);
            set_status(s, "Known by name only, rockcat cant talk to this one yet", nullptr);
            return;
        }
        if (res->read != ROCKCAT_OK) {
            if (res->read == ROCKCAT_ERR_IO)
                disconnect(s, "Device disconnected");
            else if (res->read == ROCKCAT_ERR_ASLEEP) {
                // only the pages that do without a profile: the box with the pair button is on one of them
                rockcat_profile_free(s->profile);
                s->profile = nullptr;
                s->loaded = false;
                build_pages(s);
                update_profile_buttons(s);
                wait_for_mouse(s);
            } else {
                if (waited)
                    build_pages(s);
                report_error(s, "Reading profile failed", res->read);
            }
            // the pages still there are from whatever was on screen before
            if (s->dev)
                set_controls_sensitive(s, false);
            return;
        }
        // the pages get built from what this device has, and some of that only the profile can say. so: read first, build, then fill
        rockcat_profile_free(s->profile);
        s->profile = res->profile;
        res->profile = nullptr;
        build_pages(s);
        update_profile_buttons(s);
        set_controls_sensitive(s, true);
        show_profile(s);
    });
}

// lets go of the device without calling it an error, for switching to another one
void close_device(app_state *s)
{
    s->asleep = s->asleep_asked = s->signal_asking = s->bt_asking = false; // (their answers find another dev_gen)
    close_later(s, s->dev);
    s->dev = nullptr;
    ++s->dev_gen;
    // a connect still on its way is for whatever was wanted before
    ++s->connect_seq;
    s->connecting = false;
    rockcat_profile_free(s->profile);
    s->profile = nullptr;
    s->loaded = false;
}

// one of the device tabs got clicked. tabs work like the profile buttons: exactly one is down
void on_device_tab(GtkToggleButton *tab, gpointer data)
{
    auto *s = static_cast<app_state *>(data);
    if (s->updating)
        return;
    const char *path = static_cast<const char *>(g_object_get_data(G_OBJECT(tab), "path"));
    const bool current = path && (s->dev ? std::strcmp(path, s->info.path) == 0 : s->connecting && s->connecting_path == path);
    if (!gtk_toggle_button_get_active(tab)) {
        // clicking the one that is showing doesnt switch it off
        if (current) {
            s->updating = true;
            gtk_toggle_button_set_active(tab, TRUE);
            s->updating = false;
        }
        return;
    }
    if (!path || current || (s->unsupported_pid && s->unsupported_path == path))
        return;
    // whatever was changed and not applied on the other device is gone, same as when switching profiles
    close_device(s);
    if (std::strncmp(path, "unsupported:", 12) == 0) {
        show_unsupported(s, path);
        return;
    }
    s->unsupported_pid = 0;
    s->unsupported_path.clear();
    s->want_path = path;
    connect_device(s);
}

// a ROCCAT device the library doesnt know yet: its tab shows that it was found, with its picture if we have one, and
// nothing gets sent to it
void show_unsupported(app_state *s, const char *path)
{
    unsigned pid = 0;
    char name[128] = "";
    std::sscanf(path, "unsupported:%x:%127[^\n]", &pid, name);
    s->unsupported_pid = static_cast<int>(pid);
    s->unsupported_path = path;
    s->unsupported_name = name;
    s->caps = nullptr;
    std::memset(&s->info, 0, sizeof s->info);
    gtk_label_set_text(GTK_LABEL(s->device_label), name);
    show_device_icon(s, static_cast<int>(pid));
    build_pages(s);
    set_controls_sensitive(s, false);
    set_status(s, "Found, but rockcat cant talk to this one yet", nullptr);
    refresh_device_list(s);
}

// what is plugged in, as a row of tabs under the header. with one device there is nothing to choose and the row stays away
// the tab of the device on screen has to be visible in the bar even when the device got picked from the tray. waits for an idle
// because a fresh tab has no size yet and an adjustment cant clamp to nothing
static gboolean scroll_tab_into_view(gpointer data)
{
    GtkWidget *tab = GTK_WIDGET(data);
    GtkWidget *scroll = gtk_widget_get_ancestor(tab, GTK_TYPE_SCROLLED_WINDOW);
    if (scroll && gtk_widget_get_mapped(tab)) {
        GtkAllocation a;
        gtk_widget_get_allocation(tab, &a);
        gtk_adjustment_clamp_page(gtk_scrolled_window_get_hadjustment(GTK_SCROLLED_WINDOW(scroll)), a.x, a.x + a.width);
    }
    g_object_unref(tab);
    return G_SOURCE_REMOVE;
}

// what a look for devices found
struct scan_result {
    rockcat_device_info infos[16], raw[48];
    int n = 0, m = 0;
};

static void show_device_list(app_state *s, const scan_result &found);
static void after_scan(app_state *s);

// looks for devices on a thread of its own and updates the tabs with it. the library only looks again when something in
// /dev changed, so this is cheap enough to do every two seconds
void refresh_device_list(app_state *s)
{
    if (s->scanning) {
        s->rescan = true;
        return;
    }
    s->scanning = true;
    auto res = std::make_shared<scan_result>();
    device_job_at(s, "", [res] {
        res->n = std::min(std::max(rockcat_enumerate(res->infos, 16), 0), 16);
        res->m = std::min(std::max(rockcat_enumerate_raw(res->raw, 48), 0), 48);
    }, [s, res] {
        s->scanning = false;
        const bool first = !s->scanned;
        s->scanned = true;
        s->devices.assign(res->infos, res->infos + res->n);
        show_device_list(s, *res);
        // (says so when theres nothing)
        if (first && s->listed.empty())
            connect_device(s);
        after_scan(s);
        if (s->rescan) {
            s->rescan = false;
            refresh_device_list(s);
        }
    }, false);
}

static void show_device_list(app_state *s, const scan_result &found)
{
    const rockcat_device_info *infos = found.infos;
    const int n = found.n;
    std::string now;
    for (int i = 0; i < n; ++i)
        now += std::string(infos[i].path) + "\n";
    // ROCCAT devices the library doesnt know yet get a tab too, so nobody wonders where their keyboard went. they show
    // up once per model (a device has several hidraw nodes and nothing to tell two of the same apart by)
    std::vector<std::pair<uint16_t, std::string>> unknown;
    {
        const rockcat_device_info *raw = found.raw;
        for (int i = 0; i < found.m; ++i) {
            uint16_t pid = 0;
            bool known = false;
            for (int k = 0; rockcat_model_at(k, &pid, nullptr, nullptr) == ROCKCAT_OK; ++k)
                known = known || pid == raw[i].product_id;
            if (known || std::strncmp(raw[i].path, "sim:", 4) == 0)
                continue;
            bool seen = false;
            for (const auto &u : unknown)
                seen = seen || u.first == raw[i].product_id;
            if (!seen) {
                char name[80];
                std::snprintf(name, sizeof name, "%s", raw[i].name[0] ? raw[i].name : "ROCCAT device");
                unknown.push_back({raw[i].product_id, name});
                char key[128];
                std::snprintf(key, sizeof key, "unsupported:%04x:%s\n", raw[i].product_id, name);
                now += key;
            }
        }
    }
    // every keyboard the pc can draw on, or has to play the macro keys of, gets its engine as soon as it shows up and loses it when it goes. a start that
    // fails (somebody else has it, the service or the cli) gets tried again on the next round
    for (int i = 0; i < n; ++i) {
        const rockcat_caps *caps = nullptr;
        uint16_t pid = 0;
        for (int m = 0; rockcat_model_at(m, &pid, nullptr, &caps) == ROCKCAT_OK; ++m)
            if (pid == infos[i].product_id)
                break;
        // (a Kone AIMO has the engine that was there first, s->engine)
        if (pid != infos[i].product_id || !caps || caps->carrier_effect == ROCKCAT_EFFECT_AIMO || !(caps->features & (ROCKCAT_HAS_DIRECT_LIGHT | ROCKCAT_HAS_HOST_KEYS)))
            continue;
        if (s->kb_engines.count(infos[i].path))
            continue;
        rockcat_engine *engine = nullptr;
        if (rockcat_engine_start(infos[i].path, ROCKCAT_ENGINE_AUTO, &engine) == ROCKCAT_OK)
            s->kb_engines[infos[i].path] = engine;
    }
    for (auto it = s->kb_engines.begin(); it != s->kb_engines.end();) {
        if (now.find(it->first + "\n") == std::string::npos) {
            // stopping waits for its thread, which may be giving the keyboard its lights back
            rockcat_engine *engine = it->second;
            device_job_at(s, it->first, [engine] { rockcat_engine_stop(engine); }, {}, false);
            it = s->kb_engines.erase(it);
        } else {
            ++it;
        }
    }
    if (now != s->listed) {
        s->updating = true;
        s->listed = now;
        GList *old = gtk_container_get_children(GTK_CONTAINER(s->device_bar));
        for (GList *c = old; c; c = c->next)
            gtk_widget_destroy(GTK_WIDGET(c->data));
        g_list_free(old);
        for (int i = 0; i < n; ++i) {
            GtkWidget *tab = gtk_toggle_button_new();
            add_class(tab, "rc-device-tab");
            GtkWidget *in = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
            char res[96];
            std::snprintf(res, sizeof res, "/org/rockcat/swarm/assets/devices/%04x", art_pid(infos[i].product_id));
            if (GdkPixbuf *pix = asset_pixbuf(res, 30, 30)) {
                gtk_box_pack_start(GTK_BOX(in), gtk_image_new_from_pixbuf(pix), FALSE, FALSE, 0);
                g_object_unref(pix);
            }
            // everything here is a ROCCAT, the tab doesnt have to say so every time
            const char *name = infos[i].name;
            if (std::strncmp(name, "ROCCAT ", 7) == 0)
                name += 7;
            gtk_box_pack_start(GTK_BOX(in), label(name), FALSE, FALSE, 0);
            gtk_container_add(GTK_CONTAINER(tab), in);
            g_object_set_data_full(G_OBJECT(tab), "path", g_strdup(infos[i].path), g_free);
            g_signal_connect(tab, "toggled", G_CALLBACK(on_device_tab), s);
            gtk_box_pack_start(GTK_BOX(s->device_bar), tab, FALSE, FALSE, 0);
            // (show_all on the bar itself does nothing, the bar is marked to stay out of show_all)
            gtk_widget_show_all(tab);
        }
        for (const auto &u : unknown) {
            GtkWidget *tab = gtk_toggle_button_new();
            add_class(tab, "rc-device-tab");
            GtkWidget *in = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
            char res[96];
            std::snprintf(res, sizeof res, "/org/rockcat/swarm/assets/devices/%04x", u.first);
            if (GdkPixbuf *pix = asset_pixbuf(res, 30, 30)) {
                gtk_box_pack_start(GTK_BOX(in), gtk_image_new_from_pixbuf(pix), FALSE, FALSE, 0);
                g_object_unref(pix);
            }
            std::string name = u.second.rfind("ROCCAT ", 0) == 0 ? u.second.substr(7) : u.second;
            GtkWidget *l = label((name + " (not supported yet)").c_str());
            gtk_widget_set_opacity(l, 0.6);
            gtk_box_pack_start(GTK_BOX(in), l, FALSE, FALSE, 0);
            gtk_container_add(GTK_CONTAINER(tab), in);
            char path[128];
            std::snprintf(path, sizeof path, "unsupported:%04x:%s", u.first, u.second.c_str());
            g_object_set_data_full(G_OBJECT(tab), "path", g_strdup(path), g_free);
            g_signal_connect(tab, "toggled", G_CALLBACK(on_device_tab), s);
            gtk_box_pack_start(GTK_BOX(s->device_bar), tab, FALSE, FALSE, 0);
            gtk_widget_show_all(tab);
        }
        gtk_widget_set_visible(s->device_scroll, n + static_cast<int>(unknown.size()) > 1);
        s->updating = false;
    }
    show_active_tab(s);
}

// the tab of the device on screen, or of the one that is about to be, is down and the others arent
static void show_active_tab(app_state *s)
{
    const std::string at = s->dev ? s->info.path : s->unsupported_pid ? s->unsupported_path : s->connecting ? s->connecting_path : "";
    const bool was = s->updating;
    s->updating = true;
    GList *tabs = gtk_container_get_children(GTK_CONTAINER(s->device_bar));
    for (GList *c = tabs; c; c = c->next) {
        const char *path = static_cast<const char *>(g_object_get_data(G_OBJECT(c->data), "path"));
        const bool on = path && !at.empty() && at == path;
        if (on == (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(c->data)) != FALSE))
            continue;
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(c->data), on);
        if (on)
            g_idle_add(scroll_tab_into_view, g_object_ref(c->data));
    }
    g_list_free(tabs);
    s->updating = was;
}

void disconnect(app_state *s, const char *why)
{
    s->asleep = s->asleep_asked = s->signal_asking = s->bt_asking = false; // (their answers find another dev_gen)
    close_later(s, s->dev);
    s->dev = nullptr;
    ++s->dev_gen;
    ++s->connect_seq;
    s->connecting = false;
    rockcat_profile_free(s->profile);
    s->profile = nullptr;
    s->loaded = false;
    gtk_label_set_text(GTK_LABEL(s->device_label), "NO DEVICE");
    show_device_icon(s, -1);
    set_status(s, why, "error");
    set_controls_sensitive(s, false);
}

// back to how the window looks with nothing plugged in: no name, no picture, no pages of a device that isnt there
static void show_no_device(app_state *s)
{
    s->caps = nullptr;
    std::memset(&s->info, 0, sizeof s->info);
    view_free(s->view);
    s->view = nullptr;
    side_panel_free(s->side);
    s->side = nullptr;
    keyboard_free(s->kb);
    s->kb = nullptr;
    gtk_label_set_text(GTK_LABEL(s->device_label), "NO DEVICE");
    show_device_icon(s, -1);
    build_pages(s);
    set_controls_sensitive(s, false);
    set_status(s, "Plug in a ROCCAT device (rockcat-cli list says which ones work)", nullptr);
}

// after every look for devices: connects when there is something to connect to and nothing connected
static void after_scan(app_state *s)
{
    // the device on screen is not in the list any more: unplugged. while the window just sits there nothing gets read
    // or written, so no failing call says so, the list is the only one who knows
    if (s->dev && s->listed.find(std::string(s->info.path) + "\n") == std::string::npos) {
        disconnect(s, "Device disconnected");
        show_no_device(s);
    }
    // a tab of a device we cant talk to is showing on purpose, no s->dev is fine then. unless it got unplugged
    if (s->unsupported_pid) {
        if (s->listed.find(s->unsupported_path + "\n") != std::string::npos)
            return;
        s->unsupported_pid = 0;
        s->unsupported_path.clear();
        show_no_device(s);
    }
    if (!s->dev && !s->listed.empty())
        connect_device(s);
    if (s->dev && s->asleep && !s->asleep_asked) {
        s->asleep_asked = true;
        rockcat_device *dev = s->dev;
        const int gen = s->dev_gen;
        auto r = std::make_shared<int>(ROCKCAT_OK);
        device_job(s, [dev, r] { *r = rockcat_get_active_profile(dev, nullptr, nullptr); }, [s, gen, r] {
            if (gen != s->dev_gen)
                return;
            s->asleep_asked = false;
            if (!s->asleep || (*r != ROCKCAT_OK && *r != ROCKCAT_ERR_IO))
                return;
            // everything from the start, it couldnt say its firmware or battery either
            s->want_path = s->info.path;
            s->want_profile = s->edit_profile;
            close_device(s);
            connect_device(s);
        }, false);
    }
}

gboolean hotplug_tick(gpointer data)
{
    // runs for as long as the window lives and keeps the list of devices current
    refresh_device_list(static_cast<app_state *>(data));
    return G_SOURCE_CONTINUE;
}

// the macros typed into the text fields of the buttons page, by layer and input. an empty field keeps what is stored
struct typed_macro {
    int layer, input;
    rockcat_macro m;
};

static std::vector<typed_macro> text_macros(app_state *s)
{
    std::vector<typed_macro> out;
    for (int i = 0; i < static_cast<int>(s->buttons.size()); ++i) {
        if (combo_type(s->buttons[i].combo) != ROCKCAT_BT_MACRO)
            continue;
        const char *text = gtk_entry_get_text(GTK_ENTRY(s->buttons[i].text));
        if (!text || !*text)
            continue; // keep whatever macro is stored
        typed_macro t{i / n_inputs(s), i % n_inputs(s), {}};
        rockcat_macro &m = t.m;
        m.loop = 1;
        std::snprintf(m.set_name, sizeof m.set_name, "rockcat");
        std::snprintf(m.name, sizeof m.name, "button %d", i + 1);
        for (const char *p = text; *p && m.count + 4 <= ROCKCAT_MACRO_KEYSTROKES; ++p) {
            uint8_t usage = 0;
            bool shift = false;
            char ch = *p;
            if (ch >= 'a' && ch <= 'z') usage = static_cast<uint8_t>(0x04 + ch - 'a');
            else if (ch >= 'A' && ch <= 'Z') { usage = static_cast<uint8_t>(0x04 + ch - 'A'); shift = true; }
            else if (ch >= '1' && ch <= '9') usage = static_cast<uint8_t>(0x1e + ch - '1');
            else if (ch == '0') usage = 0x27;
            else if (ch == ' ') usage = 0x2c;
            else if (ch == '.') usage = 0x37;
            else if (ch == ',') usage = 0x36;
            else if (ch == '-') usage = 0x2d;
            else continue;
            if (shift) m.keys[m.count++] = {0xe1, ROCKCAT_KEY_PRESS, 20};
            m.keys[m.count++] = {usage, ROCKCAT_KEY_PRESS, 20};
            m.keys[m.count++] = {usage, ROCKCAT_KEY_RELEASE, 20};
            if (shift) m.keys[m.count++] = {0xe1, ROCKCAT_KEY_RELEASE, 20};
        }
        out.push_back(t);
    }
    return out;
}

struct write_result {
    rockcat_profile *copy = nullptr;
    int r = ROCKCAT_OK, macro = ROCKCAT_OK;
    ~write_result() { rockcat_profile_free(copy); }
};

void on_apply(GtkButton *b, gpointer data)
{
    auto *s = static_cast<app_state *>(data);
    if (!s->dev || !s->loaded || !s->profile)
        return;
    // (pressed, and not auto apply calling: somebody is there)
    if (b)
        s->auto_streak = 0;
    collect(s);
    set_status(s, "Writing to device...", nullptr);
    // its thread writes a copy: the screen can go on changing s->profile meanwhile
    auto res = std::make_shared<write_result>();
    res->copy = rockcat_profile_clone(s->profile);
    if (!res->copy)
        return;
    std::vector<typed_macro> macros = text_macros(s);
    rockcat_device *dev = s->dev;
    const int gen = s->dev_gen, index = s->edit_profile;
    // whats on screen is on its way. a profile switch right after this reads after the write, the jobs go in order
    s->dirty = false;
    update_profile_buttons(s);
    device_job(s, [dev, res, macros] {
        // settings and buttons first, the typed macros in a second go after that, same order this always had
        res->r = rockcat_profile_write(dev, res->copy);
        for (size_t i = 0; res->r == ROCKCAT_OK && i < macros.size() && res->macro == ROCKCAT_OK; ++i) {
            res->macro = rockcat_profile_set_macro(res->copy, macros[i].layer, macros[i].input, &macros[i].m);
            if (res->macro == ROCKCAT_OK)
                res->macro = rockcat_profile_write(dev, res->copy);
        }
    }, [s, gen, index, res] {
        if (gen != s->dev_gen)
            return;
        if (res->r != ROCKCAT_OK) {
            // still not on the device
            if (index == s->edit_profile) {
                s->dirty = true;
                update_profile_buttons(s);
            }
            if (res->r == ROCKCAT_ERR_IO)
                disconnect(s, "Device disconnected");
            else
                report_error(s, "Writing failed", res->r);
            return;
        }
        if (s->engine)
            rockcat_engine_reload(s->engine);
        if (res->macro != ROCKCAT_OK) {
            report_error(s, "Writing macro failed", res->macro);
        } else {
            char msg[64];
            std::snprintf(msg, sizeof msg, "Profile %d saved to the %s", index + 1, thing(s));
            set_status(s, msg, "connected");
        }
        // read back so the raw view and unknown bytes show what the device has. unless the screen changed meanwhile
        if (index == s->edit_profile)
            load_profile(s, true);
    });
}

void on_reload(GtkButton *, gpointer data)
{
    auto *s = static_cast<app_state *>(data);
    if (!s->dev)
        connect_device(s);
    else
        load_profile(s);
}

void on_activate_profile(GtkButton *, gpointer data)
{
    auto *s = static_cast<app_state *>(data);
    if (!s->dev)
        return;
    rockcat_device *dev = s->dev;
    const int gen = s->dev_gen, index = s->edit_profile;
    auto r = std::make_shared<int>(ROCKCAT_OK);
    device_job(s, [dev, index, r] { *r = rockcat_set_active_profile(dev, static_cast<uint8_t>(index)); }, [s, gen, index, r] {
        if (gen != s->dev_gen)
            return;
        if (*r != ROCKCAT_OK) {
            report_error(s, "Switching profile failed", *r);
            return;
        }
        s->active_profile = index;
        update_profile_buttons(s);
        if (s->engine)
            rockcat_engine_reload(s->engine);
        if (rockcat_engine *engine = keyboard_engine(s))
            rockcat_engine_reload(engine);
        char msg[64];
        std::snprintf(msg, sizeof msg, "Profile %d is now active", index + 1);
        set_status(s, msg, "connected");
    });
}

void on_profile_toggled(GtkToggleButton *b, gpointer data)
{
    auto *s = static_cast<app_state *>(data);
    if (s->updating)
        return;
    if (!gtk_toggle_button_get_active(b)) {
        // keep exactly one profile selected
        int idx = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(b), "profile"));
        if (idx == s->edit_profile) {
            s->updating = true;
            gtk_toggle_button_set_active(b, TRUE);
            s->updating = false;
        }
        return;
    }
    int want = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(b), "profile"));
    // changes that are not on the device yet get asked about first
    if (!settle_changes(s)) {
        s->updating = true;
        gtk_toggle_button_set_active(b, FALSE);
        s->updating = false;
        update_profile_buttons(s);
        return;
    }
    s->edit_profile = want;
    update_profile_buttons(s);
    load_profile(s);
}

} // namespace gui
