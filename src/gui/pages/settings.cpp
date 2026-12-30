// the Settings page: dpi levels and polling rate if the device has them, application preferences, about

#include "../app.h"

#include <memory>
#include <utility>

namespace gui {

void on_dpi_x_changed(GtkSpinButton *spin, gpointer data)
{
    auto *s = static_cast<app_state *>(data);
    if (s->updating || !s->dpi_lock || !gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(s->dpi_lock)))
        return;
    size_t idx = static_cast<size_t>(GPOINTER_TO_INT(g_object_get_data(G_OBJECT(spin), "level")));
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(s->dpi[idx].y), gtk_spin_button_get_value(spin));
}

void on_dpi_lock_toggled(GtkToggleButton *b, gpointer data)
{
    auto *s = static_cast<app_state *>(data);
    bool locked = gtk_toggle_button_get_active(b);
    for (auto &row : s->dpi) {
        if (!row.y)
            continue;
        gtk_widget_set_sensitive(row.y, !locked);
        if (locked && !s->updating)
            gtk_spin_button_set_value(GTK_SPIN_BUTTON(row.y), gtk_spin_button_get_value(GTK_SPIN_BUTTON(row.x)));
    }
}

// y follows x until it is given a slider of its own
void on_sens_split_toggled(GtkToggleButton *b, gpointer data)
{
    auto *s = static_cast<app_state *>(data);
    const bool split = gtk_toggle_button_get_active(b);
    gtk_widget_set_sensitive(s->sens_y, split);
    if (!split)
        gtk_range_set_value(GTK_RANGE(s->sens_y), gtk_range_get_value(GTK_RANGE(s->sens_x)));
}

void on_sens_x_changed(GtkRange *r, gpointer data)
{
    auto *s = static_cast<app_state *>(data);
    if (s->sens_split && !gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(s->sens_split)))
        gtk_range_set_value(GTK_RANGE(s->sens_y), gtk_range_get_value(r));
}

// the sensitivity multiplies what the sensor counts, so with anything but 0 the dpi above are not what the hand feels. easy
// to miss on a used mouse, the profiles in it keep what somebody else liked
void say_sensitivity(GtkWidget *, gpointer data)
{
    auto *s = static_cast<app_state *>(data);
    const double x = gtk_range_get_value(GTK_RANGE(s->sens_x)), y = gtk_range_get_value(GTK_RANGE(s->sens_y));
    const char *way = x == 0 && y == 0 ? "At 0 the pointer moves exactly as fast as the DPI above say."
                      : x <= 0 && y <= 0 ? "Below 0 the mouse throws away part of the movement: the pointer is slower than the DPI above say. 0 = as it comes."
                      : x >= 0 && y >= 0 ? "Above 0 the mouse multiplies the movement: the pointer is faster than the DPI above say. 0 = as it comes."
                                         : "X and Y go different ways: one is slower, the other faster than the DPI above say. 0 = as it comes.";
    gtk_label_set_text(GTK_LABEL(s->sens_hint), way);
}

GtkWidget *sensitivity_panel(app_state *s)
{
    GtkWidget *grid = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(grid), 10);
    gtk_grid_set_row_spacing(GTK_GRID(grid), 4);
    auto slider = [] {
        GtkWidget *w = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, -5, 5, 1);
        gtk_scale_set_value_pos(GTK_SCALE(w), GTK_POS_RIGHT);
        gtk_scale_add_mark(GTK_SCALE(w), 0, GTK_POS_BOTTOM, nullptr);
        gtk_widget_set_hexpand(w, TRUE);
        return w;
    };
    s->sens_x = slider();
    s->sens_y = slider();
    s->sens_split = gtk_check_button_new_with_label("Y on its own");
    gtk_widget_set_tooltip_text(s->sens_split, "Another sensitivity up and down than left and right");
    s->sens_hint = label("", "rc-hint");
    gtk_label_set_line_wrap(GTK_LABEL(s->sens_hint), TRUE);
    gtk_label_set_xalign(GTK_LABEL(s->sens_hint), 0);
    gtk_label_set_max_width_chars(GTK_LABEL(s->sens_hint), 50);
    gtk_grid_attach(GTK_GRID(grid), label("X", "rc-hint"), 0, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), s->sens_x, 1, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), label("Y", "rc-hint"), 0, 1, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), s->sens_y, 1, 1, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), s->sens_split, 1, 2, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), s->sens_hint, 0, 3, 2, 1);
    // before the auto-apply hooks see them, so y has moved along by the time the profile gets written
    g_signal_connect(s->sens_x, "value-changed", G_CALLBACK(on_sens_x_changed), s);
    g_signal_connect(s->sens_split, "toggled", G_CALLBACK(on_sens_split_toggled), s);
    for (GtkWidget *w : {s->sens_x, s->sens_y})
        g_signal_connect(w, "value-changed", G_CALLBACK(say_sensitivity), s);
    say_sensitivity(nullptr, s);
    return box_panel("SENSITIVITY", grid);
}

GtkWidget *dpi_spin(app_state *s)
{
    GtkWidget *sp = gtk_spin_button_new_with_range(s->caps->dpi_min, s->caps->dpi_max, s->caps->dpi_step);
    gtk_spin_button_set_snap_to_ticks(GTK_SPIN_BUTTON(sp), TRUE);
    gtk_spin_button_set_numeric(GTK_SPIN_BUTTON(sp), TRUE);
    gtk_entry_set_width_chars(GTK_ENTRY(sp), 6);
    // every level has its one value on such a mouse, the box is only there to say which
    if (s->caps->features & ROCKCAT_DPI_FIXED)
        gtk_widget_set_sensitive(sp, FALSE);
    return sp;
}

