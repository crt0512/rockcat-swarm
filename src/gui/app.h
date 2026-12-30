// what the files of the gui share: the state of the one window there is, and every function that gets called across files
// shell.cpp builds the window out of the pages in pages/, device.cpp talks to the device, sync.cpp moves values between
// the profile and the widgets. whatever waits on a device runs on the threads of worker.cpp, never on the gui thread
#pragma once

#include "window.h"

#include "rockcat/rockcat.h"

#ifdef ROCKCAT_HAVE_TRAY
#include <libayatana-appindicator/app-indicator.h>
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace gui {

// every device so far has five profiles. the rest (dpi levels, leds, buttons...) the pages ask the device for
constexpr int N_PROFILES = 5;
// the button and lighting pages of a mouse: the picture takes whatever room is left next to a column of this width.
// the same width on both pages, so the mouse has the same size and place on both and still grows with the window
constexpr int MOUSE_VIEW_HEIGHT = 400, MOUSE_SIDE_WIDTH = 700;

inline const rockcat_caps *kone_caps()
{
    static const rockcat_caps *caps = [] {
        const rockcat_caps *c = nullptr;
        uint16_t pid = 0;
        for (int i = 0; rockcat_model_at(i, &pid, nullptr, &c) == ROCKCAT_OK; ++i)
            if (pid == ROCKCAT_PID_KONE_AIMO_REMASTERED)
                return c;
        return static_cast<const rockcat_caps *>(nullptr);
    }();
    return caps;
}

struct device_view;  // device_view.cpp
struct keyboard_art; // keyboard_view.cpp
struct key_page;     // pages/keys.cpp
struct side_panel;   // side_panel.cpp

struct dpi_row {
    GtkWidget *enabled;
    GtkWidget *active;
    GtkWidget *x;
    GtkWidget *y;
};

struct button_row {
    GtkWidget *combo;
    GtkWidget *p1;
    GtkWidget *p2;
    GtkWidget *text; // macro text entry
};

struct app_state {
    GtkWidget *window = nullptr;
    GtkWidget *device_label = nullptr;
    GtkWidget *device_icon = nullptr;
    GtkWidget *status_label = nullptr;
    GtkWidget *notebook = nullptr;
    GtkWidget *profile_buttons[N_PROFILES] = {};
    GtkWidget *apply_button = nullptr;
    GtkWidget *header = nullptr;
    GtkWidget *activate_button = nullptr;
    guint slow_source = 0;    // waits to see if a device takes long to answer
    bool slow_shown = false;  // and the page that says so is up
    GtkWidget *reload_button = nullptr;

    // settings page
    std::vector<dpi_row> dpi;
    GtkWidget *dpi_lock = nullptr;
    std::vector<GtkWidget *> polling; // one radio button per rate in caps->polling_hz

    // buttons page
    std::vector<button_row> buttons; // layer * inputs + input
    std::vector<GtkWidget *> button_names; // the label in front of each row, by input
    std::vector<GtkWidget *> button_cells; // what each row has per layer (layer * inputs + input), shown and hidden with it
    // a mouse with side buttons you put in yourself (the Nyth): which caps are in, the drawing of its side, and the
    // TOP / SIDE switch the picture sits in. nullptr for every other mouse
    side_panel *side = nullptr;
    GtkWidget *side_view = nullptr, *button_stack = nullptr;

    // illumination page
    GtkWidget *effect = nullptr;
    GtkWidget *speed = nullptr;
    GtkWidget *brightness = nullptr;
    std::vector<GtkWidget *> led_color, led_enable; // per led. empty on a keyboard, 120 colour buttons help nobody
    GtkWidget *all_color = nullptr;  // keyboards: the colour that goes onto the picked keys
    GtkWidget *color_flow = nullptr;
    GtkWidget *effect_color = nullptr, *effect_direction = nullptr; // an effect the device colours and steers itself (Suora FX)
    GtkWidget *light_movement = nullptr, *random_colors = nullptr;  // the first Kone: its lights chase each other, and it picks colours itself
    GtkWidget *flow_way = nullptr; // in place of color_flow where the device knows more than on and off (Skeltr)
    GtkWidget *idle_minutes = nullptr, *idle_style = nullptr, *idle_brightness = nullptr, *macro_feedback = nullptr;
    GtkWidget *group_color = nullptr;
    GtkWidget *theme = nullptr;
    // how many times auto apply wrote in a row without anybody touching the window in between. a page that changes
    // by itself after being filled in would write for ever, a few of these in a row and auto apply stops instead
    int auto_streak = 0;
    // "Enable Effects Engine" and the effect it draws, on devices where thats a choice next to the effect of the device
    GtkWidget *fx_on = nullptr, *fx_effect = nullptr, *fx_effect_row = nullptr;
    // the same switch for the idle animation, the note under it and everything that only counts while it is on
    GtkWidget *idle_fx_note = nullptr, *idle_hw_note = nullptr;
    GtkWidget *shift_enable = nullptr;
    GtkWidget *shift_color = nullptr;
    GtkWidget *shift_style = nullptr;
    GtkWidget *shift_hint = nullptr;
    GtkWidget *theme_swatches[3] = {};
    GtkWidget *engine_label = nullptr;
    bool engine_busy = false;
    int engine_retry = 0;
    guint engine_source = 0;
    GtkWidget *colors_panel = nullptr;
    // the settings of the effect that is picked, for effects the pc draws. filled again whenever another effect gets picked
    GtkWidget *fx_panel = nullptr, *fx_box = nullptr;
    // idle: the box for what the keyboard does by itself, and the one for the idle animation the pc draws
    GtkWidget *idle_panel = nullptr, *idle_fx_panel = nullptr, *idle_fx_box = nullptr;
    int fx_shown = -1;
    rockcat_engine *engine = nullptr;
    // keyboards get an engine each (wave, ripple, heatmap), by device path. they run whichever tab is showing
    std::map<std::string, rockcat_engine *> kb_engines;
    guint preview_source = 0;
    double preview_t = 0;
    GtkWidget *mouse_light = nullptr;
    GtkWidget *mouse_buttons = nullptr;
    int highlighted_button = -1;

    // advanced page
    GtkWidget *angle_snapping = nullptr;
    GtkWidget *left_handed = nullptr;
    GtkWidget *debounce = nullptr;
    GtkWidget *raw_view = nullptr;
    GtkWidget *tdcu_label = nullptr;
    GtkWidget *calib_button = nullptr;
    GtkWidget *calib_off = nullptr;  // back to the factory tracking, only shown while calibrated (Nyth)
    GtkWidget *bt_label = nullptr, *bt_button = nullptr; // is a phone connected, start or stop pairing (Skeltr)
    int bt_state = -1;               // the last rockcat_bluetooth_state, -1 = not read yet
    bool bt_asking = false;          // a read is on its way, no need for a second one
    GtkWidget *lift_off = nullptr;   // the lift-off distance chooser (Nyth)
    GtkWidget *sens_x = nullptr, *sens_y = nullptr, *sens_split = nullptr, *sens_hint = nullptr; // sensitivity sliders and "y on its own" (Tyon)

    // application preferences (~/.config/rockcat/gui.ini)
    GtkWidget *pref_tray_icon = nullptr;
    GtkWidget *pref_tray_style = nullptr;
    GtkWidget *pref_tray_style_row = nullptr;
    GtkWidget *pref_tray = nullptr;
    GtkWidget *pref_start_min = nullptr;
    GtkWidget *dpi_panel = nullptr;
    GtkWidget *polling_panel = nullptr;
    bool tray_icon = false;        // the icon is there, effective for this run (pref or --minimized)
    int tray_style = 0;            // 0 coloured, 1 white, 2 black
    bool tray_enabled = false;     // closing the window hides it to that icon, same deal
    GtkWidget *auto_apply = nullptr;
    guint auto_apply_source = 0;
    bool quitting = false;
#ifdef ROCKCAT_HAVE_TRAY
    AppIndicator *indicator = nullptr;
    GtkWidget *tray_show_item = nullptr;
#endif

    // only its own thread (worker.cpp) talks to it. the gui thread hands jobs over and never calls anything on it that
    // sends something
    rockcat_device *dev = nullptr;
    // goes up whenever dev goes or another one comes: a job that finds a different number when it is done was about a
    // device (or a profile of it) that isnt on screen any more, and throws its outcome away
    int dev_gen = 0;
    // a connect is on its way (connecting), and which one: closing or picking another device makes the old one stale
    bool connecting = false;
    std::string connecting_path;
    // the mouse didnt answer its dongle: every look for devices also looks whether its back
    bool asleep = false, asleep_asked = false;
    int connect_seq = 0;
    // a look for devices is on its way, and somebody asked for another one meanwhile
    bool scanning = false, rescan = false, scanned = false;
    std::vector<rockcat_device_info> devices; // what the last look found
    rockcat_device_info info{};
    std::string firmware;
    int weight_grams = -1; // what sits in the bottom of the first Kone, -1 = this device cant tell
    int energy_saving = -1; // 0 / 1, -1 = has no such switch
    int device_ints[ROCKCAT_DEVICE_SETTING_COUNT] = {}; // rockcat_device_get_int, -1 = not on this one (only good while something is connected)
    unsigned lift_off_levels = 0;
    int signal = -1;        // how well the dongle hears its mouse in percent, -1 = no mouse there or no dongle
    bool has_dongle = false, signal_asking = false;
    int signal_tick = 0;
    GtkWidget *signal_label = nullptr, *signal_bar = nullptr, *pair_button = nullptr;
    int battery = -1;      // how full it was when the device was opened, -1 = has none
    bool charging = false;
    // what the connected device has. the pages are built from this, nullptr while nothing is connected
    const rockcat_caps *caps = nullptr;
    // its picture with markers and lights, nullptr for a device nobody made one for
    device_view *view = nullptr;
    // keyboards: the board with its keys, which of them are picked, the key under the pointer (by led, -1 = none)
    keyboard_art *kb = nullptr;
    key_page *keys = nullptr; // the key assignment page of a keyboard
    // the tab of a ROCCAT device the library doesnt know is showing (no s->dev then)
    int unsupported_pid = 0;
    std::string unsupported_path, unsupported_name;
    GtkWidget *kb_view = nullptr, *kb_hint = nullptr;
    // the paint buttons, and whether the profile can keep a light per key at all. a board that cant (Sova MK: per key
    // light only from the pc) only gets them on the Easy-Shift layer, whose colours live on the pc
    GtkWidget *kb_paint = nullptr;
    bool kb_paintable = true;
    int kb_hover = -1, kb_drag = -1;
    // the lighting page can show the Easy-Shift light layer instead of the profile colours (kb_layer 1). that one lives
    // on the pc and gets saved as soon as it changes
    int kb_layer = 0;
    int es_on = 0;
    std::vector<rockcat_color> es_colors;
    std::vector<GtkWidget *> kb_regions; // the layout choosers on the pages that show the board
    GtkSizeGroup *kb_rows = nullptr;      // their toolbar rows, kept the same height
    GtkWidget *es_enable = nullptr, *es_row = nullptr, *es_panel = nullptr, *es_effect = nullptr, *es_box = nullptr;
    double idle_preview_t0 = -1; // when the idle preview started on the preview clock, below 0 = not playing
    // more than one device plugged in: a row of tabs, one per device, says which one the window shows
    GtkWidget *device_bar = nullptr;
    GtkWidget *device_scroll = nullptr; // what device_bar sits in, this is the one that gets shown and hidden
    std::string want_path, listed;
    // the page asked for (--page) before the device was there to build it, taken by build_pages once it is
    std::string want_page;
    // asked for on the command line: the profile to open instead of the active one. -1 = nobody asked
    int want_profile = -1;
    int edit_profile = 0;
    int active_profile = 0;
    bool loaded = false;
    bool dirty = false; // the profile being edited has changes that are not on the device yet
    bool updating = false; // suppress signal feedback while filling widgets
    // what was last read from (or written to) the mouse for the profile being edited. nullptr until something is connected
    rockcat_profile *profile = nullptr;
    guint hotplug_source = 0;
};

// how many buttons (or keys) there are per layer, and how many of everything else. 0 while nothing is connected
inline int n_inputs(const app_state *s) { return s->caps ? s->caps->input_count : 0; }
inline int n_layers(const app_state *s) { return s->caps ? s->caps->layer_count : 0; }
// both Kone AIMOs: the mice with AIMO as the carrier, drawn by the window's own engine
inline bool is_kone(const app_state *s)
{
    return s->caps && (s->caps == kone_caps() || (s->caps->kind == ROCKCAT_KIND_MOUSE && s->caps->carrier_effect == ROCKCAT_EFFECT_AIMO));
}
// the devices with a hardware effect and, next to it, the effects engine
inline bool two_effect_choices(const app_state *s)
{
    return s->caps && s->caps->software_effects && (s->caps->effects & ~s->caps->software_effects);
}
inline bool is_keyboard(const app_state *s) { return s->caps && s->caps->kind == ROCKCAT_KIND_KEYBOARD; }
// leds that are on or off and have the one colour they were born with (Ryos MK Pro, TKL Pro). no colour pickers for those
inline bool one_colour(const app_state *s) { return s->caps && s->caps->led_count > 0 && !(s->caps->features & ROCKCAT_HAS_RGB); }
// a keyboard with a few big lights and not one per key (Skeltr): light 0 is under all the keys, the others have an outline
inline bool light_zones(const app_state *s) { return s->caps && rockcat_keyboard_light_outline(s->caps, 0, nullptr, 0) >= 0; }
// "mouse" or "keyboard", for sentences
// how many profiles the device has, the footer has buttons for up to N_PROFILES of them
inline int n_profiles(const app_state *s)
{
    return s->caps ? std::max(0, std::min(N_PROFILES, s->caps->profile_count)) : N_PROFILES;
}
inline const char *thing(const app_state *s) { return is_keyboard(s) ? "keyboard" : s->caps ? "mouse" : "device"; }
// whether the profile at hand has that setting at all. the pages only grow a control for what it has
inline bool has_setting(const app_state *s, rockcat_setting which)
{
    int v = 0;
    return s->profile && rockcat_profile_get_int(s->profile, which, &v) == ROCKCAT_OK;
}

struct gui_prefs {
    bool tray_icon = true;
    int tray_style = 0;
    bool tray = false;
    bool start_minimized = false;
    bool auto_apply = false;
};

struct calib_state;

GtkWidget *label(const char *text, const char *cls = nullptr, float xalign = 0.0f);
// a picture out of the built in assets, webp or png whichever the build has (assets.cpp). width > 0 fits it into width x height
GdkPixbuf *asset_pixbuf(const std::string &resource, int width = 0, int height = 0);
// whose pictures a device gets. the Turtle Beach boards are ROCCAT ones with another name on them and have none of their own
inline int art_pid(int pid)
{
    return pid == 0x501b ? 0x2f4e : pid == 0x5023 ? 0x2fee : pid == 0x5001 ? 0x311a : pid;
}
cairo_surface_t *asset_surface(const std::string &resource);
// the same picture for painting it scaled: an svg drawn anew for the size it is shown at, a webp just as it is. paint it like
// surface, it measures the same. scale = widget pixels per picture pixel. belongs to surface and is only good until the next call
cairo_surface_t *sharp_surface(cairo_surface_t *surface, GtkWidget *w, double scale);
// true when sharp_surface can do that for it, so it can be shown in any size
bool any_size(cairo_surface_t *surface);
void add_class(GtkWidget *w, const char *cls);
// every child of a box keeps its natural height in the middle of the row instead of stretching to it
void center_children(GtkWidget *box);
// true for a mouse with its own list of what a button can be (the Lua) and not the shared Swarm one
bool own_button_types(const rockcat_caps *caps);
GtkWidget *box_panel(const char *title, GtkWidget *content);
void set_status(app_state *s, const char *text, const char *cls);
void report_error(app_state *s, const char *what, int err);
GdkRGBA to_rgba(const rockcat_color &c);
rockcat_color from_rgba(const GdkRGBA &c);
std::string prefs_path();
gui_prefs load_prefs();
void save_prefs(const gui_prefs &p);
// start on login, the file in ~/.config/autostart is the setting (nothing about it in gui.ini)
bool autostart_enabled();
bool autostart_set(bool on);
void rounded_rect(cairo_t *cr, double x, double y, double w, double h, double r);
// where something sits in the coordinates of the key table, finer than the whole numbers the table has
struct key_box {
    double x = 0, y = 0, w = 0, h = 0;
    std::vector<double> outline; // x, y, x, y .. of a key that is no rectangle (ISO enter, thumb keys)
};
// the path of a key: its outline if it has one, else its box moved in by inset with
// round corners. true when it is an outline, those dont move in or out
bool key_path(cairo_t *cr, const key_box &box, double inset);
// fills a key that way. a negative inset grows it, for an outline too
void key_fill(cairo_t *cr, const key_box &box, double inset);
// the layout the board pictures show right now
int keyboard_region_shown(const app_state *s);
int combo_type(GtkWidget *combo);
// a drop-down whose entries can sit in sub menus (long lists of what a button can do). ids work like in a GtkComboBoxText
GtkWidget *grouped_combo_new();
// group nullptr = at the top, above the sub menus
void grouped_combo_add(GtkWidget *combo, const char *group, const char *id, const char *text);
// picks the entry with that id, wherever it sits (gtk_combo_box_set_active_id misses the ones in sub menus)
bool combo_set_id(GtkWidget *combo, const char *id);
// adds an entry to either kind of drop-down
void combo_append(GtkWidget *combo, const char *id, const char *text);
// the sub menu an assignment belongs in, by its name. nullptr for the few that stay at the top
const char *assignment_group(const char *name);
// lists shorter than this stay one flat list, sub menus would only be in the way
constexpr int GROUP_FROM = 16;
void collect(app_state *s);
void ensure_combo_id(const app_state *s, GtkWidget *combo, int value);
void update_button_row_sensitivity(app_state *s, int i);
void update_raw_view(app_state *s);
void fill(app_state *s);
void set_controls_sensitive(app_state *s, bool on);
void update_profile_buttons(app_state *s);
// reads the profile being edited, on the thread of the device, and shows it once its there. keep_edits: changes made on screen
// meanwhile win over what was read (reading back after a save)
void load_profile(app_state *s, bool keep_edits = false);
// work runs on the thread of the device on screen, after every job handed over for it before. done runs on the gui thread
// afterwards, unless the window is gone by then. busy: the pointer says so while it runs (not for the look for devices every
// two seconds). other devices have threads of their own, so another one can be on screen by the time done runs: look at dev_gen
void device_job(app_state *s, std::function<void()> work, std::function<void()> done = {}, bool busy = true);
// the same for any device, by its path
void device_job_at(app_state *s, const std::string &path, std::function<void()> work, std::function<void()> done = {}, bool busy = true);
// lets the jobs that are still queued run, then stops the threads. for when the window goes
void device_jobs_finish();
void show_device_icon(app_state *s, int pid);
void connect_device(app_state *s);
void disconnect(app_state *s, const char *why);
gboolean hotplug_tick(gpointer data);
void on_apply(GtkButton *, gpointer data);
void on_reload(GtkButton *, gpointer data);
void on_activate_profile(GtkButton *, gpointer data);
void on_profile_toggled(GtkToggleButton *b, gpointer data);
void on_dpi_x_changed(GtkSpinButton *spin, gpointer data);
void on_dpi_lock_toggled(GtkToggleButton *b, gpointer data);
GtkWidget *dpi_spin(app_state *s);
GtkWidget *build_settings_page(app_state *s);
void on_button_combo_changed(GtkComboBox *combo, gpointer data);
gboolean on_button_row_focus(GtkWidget *w, GdkEvent *, gpointer data);
GtkWidget *button_combo(app_state *s, int idx);
void on_reset_buttons(GtkButton *, gpointer data);
GtkWidget *build_buttons_page(app_state *s);
void on_light_changed(GtkWidget *, gpointer data);
void apply_group_color(app_state *s, std::initializer_list<int> leds);
uint8_t current_effect(app_state *s);
rockcat_profile *preview_profile(app_state *s);
gboolean preview_tick(gpointer data);
bool engine_rendered(app_state *s);
void update_effect_ui(app_state *s);
void on_effect_changed(GtkComboBox *, gpointer data);
void on_theme_changed(GtkComboBox *, gpointer data);
gboolean on_draw_swatch(GtkWidget *w, cairo_t *cr, gpointer data);
void set_engine_label(app_state *s);
void start_engine(app_state *s);
gboolean engine_tick(gpointer data);
void on_shift_toggled(GObject *, GParamSpec *, gpointer data);
GtkWidget *build_illumination_page(app_state *s);
void update_tdcu_label(app_state *s);
GtkWidget *device_choice(app_state *s, rockcat_device_setting which, const char *const *names, const int *values, int count);
void update_bluetooth(app_state *s);
void update_signal(app_state *s);
void calib_set_text(calib_state *c, const char *t);
gboolean calib_tick(gpointer data);
void on_calib_start(GtkButton *, gpointer data);
void calib_finish(calib_state *c, bool save);
void on_calib_destroy(GtkWidget *, gpointer data);
void on_calibrate(GtkButton *, gpointer data);
GtkWidget *build_advanced_page(app_state *s);
void show_window(app_state *s);
void hide_window(app_state *s);
void on_tray_show(GtkMenuItem *, gpointer data);
void on_tray_quit(GtkMenuItem *, gpointer data);
void tray_sync(app_state *s);
gboolean on_delete(GtkWidget *, GdkEvent *, gpointer data);
void store_prefs(app_state *s);
void on_app_settings(GtkButton *, gpointer data);

// macros.cpp: the macro manager, a library of macros kept on the pc (~/.config/rockcat/macros.ini) that belongs to no
// device. the window, picking one out of it for a key, and putting one into it
void open_macro_manager(app_state *s);
// nullptr while it is not open
GtkWidget *macro_manager_window();
bool macro_library_pick(app_state *s, rockcat_macro *out);
void macro_library_add(const std::string &group, const rockcat_macro &m);
// keys.cpp: the HID usage of a key press in a window, and what to call a key
int key_usage_of_event(const GdkEventKey *e);
std::string key_usage_text(int usage);
void on_export_profile(GtkButton *, gpointer data);
void on_import_profile(GtkButton *, gpointer data);
void on_backup(GtkButton *, gpointer data);
void on_restore(GtkButton *, gpointer data);
GtkWidget *files_panel(app_state *s);
bool settle_changes(app_state *s);
void on_pref_tray_icon(GtkToggleButton *b, gpointer data);
void on_pref_tray(GtkToggleButton *b, gpointer data);
void on_pref_tray_style(GtkComboBox *box, gpointer data);
void on_pref_start_min(GtkToggleButton *, gpointer data);
gboolean auto_apply_fire(gpointer data);
void schedule_auto_apply(app_state *s);
void on_any_change(GtkWidget *, gpointer data);
void on_any_notify(GObject *, GParamSpec *, gpointer data);
void hook_auto_apply(app_state *s, GtkWidget *w);
void on_auto_apply_toggled(GObject *sw, GParamSpec *, gpointer data);
void on_destroy(GtkWidget *, gpointer data);

void build_pages(app_state *s);
void show_fx_options(app_state *s);
GtkWidget *device_panel(app_state *s);
keyboard_art *keyboard_load(app_state *s);
void keyboard_free(keyboard_art *k);
GtkWidget *build_keyboard_view(app_state *s);
void keyboard_draw_board(app_state *s, GtkWidget *w, cairo_t *cr, const std::function<void(const rockcat_key &, double *)> &print);
const rockcat_key *keyboard_key_at(app_state *s, GtkWidget *w, double x, double y);
int keyboard_key_count(app_state *s, const rockcat_key **keys);
// where the cap of key number i is on the picture
key_box keyboard_cap(const app_state *s, int i);
double keyboard_aspect(app_state *s);
void keyboard_keep_shape(app_state *s, GtkWidget *w);
GtkWidget *keyboard_region_box(app_state *s);
GtkWidget *panel_title(GtkWidget *panel);
// a box title (bold, spaced out, underlined)
GtkWidget *title_label(const char *text);
GtkWidget *build_keys_page(app_state *s);
GtkWidget *build_lcd_page(app_state *s);
GtkWidget *build_board_light_page(app_state *s);
void keys_refresh(app_state *s);
void keys_forget(app_state *s);
void keys_pick(app_state *s, int input);
void shift_layer_load(app_state *s);
void shift_layer_save(app_state *s);
void show_es_options(app_state *s);
gboolean keys_on_key(app_state *s, GdkEventKey *e);
void update_keyboard_preview(app_state *s);
void on_idle_preview(GtkButton *, gpointer data);
void set_highlight(app_state *s, int input);
void update_view_preview(app_state *s);
gboolean on_view_leave(GtkWidget *w, GdkEventCrossing *e, gpointer data);
device_view *view_load(int pid);
void view_free(device_view *v);
int view_button_number(const device_view *v, int input);
void view_size(const device_view *v, int height, int *w, int *h);
void view_buttons_size(const device_view *v, int height, int *w, int *h);
// the number the buttons page puts in front of a button (the marker number, or our own one)
int button_number(const app_state *s, int input);
side_panel *side_panel_load(int pid);
void side_panel_free(side_panel *p);
bool side_input_fitted(const app_state *s, int input);
bool side_input(const app_state *s, int input);
// the number a side button has on its marker, 1 for the top front slot
int side_number(const app_state *s, int input);
GtkWidget *build_side_view(app_state *s);
// shows the rows of the side buttons that have a cap on them and hides the others
void side_apply_rows(app_state *s);
gboolean on_draw_view_lights(GtkWidget *w, cairo_t *cr, gpointer data);
gboolean on_draw_view_buttons(GtkWidget *w, cairo_t *cr, gpointer data);
gboolean on_view_motion(GtkWidget *w, GdkEventMotion *e, gpointer data);
gboolean on_view_click(GtkWidget *w, GdkEventButton *e, gpointer data);
void show_profile(app_state *s);
void lights_to_profile(app_state *s);
rockcat_engine *keyboard_engine(app_state *s);
void close_device(app_state *s);
void on_device_tab(GtkToggleButton *tab, gpointer data);
void redraw_light(app_state *s);
bool pc_only(app_state *s, int effect);
// the effect showing on the page is one the engine draws: picked under the Effects Engine, or one only the pc can draw
bool engine_draws(app_state *s);
void draw_view_lights(app_state *s, GtkWidget *w, cairo_t *cr, double scale, bool shine);
void refresh_device_list(app_state *s);
void show_unsupported(app_state *s, const char *path);
} // namespace gui