// who is connected: its picture and what it says about itself. also keeps the settings page from looking half empty
GtkWidget *device_panel(app_state *s)
{
    const rockcat_caps *caps = s->caps;
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 18);
    char res[96];
    std::snprintf(res, sizeof res, "/org/rockcat/swarm/assets/devices/%04x", art_pid(s->info.product_id));
    if (GdkPixbuf *pix = asset_pixbuf(res, 110, 110)) {
        GtkWidget *img = gtk_image_new_from_pixbuf(pix);
        gtk_widget_set_valign(img, GTK_ALIGN_START);
        gtk_box_pack_start(GTK_BOX(row), img, FALSE, FALSE, 0);
        g_object_unref(pix);
    }
    GtkWidget *grid = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(grid), 14);
    gtk_grid_set_row_spacing(GTK_GRID(grid), 4);
    int line = 0;
    auto fact = [&](const char *what, const std::string &value) {
        gtk_grid_attach(GTK_GRID(grid), label(what, "rc-hint"), 0, line, 1, 1);
        GtkWidget *v = label(value.c_str());
        gtk_label_set_selectable(GTK_LABEL(v), TRUE);
        gtk_label_set_line_wrap(GTK_LABEL(v), TRUE);
        gtk_label_set_xalign(GTK_LABEL(v), 0);
        gtk_label_set_max_width_chars(GTK_LABEL(v), 34);
        gtk_label_set_width_chars(GTK_LABEL(v), 12);
        gtk_grid_attach(GTK_GRID(grid), v, 1, line++, 1, 1);
    };
    char usb[32], text[96];
    std::snprintf(usb, sizeof usb, "%04x:%04x", s->info.vendor_id, s->info.product_id);
    fact("MODEL", s->info.name);
    fact("FIRMWARE", s->firmware.empty() ? "?" : s->firmware);
    fact(s->info.interface_number < 0 ? "BLUETOOTH ID" : "USB ID", usb);
    // a device known by name only has no numbers worth showing
    const bool known = caps->profile_count > 0;
    if (known) {
        if (caps->profile_count == 1)
            std::snprintf(text, sizeof text, "1 (the device keeps one setup)");
        else
            std::snprintf(text, sizeof text, "%d, number %d is active", caps->profile_count, s->active_profile + 1);
        fact("PROFILES", text);
    }
    if (!known) {
    } else if (is_keyboard(s)) {
        int ids[16], n = rockcat_keyboard_regions(caps, ids, 16), keys = 0;
        for (int i = 0; i < n && i < 16; ++i)
            keys = std::max(keys, rockcat_keyboard_keys(caps, ids[i], nullptr));
        if (caps->features & ROCKCAT_HAS_HOST_KEYS)
            std::snprintf(text, sizeof text, "%d, %d of them macro keys with %d layers", keys, caps->input_count, caps->layer_count);
        else if (caps->layer_count > 0)
            std::snprintf(text, sizeof text, "%d, on %d layers", keys, caps->layer_count);
        else // only its light is known
            std::snprintf(text, sizeof text, "%d", keys);
        if (keys > 0)
            fact("KEYS", text);
        if (caps->led_count == 0) // just a brightness (Valo)
            std::snprintf(text, sizeof text, "one colour, only the brightness can be set");
        else if (light_zones(s))
            std::snprintf(text, sizeof text, "%d, %s%s", caps->led_count, rockcat_keyboard_light_strips(caps) ? "strips under the keys" : "the keys are one of them",
                          caps->features & ROCKCAT_HAS_RGB ? ", any colour" : "");
        else
            std::snprintf(text, sizeof text, "one per key%s", caps->features & ROCKCAT_HAS_RGB ? ", any colour" : "");
        fact("LIGHTS", text);
    } else {
        if (caps->input_count > 0) {
            std::snprintf(text, sizeof text, "%d, on %d layers", caps->input_count, caps->layer_count);
            fact("BUTTONS", text);
        }
        std::snprintf(text, sizeof text, "%d%s", caps->led_count, caps->features & ROCKCAT_HAS_RGB ? ", any colour" : "");
        fact("LIGHTS", text);
        if (caps->features & ROCKCAT_HAS_DPI) {
            std::snprintf(text, sizeof text, "%d to %d dpi", caps->dpi_min, caps->dpi_max);
            fact("SENSOR", text);
        }
        if (s->weight_grams >= 0) {
            std::snprintf(text, sizeof text, s->weight_grams ? "%d g in the bottom" : "none in it", s->weight_grams);
            fact("WEIGHT", text);
        }
        if (s->battery >= 0) {
            std::snprintf(text, sizeof text, "%d %%%s", s->battery, s->charging ? ", charging" : "");
            fact("BATTERY", text);
        }
    }
    std::string can;
    for (auto &f : {std::pair<uint32_t, const char *>{ROCKCAT_HAS_MACROS, "macros"}, {ROCKCAT_HAS_EASYSHIFT, "Easy-Shift[+]"}, {ROCKCAT_HAS_LCD, "text on the LCD"},
                    {ROCKCAT_HAS_DIRECT_LIGHT, caps->features & ROCKCAT_DIRECT_ONE_COLOUR ? "light from the pc (one colour for the whole board)" : caps->features & ROCKCAT_DIRECT_PAIRS ? "lights from the pc (left and right)" : "lights from the pc"}, {ROCKCAT_HAS_CALIBRATION, "sensor calibration"}, {ROCKCAT_HAS_LIFT_OFF, "lift-off distance"},
                    {ROCKCAT_HAS_SENSITIVITY, "sensitivity"}, {ROCKCAT_HAS_PADDLE, "paddle calibration"},
                    {ROCKCAT_HAS_BLUETOOTH, "bluetooth"}})
        if (caps->features & f.first)
            can += (can.empty() ? "" : ", ") + std::string(f.second);
    if (!can.empty())
        fact("ALSO", can);
    // how much to trust what this program does with it
    std::snprintf(text, sizeof text, caps->tested == ROCKCAT_TESTED_HARDWARE ? "tried on a real one (firmware %s)"
                                     : caps->tested == ROCKCAT_TESTED_REPLAY ? "only tried against recordings (firmware %s)"
                                     : !known                                ? "known by name only%s"
                                                                             : "never tried on a real one%s", caps->tested_firmware);
    fact("SUPPORT", text);
    fact("CONNECTED AS", s->info.path);
    gtk_box_pack_start(GTK_BOX(row), grid, TRUE, TRUE, 0);
    return box_panel("DEVICE", row);
}

static void show_bluetooth(app_state *s)
{
    const char *text = s->bt_state == ROCKCAT_BLUETOOTH_CONNECTED ? "A phone is connected"
                       : s->bt_state == ROCKCAT_BLUETOOTH_PAIRING ? "Pairing: pick the keyboard in the bluetooth settings of the phone"
                       : s->bt_state == ROCKCAT_BLUETOOTH_IDLE    ? "No phone connected"
                                                                  : "Could not read the bluetooth state";
    gtk_label_set_text(GTK_LABEL(s->bt_label), text);
    gtk_button_set_label(GTK_BUTTON(s->bt_button), s->bt_state == ROCKCAT_BLUETOOTH_PAIRING ? "STOP PAIRING" : "PAIR A PHONE");
    gtk_widget_set_sensitive(s->bt_button, s->bt_state >= 0);
}

// asks the keyboard how its bluetooth is doing. runs off the half second tick, and only while somebody can see the answer
void update_bluetooth(app_state *s)
{
    if (!s->dev || !s->bt_label || s->bt_asking || !gtk_widget_get_mapped(s->bt_label))
        return;
    rockcat_device *dev = s->dev;
    const int gen = s->dev_gen;
    auto state = std::make_shared<int>(-1);
    s->bt_asking = true;
    device_job(s, [dev, state] {
        if (rockcat_bluetooth_get(dev, state.get()) != ROCKCAT_OK)
            *state = -1;
    }, [s, gen, state] {
        if (gen != s->dev_gen)
            return;
        s->bt_asking = false;
        if (!s->bt_label)
            return;
        s->bt_state = *state;
        show_bluetooth(s);
    }, false);
}

static void on_bluetooth_pair(GtkButton *, gpointer data)
{
    auto *s = static_cast<app_state *>(data);
    if (!s->dev)
        return;
    rockcat_device *dev = s->dev;
    const int on = s->bt_state != ROCKCAT_BLUETOOTH_PAIRING, gen = s->dev_gen;
    auto r = std::make_shared<int>(ROCKCAT_OK);
    device_job(s, [dev, on, r] { *r = rockcat_bluetooth_pair(dev, on); }, [s, gen, on, r] {
        if (gen != s->dev_gen)
            return;
        if (*r != ROCKCAT_OK)
            report_error(s, on ? "Start pairing" : "Stop pairing", *r);
        update_bluetooth(s);
    });
}

// the phone side of the Skeltr. pairing can be started from here, everything else is up to the four buttons at the top of the
// keyboard: the firmware does those by itself and takes no orders about them
static GtkWidget *bluetooth_panel(app_state *s)
{
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10), *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    s->bt_button = gtk_button_new_with_label("PAIR A PHONE");
    gtk_widget_set_sensitive(s->bt_button, FALSE);
    g_signal_connect(s->bt_button, "clicked", G_CALLBACK(on_bluetooth_pair), s);
    s->bt_label = label("...");
    gtk_label_set_line_wrap(GTK_LABEL(s->bt_label), TRUE);
    gtk_label_set_xalign(GTK_LABEL(s->bt_label), 0);
    gtk_box_pack_start(GTK_BOX(row), s->bt_button, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), s->bt_label, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    GtkWidget *grid = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(grid), 14);
    gtk_grid_set_row_spacing(GTK_GRID(grid), 6);
    const char *const buttons[][2] = {
        {"TOP LEFT, HANDSET", "Take a call or hang up. The headset goes to the phone and comes back after"},
        {"TOP LEFT, SOUND", "Headset on the phone or on the pc"},
        {"TOP RIGHT, KEYBOARD", "Type on the phone or on the pc. Hold it for two seconds to pair"},
        {"TOP RIGHT, LAST ONE", "Opens this window"},
    };
    int line = 0;
    for (auto &b : buttons) {
        GtkWidget *name = label(b[0], "rc-hint"), *what = label(b[1]);
        gtk_widget_set_valign(name, GTK_ALIGN_START);
        gtk_label_set_line_wrap(GTK_LABEL(what), TRUE);
        gtk_label_set_xalign(GTK_LABEL(what), 0);
        gtk_label_set_max_width_chars(GTK_LABEL(what), 60);
        gtk_grid_attach(GTK_GRID(grid), name, 0, line, 1, 1);
        gtk_grid_attach(GTK_GRID(grid), what, 1, line++, 1, 1);
    }
    gtk_box_pack_start(GTK_BOX(box), grid, FALSE, FALSE, 0);
    GtkWidget *hint = label("Bluetooth only carries the typing. For calls and sound the phone has to be plugged into the audio jack at the back of "
                            "the keyboard, and the headset into the keyboard.", "rc-hint");
    gtk_label_set_line_wrap(GTK_LABEL(hint), TRUE);
    gtk_label_set_xalign(GTK_LABEL(hint), 0);
    gtk_box_pack_start(GTK_BOX(box), hint, FALSE, FALSE, 0);
    return box_panel("PHONE (BLUETOOTH)", box);
}

// not part of any profile, so it doesnt wait for Save: the mouse has it as soon as its clicked
static void on_energy_saving(GtkToggleButton *b, gpointer data)
{
    auto *s = static_cast<app_state *>(data);
    const int on = gtk_toggle_button_get_active(b) ? 1 : 0;
    if (!s->dev || on == s->energy_saving)
        return;
    const int before = s->energy_saving;
    s->energy_saving = on;
    rockcat_device *dev = s->dev;
    const int gen = s->dev_gen;
    auto r = std::make_shared<int>(ROCKCAT_OK);
    // the page can be gone by the time the mouse has answered
    auto box = std::shared_ptr<GtkWidget>(GTK_WIDGET(g_object_ref(b)), [](GtkWidget *w) { g_object_unref(w); });
    device_job(s, [dev, on, r] { *r = rockcat_set_energy_saving(dev, on); }, [s, gen, r, on, before, box] {
        if (gen != s->dev_gen)
            return;
        if (*r == ROCKCAT_OK) {
            set_status(s, on ? "Energy saving is on" : "Energy saving is off", "connected");
            return;
        }
        s->energy_saving = before;
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(box.get()), before);
        report_error(s, "Switching energy saving failed", *r);
    });
}

// a control for one of the rockcat_device_setting, same idea as the switch above
// what a widget has to look like for that value. the locked keys are one number and a checkbox for each of them
static void show_device_int(GtkWidget *w, int value)
{
    if (GTK_IS_COMBO_BOX(w))
        gtk_combo_box_set_active_id(GTK_COMBO_BOX(w), std::to_string(value).c_str());
    else if (GTK_IS_RANGE(w))
        gtk_range_set_value(GTK_RANGE(w), value);
    else
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(w), (value & GPOINTER_TO_INT(g_object_get_data(G_OBJECT(w), "rc-bit"))) != 0);
}

static void set_device_int(app_state *s, GtkWidget *w, int now)
{
    const auto which = static_cast<rockcat_device_setting>(GPOINTER_TO_INT(g_object_get_data(G_OBJECT(w), "rc-which")));
    if (!s->dev || now == s->device_ints[which])
        return;
    const int before = s->device_ints[which];
    s->device_ints[which] = now;
    rockcat_device *dev = s->dev;
    const int gen = s->dev_gen;
    auto r = std::make_shared<int>(ROCKCAT_OK);
    auto box = std::shared_ptr<GtkWidget>(GTK_WIDGET(g_object_ref(w)), [](GtkWidget *held) { g_object_unref(held); });
    device_job(s, [dev, which, now, r] { *r = rockcat_device_set_int(dev, which, now); }, [s, gen, r, which, before, box] {
        if (gen != s->dev_gen)
            return;
        if (*r == ROCKCAT_OK) {
            set_status(s, is_keyboard(s) ? "The keyboard has it" : "The mouse has it", "connected");
            return;
        }
        s->device_ints[which] = before;
        show_device_int(box.get(), before);
        report_error(s, is_keyboard(s) ? "The keyboard didnt take that" : "The mouse didnt take that", *r);
    });
}

static void on_device_choice(GtkComboBox *b, gpointer data)
{
    if (const char *id = gtk_combo_box_get_active_id(b))
        set_device_int(static_cast<app_state *>(data), GTK_WIDGET(b), std::atoi(id));
}

static void on_device_bit(GtkToggleButton *b, gpointer data)
{
    auto *s = static_cast<app_state *>(data);
    const int which = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(b), "rc-which")), bit = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(b), "rc-bit"));
    const int now = s->device_ints[which];
    set_device_int(s, GTK_WIDGET(b), gtk_toggle_button_get_active(b) ? now | bit : now & ~bit);
}

GtkWidget *device_choice(app_state *s, rockcat_device_setting which, const char *const *names, const int *values, int count)
{
    GtkWidget *b = gtk_combo_box_text_new();
    for (int i = 0; i < count; ++i)
        gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(b), std::to_string(values[i]).c_str(), names[i]);
    gtk_combo_box_set_active_id(GTK_COMBO_BOX(b), std::to_string(s->device_ints[which]).c_str());
    g_object_set_data(G_OBJECT(b), "rc-which", GINT_TO_POINTER(which));
    g_object_set_data(G_OBJECT(b), "rc-no-autoapply", GINT_TO_POINTER(1));
    g_signal_connect(b, "changed", G_CALLBACK(on_device_choice), s);
    return b;
}

// a slider goes through everything between here and there, and every write is a save in the flash of the keyboard that takes 2 seconds.
// so it waits until nobody has moved it for a moment
static gboolean on_slider_rests(gpointer data)
{
    auto *w = static_cast<GtkWidget *>(data);
    g_object_steal_data(G_OBJECT(w), "rc-rest");
    set_device_int(static_cast<app_state *>(g_object_get_data(G_OBJECT(w), "rc-app")), w, static_cast<int>(gtk_range_get_value(GTK_RANGE(w)) + 0.5));
    return G_SOURCE_REMOVE;
}

static void on_slider_moved(GtkRange *b, gpointer)
{
    // (replacing the old one stops it, and so does the page going away)
    g_object_set_data_full(G_OBJECT(b), "rc-rest", GUINT_TO_POINTER(g_timeout_add(600, on_slider_rests, b)),
                           +[](gpointer id) { g_source_remove(GPOINTER_TO_UINT(id)); });
}

static GtkWidget *device_slider(app_state *s, rockcat_device_setting which, int max)
{
    GtkWidget *b = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, 0, max, 1);
    gtk_scale_set_value_pos(GTK_SCALE(b), GTK_POS_RIGHT);
    gtk_scale_set_digits(GTK_SCALE(b), 0);
    gtk_range_set_round_digits(GTK_RANGE(b), 0);
    for (int i = 0; i <= max; ++i)
        gtk_scale_add_mark(GTK_SCALE(b), i, GTK_POS_BOTTOM, nullptr);
    gtk_widget_set_size_request(b, 260, -1);
    show_device_int(b, s->device_ints[which]);
    g_object_set_data(G_OBJECT(b), "rc-which", GINT_TO_POINTER(which));
    g_object_set_data(G_OBJECT(b), "rc-app", s);
    g_object_set_data(G_OBJECT(b), "rc-no-autoapply", GINT_TO_POINTER(1));
    g_signal_connect(b, "format-value", G_CALLBACK(+[](GtkScale *, gdouble v, gpointer) { return v < 0.5 ? g_strdup("Off") : g_strdup_printf("%.0f", v); }), nullptr);
    g_signal_connect(b, "value-changed", G_CALLBACK(on_slider_moved), nullptr);
    return b;
}

// the bottom line of both boxes with what a keyboard keeps for itself and not in a profile (Valo)
static GtkWidget *board_hint()
{
    GtkWidget *h = label("Counts for all profiles, and right away. Takes about 2 seconds, the media keys pause for that long.", "rc-hint");
    gtk_label_set_line_wrap(GTK_LABEL(h), TRUE);
    gtk_label_set_xalign(GTK_LABEL(h), 0);
    return h;
}

static void board_row(GtkWidget *grid, int at, const char *what, GtkWidget *w)
{
    GtkWidget *l = label(what);
    gtk_label_set_xalign(GTK_LABEL(l), 0);
    gtk_grid_attach(GTK_GRID(grid), l, 0, at, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), w, 1, at, 1, 1);
}

static GtkWidget *board_grid()
{
    GtkWidget *grid = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(grid), 12);
    gtk_grid_set_row_spacing(GTK_GRID(grid), 8);
    return grid;
}

// the illumination tab of a board whose lights are a few device settings and nothing in a profile (Valo)
GtkWidget *build_board_light_page(app_state *s)
{
    GtkWidget *grid = board_grid();
    board_row(grid, 0, "Key brightness", device_slider(s, ROCKCAT_DEVICE_KEY_LIGHT, 5));
    board_row(grid, 1, "Logo brightness", device_slider(s, ROCKCAT_DEVICE_LOGO_LIGHT, 5));
    // tenths of a minute. whatever is set now is in the list too, however odd
    auto minutes = [&](rockcat_device_setting which) {
        std::vector<int> v = {5, 10, 20, 30, 50, 100, 150, 200, 250};
        if (std::find(v.begin(), v.end(), s->device_ints[which]) == v.end()) {
            v.push_back(s->device_ints[which]);
            std::sort(v.begin(), v.end());
        }
        std::vector<std::string> text;
        for (int t : v) {
            char b[32];
            std::snprintf(b, sizeof b, t % 10 ? "%.1f minutes" : t == 10 ? "%.0f minute" : "%.0f minutes", t / 10.0);
            text.push_back(b);
        }
        std::vector<const char *> names;
        for (const std::string &t : text)
            names.push_back(t.c_str());
        return device_choice(s, which, names.data(), v.data(), static_cast<int>(v.size()));
    };
    board_row(grid, 2, "Dim the keys after", minutes(ROCKCAT_DEVICE_DIM_AFTER));
    board_row(grid, 3, "Turn the keys off after", minutes(ROCKCAT_DEVICE_OFF_AFTER));
    gtk_grid_attach(GTK_GRID(grid), board_hint(), 0, 4, 2, 1);
    GtkWidget *page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 14);
    gtk_container_set_border_width(GTK_CONTAINER(page), 16);
    gtk_box_pack_start(GTK_BOX(page), box_panel("LIGHTS", grid), FALSE, FALSE, 0);
    return page;
}

// the keys that do something else than whats printed on them (Valo)
static GtkWidget *board_panel(app_state *s)
{
    GtkWidget *grid = board_grid();
    auto check = [&](const char *what, rockcat_device_setting which, int bit) {
        GtkWidget *b = gtk_check_button_new_with_label(what);
        g_object_set_data(G_OBJECT(b), "rc-which", GINT_TO_POINTER(which));
        g_object_set_data(G_OBJECT(b), "rc-bit", GINT_TO_POINTER(bit));
        g_object_set_data(G_OBJECT(b), "rc-no-autoapply", GINT_TO_POINTER(1));
        show_device_int(b, s->device_ints[which]);
        g_signal_connect(b, "toggled", G_CALLBACK(on_device_bit), s);
        return b;
    };
    GtkWidget *off = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    static const char *const keys[] = {"Left Win", "Right Win", "Menu", "Caps Lock", "Tab"};
    for (int i = 0; i < 5; ++i)
        gtk_box_pack_start(GTK_BOX(off), check(keys[i], ROCKCAT_DEVICE_LOCKED_KEYS, 1 << i), FALSE, FALSE, 0);
    board_row(grid, 0, "Keys that do nothing", off);
    gtk_grid_attach(GTK_GRID(grid), check("Esc and the record key swap places", ROCKCAT_DEVICE_ESC_SWAP, 1), 0, 1, 2, 1);
    gtk_grid_attach(GTK_GRID(grid), board_hint(), 0, 2, 2, 1);
    return box_panel("KEYBOARD", grid);
}

static void show_signal(app_state *s)
{
    if (!s->signal_label)
        return;
    // the steps are the ones of Swarm, it has four words for it too
    const int v = s->signal;
    char text[48];
    std::snprintf(text, sizeof text, v < 0 ? "no mouse" : "%s, %d %%", v >= 90 ? "very good" : v >= 70 ? "good" : v >= 50 ? "okay" : "weak", v);
    gtk_label_set_text(GTK_LABEL(s->signal_label), text);
    gtk_level_bar_set_value(GTK_LEVEL_BAR(s->signal_bar), std::max(0, v));
}

// off the half second tick like the bluetooth, and only the dongle gets asked, the mouse can sleep on
void update_signal(app_state *s)
{
    if (!s->dev || !s->signal_label || s->signal_asking || !gtk_widget_get_mapped(s->signal_label))
        return;
    rockcat_device *dev = s->dev;
    const int gen = s->dev_gen;
    auto percent = std::make_shared<int>(-1);
    s->signal_asking = true;
    device_job(s, [dev, percent] {
        if (rockcat_get_signal(dev, percent.get()) != ROCKCAT_OK)
            *percent = -1;
    }, [s, gen, percent] {
        if (gen != s->dev_gen)
            return;
        s->signal_asking = false;
        s->signal = *percent;
        show_signal(s);
    }, false);
}

static void on_pair(GtkButton *, gpointer data)
{
    auto *s = static_cast<app_state *>(data);
    if (!s->dev)
        return;
    GtkWidget *d = gtk_message_dialog_new(GTK_WINDOW(s->window), GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE, "Pair the dongle with a mouse?");
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "Only needed for a new dongle or a new mouse, or when the two dont find each other any more. "
                                             "The dongle may forget the mouse it has now.\n\nPut the slider underneath the mouse on 2.4GHz, hold its pairing "
                                             "button for 3 seconds, then press PAIR.");
    gtk_dialog_add_buttons(GTK_DIALOG(d), "CANCEL", GTK_RESPONSE_CANCEL, "PAIR", GTK_RESPONSE_ACCEPT, nullptr);
    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_CANCEL);
    add_class(d, "rockcat");
    const bool yes = gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_ACCEPT;
    gtk_widget_destroy(d);
    // (unplugged while the question was up)
    if (!yes || !s->dev)
        return;
    rockcat_device *dev = s->dev;
    const int gen = s->dev_gen;
    auto r = std::make_shared<int>(ROCKCAT_OK);
    if (s->pair_button)
        gtk_widget_set_sensitive(s->pair_button, FALSE);
    set_status(s, "Pairing...", nullptr);
    device_job(s, [dev, r] { *r = rockcat_pair(dev); }, [s, gen, r] {
        if (gen != s->dev_gen)
            return;
        if (s->pair_button)
            gtk_widget_set_sensitive(s->pair_button, TRUE);
        if (*r == ROCKCAT_OK)
            set_status(s, "Paired", "connected");
        else if (*r == ROCKCAT_ERR_ASLEEP)
            set_status(s, "The dongle found no mouse to pair with", "error");
        else
            report_error(s, "Pairing failed", *r);
        update_signal(s);
    });
}

// what a mouse without a cable has on top. none of it is part of a profile
static GtkWidget *wireless_panel(app_state *s)
{
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    auto hint = [](const char *text) {
        GtkWidget *h = label(text, "rc-hint");
        gtk_label_set_line_wrap(GTK_LABEL(h), TRUE);
        gtk_label_set_xalign(GTK_LABEL(h), 0);
        gtk_label_set_max_width_chars(GTK_LABEL(h), 50);
        return h;
    };
    if (s->has_dongle) {
        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
        s->signal_bar = gtk_level_bar_new_for_interval(0, 100);
        gtk_widget_set_size_request(s->signal_bar, 140, -1);
        gtk_widget_set_valign(s->signal_bar, GTK_ALIGN_CENTER);
        s->signal_label = label("");
        s->pair_button = gtk_button_new_with_label("PAIR");
        gtk_widget_set_tooltip_text(s->pair_button, "Pair the dongle with a mouse");
        g_signal_connect(s->pair_button, "clicked", G_CALLBACK(on_pair), s);
        gtk_box_pack_start(GTK_BOX(row), label("SIGNAL", "rc-hint"), FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(row), s->signal_bar, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(row), s->signal_label, FALSE, FALSE, 0);
        gtk_box_pack_end(GTK_BOX(row), s->pair_button, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
        show_signal(s);
    }
    if (s->energy_saving >= 0) {
        GtkWidget *es = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4), *b = gtk_check_button_new_with_label("Energy saving");
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(b), s->energy_saving != 0);
        g_object_set_data(G_OBJECT(b), "rc-no-autoapply", GINT_TO_POINTER(1));
        g_signal_connect(b, "toggled", G_CALLBACK(on_energy_saving), s);
        gtk_box_pack_start(GTK_BOX(es), b, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(es), hint("Dims the LEDs while the mouse is being used. Counts for all profiles, and right away."), FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(box), es, FALSE, FALSE, 0);
    }
    auto row = [&](const char *what, rockcat_device_setting which, const char *const *names, const int *values, int count) {
        if (s->device_ints[which] < 0)
            return;
        GtkWidget *line = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
        gtk_box_pack_start(GTK_BOX(line), label(what), FALSE, FALSE, 0);
        gtk_box_pack_end(GTK_BOX(line), device_choice(s, which, names, values, count), FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(box), line, FALSE, FALSE, 0);
    };
    static const char *const warn[] = {"Never", "Below 10 %", "Below 20 %", "Below 30 %"}, *const charge[] = {"Off", "On"};
    static const int warn_at[] = {0, 10, 20, 30}, off_on[] = {0, 1};
    row("Blink red when the battery is low", ROCKCAT_DEVICE_BATTERY_WARNING, warn, warn_at, 4);
    row("Lights show the charge while charging", ROCKCAT_DEVICE_CHARGE_LIGHT, charge, off_on, 2);
    return box_panel("WIRELESS", box);
}

GtkWidget *build_settings_page(app_state *s)
{
    GtkWidget *page = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(page), 14);
    gtk_grid_set_row_spacing(GTK_GRID(page), 14);
    gtk_container_set_border_width(GTK_CONTAINER(page), 16);
    // two columns of the same width that grow with the window
    gtk_grid_set_column_homogeneous(GTK_GRID(page), TRUE);

    // dpi on the left, polling rate and the device box on the right. a keyboard has neither dpi nor polling, the
    // device box gets the whole width then
    const rockcat_caps *caps = s->caps;
    bool dpi = caps && (caps->features & ROCKCAT_HAS_DPI), polling = caps && caps->polling_hz[0];
    GtkWidget *left = gtk_box_new(GTK_ORIENTATION_VERTICAL, 14), *right = gtk_box_new(GTK_ORIENTATION_VERTICAL, 14);

    if (dpi) {
        // a mouse with one sensor value per level has no use for a second column
        bool xy = caps->features & ROCKCAT_HAS_DPI_XY;
        int levels = caps->dpi_levels;
        GtkWidget *grid = gtk_grid_new();
        gtk_grid_set_column_spacing(GTK_GRID(grid), 12);
        gtk_grid_set_row_spacing(GTK_GRID(grid), 6);
        const char *heads[] = {"LEVEL", "ON", "ACTIVE", xy ? "DPI X" : "DPI", "DPI Y"};
        for (int c = 0; c < (xy ? 5 : 4); ++c)
            gtk_grid_attach(GTK_GRID(grid), label(heads[c], "rc-hint"), c, 0, 1, 1);
        GSList *group = nullptr;
        s->dpi.assign(static_cast<size_t>(levels), dpi_row{});
        for (int i = 0; i < levels; ++i) {
            char t[16];
            std::snprintf(t, sizeof t, "%d", i + 1);
            dpi_row &r = s->dpi[static_cast<size_t>(i)];
            r.enabled = gtk_check_button_new();
            r.active = gtk_radio_button_new(group);
            group = gtk_radio_button_get_group(GTK_RADIO_BUTTON(r.active));
            r.x = dpi_spin(s);
            g_object_set_data(G_OBJECT(r.x), "level", GINT_TO_POINTER(i));
            gtk_grid_attach(GTK_GRID(grid), label(t, "rc-value"), 0, i + 1, 1, 1);
            gtk_grid_attach(GTK_GRID(grid), r.enabled, 1, i + 1, 1, 1);
            gtk_grid_attach(GTK_GRID(grid), r.active, 2, i + 1, 1, 1);
            gtk_grid_attach(GTK_GRID(grid), r.x, 3, i + 1, 1, 1);
            if (xy) {
                r.y = dpi_spin(s);
                g_signal_connect(r.x, "value-changed", G_CALLBACK(on_dpi_x_changed), s);
                gtk_grid_attach(GTK_GRID(grid), r.y, 4, i + 1, 1, 1);
            }
        }
        if (xy) {
            s->dpi_lock = gtk_check_button_new_with_label("Same DPI for X and Y");
            g_signal_connect(s->dpi_lock, "toggled", G_CALLBACK(on_dpi_lock_toggled), s);
            gtk_grid_attach(GTK_GRID(grid), s->dpi_lock, 0, levels + 1, 5, 1);
        }
        char range[192];
        if (caps->features & ROCKCAT_DPI_FIXED)
            std::snprintf(range, sizeof range, "The levels of this mouse are fixed, they can only be switched on and off. "
                                               "The DPI up/down buttons cycle through enabled levels.");
        else
            std::snprintf(range, sizeof range, "%d - %d DPI in steps of %d. The DPI up/down buttons cycle through enabled levels.",
                          caps->dpi_min, caps->dpi_max, caps->dpi_step);
        GtkWidget *rh = label(range, "rc-hint");
        gtk_label_set_line_wrap(GTK_LABEL(rh), TRUE);
        gtk_label_set_xalign(GTK_LABEL(rh), 0);
        gtk_label_set_max_width_chars(GTK_LABEL(rh), 50);
        gtk_grid_attach(GTK_GRID(grid), rh, 0, levels + 2, 5, 1);
        s->dpi_panel = box_panel("DPI SWITCHER", grid);
        gtk_box_pack_start(GTK_BOX(left), s->dpi_panel, !polling, !polling, 0);
    }

    if (has_setting(s, ROCKCAT_SET_SENSITIVITY_X))
        gtk_box_pack_start(GTK_BOX(left), sensitivity_panel(s), FALSE, FALSE, 0);

    if (polling) {
        GtkWidget *pbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
        GSList *group = nullptr;
        for (int i = 0; i < 8 && caps->polling_hz[i]; ++i) {
            char text[16];
            std::snprintf(text, sizeof text, "%d Hz", caps->polling_hz[i]);
            GtkWidget *b = gtk_radio_button_new_with_label(group, text);
            group = gtk_radio_button_get_group(GTK_RADIO_BUTTON(b));
            g_object_set_data(G_OBJECT(b), "hz", GINT_TO_POINTER(caps->polling_hz[i]));
            s->polling.push_back(b);
            gtk_box_pack_start(GTK_BOX(pbox), b, FALSE, FALSE, 0);
        }
        s->polling_panel = box_panel("POLLING RATE", pbox);
        gtk_box_pack_start(GTK_BOX(left), s->polling_panel, TRUE, TRUE, 0);
    }

    if (caps && s->dev) {
        // a mouse: dpi and polling rate on the left, the device and its profiles on the right. a keyboard has neither
        // dpi nor polling, its device box and profile box sit next to each other
        // known by name only: no profiles to save, a word on how to help instead
        GtkWidget *dp = device_panel(s), *fp = caps->profile_count > 0 ? files_panel(s) : nullptr;
        if (!fp) {
            GtkWidget *h = label("rockcat-swarm knows this device by its name so far and doesnt send it anything. A recording of what "
                                 "the device says helps getting it supported, docs/CAPTURES.md says how to make one.", "rc-hint");
            gtk_label_set_line_wrap(GTK_LABEL(h), TRUE);
            gtk_label_set_xalign(GTK_LABEL(h), 0);
            fp = box_panel("NOT SUPPORTED YET", h);
        }
        if (dpi || polling) {
            gtk_box_pack_start(GTK_BOX(right), dp, FALSE, FALSE, 0);
            if (s->energy_saving >= 0 || s->has_dongle)
                gtk_box_pack_start(GTK_BOX(right), wireless_panel(s), FALSE, FALSE, 0);
            // the last box of each column takes what is left, so both columns end at the same height
            gtk_box_pack_start(GTK_BOX(right), fp, TRUE, TRUE, 0);
            gtk_grid_attach(GTK_GRID(page), left, 0, 0, 1, 1);
            gtk_grid_attach(GTK_GRID(page), right, 1, 0, 1, 1);
        } else {
            gtk_widget_set_valign(dp, GTK_ALIGN_START);
            gtk_widget_set_valign(fp, GTK_ALIGN_START);
            gtk_grid_attach(GTK_GRID(page), dp, 0, 0, 1, 1);
            gtk_grid_attach(GTK_GRID(page), fp, 1, 0, 1, 1);
            if (caps->features & ROCKCAT_HAS_BLUETOOTH)
                gtk_grid_attach(GTK_GRID(page), bluetooth_panel(s), 0, 1, 2, 1);
            if (s->device_ints[ROCKCAT_DEVICE_KEY_LIGHT] >= 0)
                gtk_grid_attach(GTK_GRID(page), board_panel(s), 0, 2, 2, 1);
            gtk_widget_destroy(left);
            gtk_widget_destroy(right);
        }
    } else if (s->unsupported_pid) {
        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 18);
        char res[96];
        std::snprintf(res, sizeof res, "/org/rockcat/swarm/assets/devices/%04x", s->unsupported_pid);
        if (GdkPixbuf *pix = asset_pixbuf(res, 110, 110)) {
            GtkWidget *img = gtk_image_new_from_pixbuf(pix);
            gtk_widget_set_valign(img, GTK_ALIGN_START);
            gtk_box_pack_start(GTK_BOX(row), img, FALSE, FALSE, 0);
            g_object_unref(pix);
        }
        char text[512];
        std::snprintf(text, sizeof text, "%s (usb id 1e7d:%04x) is plugged in, but rockcat-swarm cant talk to it yet, so it leaves it alone. "
                      "It's on the list. A recording of what the device says helps getting it supported, docs/CAPTURES.md says how to make one.",
                      s->unsupported_name.c_str(), s->unsupported_pid);
        GtkWidget *h = label(text);
        gtk_label_set_line_wrap(GTK_LABEL(h), TRUE);
        gtk_label_set_xalign(GTK_LABEL(h), 0);
        gtk_box_pack_start(GTK_BOX(row), h, TRUE, TRUE, 0);
        gtk_grid_attach(GTK_GRID(page), box_panel("NOT SUPPORTED YET", row), 0, 0, 2, 1);
        gtk_widget_destroy(left);
        gtk_widget_destroy(right);
    } else {
        GtkWidget *none = label(s->connecting ? "Waiting for the device to answer. It shows up here by itself, some take a few seconds."
                                               : "No ROCCAT device found. Plug one in, it shows up here by itself.", "rc-hint");
        gtk_widget_set_margin_top(none, 40);
        gtk_grid_attach(GTK_GRID(page), none, 0, 0, 2, 1);
        gtk_widget_destroy(left);
        gtk_widget_destroy(right);
    }

    return page;
}

} // namespace gui
