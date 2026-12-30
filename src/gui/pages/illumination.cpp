// the Illumination page: effect and colours for every device, plus whatever else it has: the live preview and the lighting
// engine that draws what a Kone AIMO cant, colour flow on a Kova, the idle settings of a keyboard

#include "../app.h"

namespace gui {

void on_light_changed(GtkWidget *, gpointer data)
{
    auto *s = static_cast<app_state *>(data);
    redraw_light(s);
}

// the preview only exists for the device there is a drawing of
void redraw_light(app_state *s)
{
    if (s->mouse_light)
        gtk_widget_queue_draw(s->mouse_light);
    if (s->mouse_buttons)
        gtk_widget_queue_draw(s->mouse_buttons);
    if (s->kb_view)
        gtk_widget_queue_draw(s->kb_view);
}

void apply_group_color(app_state *s, std::initializer_list<int> leds)
{
    GdkRGBA rgba;
    gtk_color_chooser_get_rgba(GTK_COLOR_CHOOSER(s->group_color), &rgba);
    for (int i : leds)
        gtk_color_chooser_set_rgba(GTK_COLOR_CHOOSER(s->led_color[static_cast<size_t>(i)]), &rgba);
    redraw_light(s);
    schedule_auto_apply(s);
}

void on_group_all(GtkButton *, gpointer d)
{
    auto *s = static_cast<app_state *>(d);
    GdkRGBA rgba;
    gtk_color_chooser_get_rgba(GTK_COLOR_CHOOSER(s->group_color), &rgba);
    for (GtkWidget *w : s->led_color)
        gtk_color_chooser_set_rgba(GTK_COLOR_CHOOSER(w), &rgba);
    redraw_light(s);
    schedule_auto_apply(s);
}
void on_group_wheel(GtkButton *, gpointer d) { apply_group_color(static_cast<app_state *>(d), {0}); }
void on_group_left(GtkButton *, gpointer d) { apply_group_color(static_cast<app_state *>(d), {1, 2, 3, 4, 9}); }
void on_group_right(GtkButton *, gpointer d) { apply_group_color(static_cast<app_state *>(d), {5, 6, 7, 8, 10}); }

uint8_t current_effect(app_state *s)
{
    // no effects to choose from (Isku): the light is simply on
    if (!s->effect)
        return ROCKCAT_EFFECT_FULLY_LIT;
    // with the effects engine on, what shows is what the engine draws
    const bool engine = s->fx_on && s->fx_effect && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(s->fx_on));
    int e = combo_type(engine ? s->fx_effect : s->effect);
    return e < 0 ? 0 : static_cast<uint8_t>(e);
}

// a copy of the loaded profile with the lighting widgets applied, so the preview shows what APPLY would do. caller frees it
rockcat_profile *preview_profile(app_state *s)
{
    rockcat_profile *p = rockcat_profile_clone(s->profile);
    if (!p)
        return nullptr;
    if (s->speed)
        rockcat_profile_set_int(p, ROCKCAT_SET_EFFECT_SPEED, static_cast<uint8_t>(gtk_range_get_value(GTK_RANGE(s->speed))));
    if (s->brightness)
        rockcat_profile_set_int(p, ROCKCAT_SET_BRIGHTNESS, static_cast<uint8_t>(gtk_range_get_value(GTK_RANGE(s->brightness))));
    if (s->theme) {
        int th = combo_type(s->theme);
        rockcat_profile_set_int(p, ROCKCAT_SET_COLOR_THEME, th < 0 ? 0 : th);
    }
    for (size_t i = 0; i < s->led_color.size(); ++i) {
        GdkRGBA rgba;
        gtk_color_chooser_get_rgba(GTK_COLOR_CHOOSER(s->led_color[i]), &rgba);
        rockcat_profile_set_led(p, static_cast<int>(i), from_rgba(rgba), gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(s->led_enable[i])));
    }
    return p;
}

gboolean preview_tick(gpointer data)
{
    auto *s = static_cast<app_state *>(data);
    s->preview_t += 0.04;
    // the idle preview plays for a while and then lets the picture be again
    if (s->idle_preview_t0 >= 0 && s->preview_t - s->idle_preview_t0 > 7) {
        s->idle_preview_t0 = -1;
        guint mine = s->preview_source;
        s->preview_source = 0;
        update_keyboard_preview(s);
        update_view_preview(s);
        if (!s->preview_source) {
            // nothing else needs the clock
            redraw_light(s);
            return G_SOURCE_REMOVE;
        }
        // something does and started a clock of its own, this one can go
        (void)mine;
        redraw_light(s);
        return G_SOURCE_REMOVE;
    }
    redraw_light(s);
    return G_SOURCE_CONTINUE;
}

// which effects the pc has to draw is the devices business, heartbeat is ours on a Kone and the keyboards own on a Ryos
bool pc_only(app_state *s, int effect)
{
    return s->caps && effect >= 0 && effect < ROCKCAT_EFFECT_COUNT && ((s->caps->software_effects >> effect) & 1);
}

bool engine_draws(app_state *s)
{
    if (s->fx_on && s->fx_effect && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(s->fx_on)))
        return combo_type(s->fx_effect) >= 0;
    return pc_only(s, current_effect(s));
}

bool engine_rendered(app_state *s)
{
    return engine_draws(s);
}

// the AIMO theme, the Easy-Shift colour and the clock of the preview of a Kone AIMO. changes no control that auto
// apply listens to: this runs after every read of the profile, and a control it switched would write it again
void update_effect_ui(app_state *s)
{
    const struct { GtkWidget *w; rockcat_setting which; } takes[] = {
        {s->speed, ROCKCAT_SET_EFFECT_SPEED}, {s->effect_color, ROCKCAT_SET_EFFECT_COLOR}, {s->effect_direction, ROCKCAT_SET_EFFECT_DIRECTION}};
    for (const auto &t : takes)
        if (t.w)
            gtk_widget_set_sensitive(t.w, engine_draws(s) || rockcat_effect_takes(s->caps, current_effect(s), t.which));
    // the flow in the device only shows while nothing draws over it
    if (s->color_flow) {
        const char *who = is_keyboard(s) ? "The keyboard" : "The mouse";
        char text[128];
        std::snprintf(text, sizeof text, engine_draws(s) ? "%s steps through the colours by itself (only with the Effects Engine off)"
                                                         : "%s steps through the colours by itself", who);
        gtk_button_set_label(GTK_BUTTON(s->color_flow), text);
        gtk_widget_set_sensitive(s->color_flow, !engine_draws(s));
    }
    if (s->flow_way)
        gtk_widget_set_sensitive(s->flow_way, !engine_draws(s));
    if (!is_kone(s))
        return;
    bool software = engine_draws(s);
    bool aimo = current_effect(s) == ROCKCAT_EFFECT_AIMO;
    if (s->shift_hint)
        gtk_label_set_text(GTK_LABEL(s->shift_hint),
                           software ? "Shown by the Effects Engine while Easy-Shift[+] is held."
                                    : "This effect is drawn by the mouse, which always shows its built-in light blue "
                                      "(#059cfa, hard-coded in the firmware). Turning this on switches the Effects Engine on.");
    if (s->theme)
        gtk_widget_set_sensitive(s->theme, aimo);
    if (s->colors_panel)
        gtk_widget_set_sensitive(s->colors_panel, !aimo);
    if (software && !s->preview_source)
        s->preview_source = g_timeout_add(40, preview_tick, s);
    else if (!software && s->preview_source) {
        g_source_remove(s->preview_source);
        s->preview_source = 0;
    }
    redraw_light(s);
}

// one of the settings of an effect got changed. these live on the pc and count at once: written to the config file,
// where the engine notices by itself. no APPLY, the device never hears of them
void on_fx_option(GtkWidget *w, gpointer data)
{
    auto *s = static_cast<app_state *>(data);
    if (s->updating)
        return;
    const char *key = static_cast<const char *>(g_object_get_data(G_OBJECT(w), "rc-key"));
    int effect = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(w), "rc-effect")), value = 0;
    if (GTK_IS_COLOR_BUTTON(w)) {
        GdkRGBA c;
        gtk_color_chooser_get_rgba(GTK_COLOR_CHOOSER(w), &c);
        value = (static_cast<int>(c.red * 255 + 0.5) << 16) | (static_cast<int>(c.green * 255 + 0.5) << 8) | static_cast<int>(c.blue * 255 + 0.5);
    } else if (GTK_IS_FILE_CHOOSER(w)) {
        // a file: text, and not a number like the others
        gchar *file = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(w));
        int slot = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(w), "rc-slot"));
        rockcat_effect_text_set(s->info.product_id, static_cast<uint8_t>(s->edit_profile | slot), effect, key, file ? file : "");
        g_free(file);
        return;
    } else if (GTK_IS_SPIN_BUTTON(w)) {
        // typed in minutes, kept in seconds
        value = static_cast<int>(gtk_spin_button_get_value(GTK_SPIN_BUTTON(w)) * 60 + 0.5);
    } else if (GTK_IS_ENTRY(w)) {
        // (a spin button is an entry too, thats why this one comes after it)
        int slot = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(w), "rc-slot"));
        rockcat_effect_text_set(s->info.product_id, static_cast<uint8_t>(s->edit_profile | slot), effect, key, gtk_entry_get_text(GTK_ENTRY(w)));
        return;
    } else if (GTK_IS_RANGE(w)) {
        value = static_cast<int>(gtk_range_get_value(GTK_RANGE(w)) + 0.5);
    } else if (GTK_IS_COMBO_BOX(w)) {
        // (the id is the number of the choice, some may be left out of the list)
        const gchar *id = gtk_combo_box_get_active_id(GTK_COMBO_BOX(w));
        value = id ? std::atoi(id) : gtk_combo_box_get_active(GTK_COMBO_BOX(w));
    } else if (GTK_IS_TOGGLE_BUTTON(w)) {
        value = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(w));
    }
    // which profile slot: the profile, or the Easy-Shift layer of it (profile | ROCKCAT_SHIFT_LAYER)
    int slot = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(w), "rc-slot"));
    rockcat_effect_option_set(s->info.product_id, static_cast<uint8_t>(s->edit_profile | slot), effect, key, value);
    // a choice or a box decides which of the other settings count: the box gets made again with only those. later,
    // the control that called this is still in the middle of its signal
    if (GTK_IS_COMBO_BOX(w) || (GTK_IS_TOGGLE_BUTTON(w) && !GTK_IS_COLOR_BUTTON(w)))
        g_idle_add(
            [](gpointer d) {
                auto *app = static_cast<app_state *>(d);
                show_fx_options(app);
                show_es_options(app);
                return G_SOURCE_REMOVE;
            },
            s);
}

// under the settings of an effect that plays a file: what the engine had to say about the file, looked up once a
// second for as long as the label is there (the engine may be another program, the config file is how it tells)
struct file_note {
    app_state *app;
    GtkWidget *label;
    int effect, slot;
    guint timer;
};

gboolean file_note_tick(gpointer data)
{
    auto *n = static_cast<file_note *>(data);
    char text[512] = "";
    rockcat_effect_text_get(n->app->info.product_id, static_cast<uint8_t>(n->app->edit_profile | n->slot), n->effect, "error", text, sizeof text);
    gtk_label_set_text(GTK_LABEL(n->label), text);
    gtk_widget_set_visible(n->label, text[0] != 0);
    return G_SOURCE_CONTINUE;
}

void file_note_gone(gpointer data, GObject *)
{
    auto *n = static_cast<file_note *>(data);
    g_source_remove(n->timer);
    delete n;
}

// fills a box with one control for every setting the library lists for that effect (or for the idle animation, which
// is asked for the same way). built from the list, so a new setting shows up here without anybody touching the gui.
// says how many there were
int fill_options(app_state *s, GtkWidget *box, int effect, int slot = 0, const char *skip = nullptr)
{
    GList *old = gtk_container_get_children(GTK_CONTAINER(box));
    for (GList *c = old; c; c = c->next)
        gtk_widget_destroy(GTK_WIDGET(c->data));
    g_list_free(old);
    const rockcat_effect_option *options = nullptr;
    int n = rockcat_effect_options_for(s->caps, effect, &options);
    if (n <= 0)
        return 0;
    bool busy = s->updating;
    s->updating = true;
    GtkWidget *grid = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(grid), 12);
    gtk_grid_set_row_spacing(GTK_GRID(grid), 6);
    bool has_file = false;
    for (int i = 0; i < n; ++i) {
        const rockcat_effect_option &o = options[i];
        // (one that has a control of its own somewhere else)
        if (skip && std::strcmp(o.key, skip) == 0)
            continue;
        // a colour means nothing to a board that only knows on and off, the brightness ones still do
        if (o.kind == ROCKCAT_OPTION_COLOR && one_colour(s))
            continue;
        // which colours a wave or a fire takes, the engine decides that for these boards (see engine.cpp, fit)
        if (one_colour(s) && std::strcmp(o.key, "colours") == 0)
            continue;
        // one that does nothing with the others as they are (a colour for "one colour" while key colours are picked)
        if (!rockcat_effect_option_applies(s->caps, s->info.product_id, static_cast<uint8_t>(s->edit_profile | slot), effect, o.key))
            continue;
        // "Volume only" of the equalizer on such a board: no colours, no rainbow. the way it shows stays (brightness or
        // a bar, the colour ways become brightness, see engine.cpp fit)
        if (one_colour(s) && std::strncmp(o.key, "v_", 2) == 0 && std::strcmp(o.key, "v_fade") != 0 &&
            std::strcmp(o.key, "v_floor") != 0 && std::strcmp(o.key, "v_style") != 0 && std::strcmp(o.key, "v_flip") != 0)
            continue;
        int value = rockcat_effect_option_get(s->info.product_id, static_cast<uint8_t>(s->edit_profile | slot), effect, o.key);
        GtkWidget *w = nullptr;
        const char *signal = "value-changed", *text = o.label;
        // how long until the board goes idle: a number to type, in minutes, and half a minute is 0.5. a slider over
        // half an hour of seconds was no way to pick either 20 seconds or 20 minutes
        const bool minutes = o.kind == ROCKCAT_OPTION_RANGE && std::strcmp(o.key, "idle_after") == 0;
        switch (minutes ? -1 : static_cast<int>(o.kind)) {
        case -1:
            w = gtk_spin_button_new_with_range(o.min / 60.0, o.max / 60.0, 0.5);
            gtk_spin_button_set_digits(GTK_SPIN_BUTTON(w), 2);
            gtk_spin_button_set_value(GTK_SPIN_BUTTON(w), value / 60.0);
            gtk_widget_set_tooltip_text(w, "Minutes without a key press. 0.5 is half a minute, 0.1 is six seconds");
            gtk_widget_set_halign(w, GTK_ALIGN_START);
            text = "After minutes";
            break;
        case ROCKCAT_OPTION_RANGE:
            w = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, o.min, o.max, 1);
            gtk_scale_set_value_pos(GTK_SCALE(w), GTK_POS_RIGHT);
            gtk_range_set_value(GTK_RANGE(w), value);
            gtk_widget_set_hexpand(w, TRUE);
            break;
        case ROCKCAT_OPTION_COLOR: {
            GdkRGBA c{((value >> 16) & 0xff) / 255.0, ((value >> 8) & 0xff) / 255.0, (value & 0xff) / 255.0, 1};
            w = gtk_color_button_new_with_rgba(&c);
            add_class(w, "rc-swatch");
            gtk_widget_set_halign(w, GTK_ALIGN_START);
            signal = "color-set";
            break;
        }
        case ROCKCAT_OPTION_TOGGLE:
            w = gtk_check_button_new_with_label(o.label);
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(w), value != 0);
            signal = "toggled";
            break;
        case ROCKCAT_OPTION_TEXT: {
            char line[1024] = "";
            rockcat_effect_text_get(s->info.product_id, static_cast<uint8_t>(s->edit_profile | slot), effect, o.key, line, sizeof line);
            w = gtk_entry_new();
            // (200 letters are 800 bytes at worst, that fits the line above)
            gtk_entry_set_max_length(GTK_ENTRY(w), 200);
            gtk_entry_set_text(GTK_ENTRY(w), line);
            gtk_entry_set_placeholder_text(GTK_ENTRY(w), o.choices);
            gtk_widget_set_hexpand(w, TRUE);
            signal = "changed";
            break;
        }
        case ROCKCAT_OPTION_FILE: {
            w = gtk_file_chooser_button_new(o.label, GTK_FILE_CHOOSER_ACTION_OPEN);
            if (o.choices && *o.choices) {
                GtkFileFilter *only = gtk_file_filter_new();
                gtk_file_filter_set_name(only, o.choices);
                gtk_file_filter_add_pattern(only, o.choices);
                gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(w), only);
            }
            char file[1024] = "";
            if (rockcat_effect_text_get(s->info.product_id, static_cast<uint8_t>(s->edit_profile | slot), effect, o.key, file, sizeof file) > 0)
                gtk_file_chooser_set_filename(GTK_FILE_CHOOSER(w), file);
            gtk_widget_set_hexpand(w, TRUE);
            signal = "file-set";
            has_file = true;
            break;
        }
        case ROCKCAT_OPTION_CHOICE: {
            // only the choices that mean something on this device (no rainbow on a board with one colour). the id is
            // the number the library knows the choice by, so leaving some out does not shift the others
            w = gtk_combo_box_text_new();
            gchar **names = g_strsplit(o.choices ? o.choices : "", "|", -1);
            int shown = 0;
            for (int n = 0; names[n]; ++n) {
                if (!rockcat_effect_choice_applies(s->caps, effect, o.key, n))
                    continue;
                char id[16];
                std::snprintf(id, sizeof id, "%d", n);
                gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(w), id, names[n]);
                ++shown;
            }
            g_strfreev(names);
            char id[8];
            std::snprintf(id, sizeof id, "%d", value);
            if (!gtk_combo_box_set_active_id(GTK_COMBO_BOX(w), id))
                gtk_combo_box_set_active(GTK_COMBO_BOX(w), 0);
            // nothing left to choose between: no control at all
            if (shown < 2) {
                gtk_widget_destroy(w);
                w = nullptr;
            }
            signal = "changed";
            break;
        }
        }
        if (!w)
            continue;
        g_object_set_data(G_OBJECT(w), "rc-key", const_cast<char *>(o.key));
        g_object_set_data(G_OBJECT(w), "rc-effect", GINT_TO_POINTER(effect));
        g_object_set_data(G_OBJECT(w), "rc-slot", GINT_TO_POINTER(slot));
        g_object_set_data(G_OBJECT(w), "rc-no-autoapply", GINT_TO_POINTER(1));
        g_signal_connect(w, signal, G_CALLBACK(on_fx_option), s);
        if (o.kind == ROCKCAT_OPTION_TOGGLE) {
            gtk_grid_attach(GTK_GRID(grid), w, 0, i, 2, 1);
        } else {
            GtkWidget *name = label(text);
            gtk_label_set_line_wrap(GTK_LABEL(name), TRUE);
            gtk_label_set_max_width_chars(GTK_LABEL(name), 16);
            gtk_grid_attach(GTK_GRID(grid), name, 0, i, 1, 1);
            gtk_grid_attach(GTK_GRID(grid), w, 1, i, 1, 1);
        }
    }
    if (has_file) {
        auto *note = new file_note{s, label("", "rc-hint"), effect, slot, 0};
        gtk_label_set_line_wrap(GTK_LABEL(note->label), TRUE);
        gtk_label_set_max_width_chars(GTK_LABEL(note->label), 40);
        gtk_label_set_selectable(GTK_LABEL(note->label), TRUE);
        gtk_widget_set_no_show_all(note->label, TRUE);
        gtk_grid_attach(GTK_GRID(grid), note->label, 0, n, 2, 1);
        if (effect == ROCKCAT_EFFECT_LUA) {
            GtkWidget *how = label("render(t, dt) is called for every frame, key(i, down, t) for every key. set(i, r, g, b) and "
                                   "get(i) change and read a key, keys[i].x / .y say where it sits, hsv(h, s, v) makes a colour, "
                                   "audio(band) listens (say use_audio = true). The file is read again whenever it changes. "
                                   "More in docs/lua-effects.md.", "rc-hint");
            gtk_label_set_line_wrap(GTK_LABEL(how), TRUE);
            gtk_label_set_max_width_chars(GTK_LABEL(how), 40);
            gtk_grid_attach(GTK_GRID(grid), how, 0, n + 1, 2, 1);
        }
        note->timer = g_timeout_add(1000, file_note_tick, note);
        g_object_weak_ref(G_OBJECT(note->label), file_note_gone, note);
        file_note_tick(note);
    }
    gtk_container_add(GTK_CONTAINER(box), grid);
    s->updating = busy;
    return n;
}

// (a panel that can stay away is kept out of show_all, which means its insides get shown by hand)
void show_panel(GtkWidget *panel, bool visible)
{
    gtk_widget_set_visible(panel, visible);
    if (!visible)
        return;
    GList *inside = gtk_container_get_children(GTK_CONTAINER(panel));
    for (GList *c = inside; c; c = c->next)
        gtk_widget_show_all(GTK_WIDGET(c->data));
    g_list_free(inside);
}

// the button in the idle animation box: the engine plays it once on the keyboard and wakes up again
void on_idle_fx_preview(GtkButton *, gpointer data)
{
    auto *s = static_cast<app_state *>(data);
    rockcat_effect_idle_preview(s->info.product_id, static_cast<uint8_t>(s->edit_profile));
    if (s->edit_profile != s->active_profile)
        set_status(s, "The preview plays on the active profile, this one is not it", "connected");
}

// the effect of the Easy-Shift layer: its colours standing still, or one of the effects the pc draws, with its own settings
void show_es_options(app_state *s)
{
    if (!s->es_panel)
        return;
    const bool painting_it = s->kb_layer == 1;
    gtk_widget_set_visible(s->es_panel, painting_it);
    if (!painting_it)
        return;
    int effect = rockcat_shift_layer_effect(s->info.product_id, static_cast<uint8_t>(s->edit_profile));
    bool busy = s->updating;
    s->updating = true;
    char id[8];
    std::snprintf(id, sizeof id, "%d", effect);
    if (!gtk_combo_box_set_active_id(GTK_COMBO_BOX(s->es_effect), id))
        gtk_combo_box_set_active(GTK_COMBO_BOX(s->es_effect), 0);
    s->updating = busy;
    fill_options(s, s->es_box, effect, ROCKCAT_SHIFT_LAYER);
    // (out of show_all, so its insides get shown by hand)
    GList *inside = gtk_container_get_children(GTK_CONTAINER(s->es_panel));
    for (GList *c = inside; c; c = c->next)
        gtk_widget_show_all(GTK_WIDGET(c->data));
    g_list_free(inside);
}

static void on_es_effect(GtkComboBox *combo, gpointer data)
{
    auto *s = static_cast<app_state *>(data);
    const char *id = gtk_combo_box_get_active_id(combo);
    if (s->updating || !id)
        return;
    rockcat_shift_layer_set_effect(s->info.product_id, static_cast<uint8_t>(s->edit_profile), std::atoi(id));
    show_es_options(s);
}

void show_fx_options(app_state *s);

// RESET under the settings of an effect: that effect back to how it comes, on this device and this profile
void on_fx_reset(GtkButton *, gpointer data)
{
    auto *s = static_cast<app_state *>(data);
    rockcat_effect_options_reset(s->info.product_id, static_cast<uint8_t>(s->edit_profile), current_effect(s));
    show_fx_options(s);
}

// RESET ALL: every effect the engine draws and the idle animation, after asking. this device and this profile only,
// other devices and the other profiles keep theirs
void on_fx_reset_all(GtkButton *, gpointer data)
{
    auto *s = static_cast<app_state *>(data);
    GtkWidget *ask = gtk_message_dialog_new(GTK_WINDOW(s->window), GTK_DIALOG_MODAL, GTK_MESSAGE_WARNING, GTK_BUTTONS_NONE,
                                            "Reset the settings of all engine effects?");
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(ask),
                                             "Every effect the Effects Engine draws and its idle animation go back to how they come: speeds, "
                                             "colours, the picked gif and script. Only for %s, profile %d. Other devices and profiles keep "
                                             "their settings. This cannot be undone.",
                                             s->info.name, s->edit_profile + 1);
    gtk_dialog_add_buttons(GTK_DIALOG(ask), "CANCEL", GTK_RESPONSE_CANCEL, "RESET ALL", GTK_RESPONSE_ACCEPT, nullptr);
    gtk_dialog_set_default_response(GTK_DIALOG(ask), GTK_RESPONSE_CANCEL);
    add_class(ask, "rockcat");
    const bool yes = gtk_dialog_run(GTK_DIALOG(ask)) == GTK_RESPONSE_ACCEPT;
    gtk_widget_destroy(ask);
    if (!yes)
        return;
    rockcat_effect_options_reset(s->info.product_id, static_cast<uint8_t>(s->edit_profile), ROCKCAT_EFFECT_OPTIONS_ALL);
    show_fx_options(s);
    set_status(s, "Engine effect settings of this profile reset", "connected");
}

// RESET DEVICE: what the device itself keeps about its lights on this profile, back to something plain, after asking.
// nobody has the factory values of every device, so its the same sensible start for all of them: fully lit, full
// brightness, every light on in ROCCAT blue, the idle settings the keyboards come with. goes into the profile being
// edited like any other change, the device gets it with SAVE TO DEVICE (or at once with auto apply)
void on_light_reset_device(GtkButton *, gpointer data)
{
    auto *s = static_cast<app_state *>(data);
    if (!s->profile || !s->caps)
        return;
    GtkWidget *ask = gtk_message_dialog_new(GTK_WINDOW(s->window), GTK_DIALOG_MODAL, GTK_MESSAGE_WARNING, GTK_BUTTONS_NONE,
                                            "Reset the illumination settings of the device?");
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(ask),
                                             "Effect, speed, brightness, the colours of all lights and what happens when idle go back to "
                                             "a plain start: fully lit, full brightness, everything on in blue. Only for %s, profile %d. "
                                             "The Effects Engine and its settings are not touched. The colours you have now are gone "
                                             "once this is saved to the device.",
                                             s->info.name, s->edit_profile + 1);
    gtk_dialog_add_buttons(GTK_DIALOG(ask), "CANCEL", GTK_RESPONSE_CANCEL, "RESET DEVICE", GTK_RESPONSE_ACCEPT, nullptr);
    gtk_dialog_set_default_response(GTK_DIALOG(ask), GTK_RESPONSE_CANCEL);
    add_class(ask, "rockcat");
    const bool yes = gtk_dialog_run(GTK_DIALOG(ask)) == GTK_RESPONSE_ACCEPT;
    gtk_widget_destroy(ask);
    if (!yes)
        return;
    rockcat_profile *p = s->profile;
    const rockcat_caps *caps = s->caps;
    // (whatever a device does not have says so and is skipped)
    const uint64_t own = caps->effects & ~caps->software_effects;
    const int plain = (own >> ROCKCAT_EFFECT_FULLY_LIT) & 1 ? ROCKCAT_EFFECT_FULLY_LIT : -1;
    if (plain >= 0 && rockcat_profile_set_hardware_effect(p, plain) == ROCKCAT_ERR_UNSUPPORTED && !is_kone(s))
        rockcat_profile_set_int(p, ROCKCAT_SET_EFFECT, plain);
    rockcat_profile_set_int(p, ROCKCAT_SET_BRIGHTNESS, 255);
    rockcat_profile_set_int(p, ROCKCAT_SET_EFFECT_SPEED, std::min(caps->effect_speed_max, std::max(caps->effect_speed_min, 2)));
    rockcat_profile_set_int(p, ROCKCAT_SET_COLOR_FLOW, 0);
    rockcat_profile_set_int(p, ROCKCAT_SET_IDLE_MINUTES, caps->kind == ROCKCAT_KIND_MOUSE ? 5 : 15);
    rockcat_profile_set_int(p, ROCKCAT_SET_IDLE_BRIGHTNESS, 102);
    rockcat_profile_set_int(p, ROCKCAT_SET_IDLE_STYLE, ROCKCAT_IDLE_DIM);
    rockcat_profile_set_int(p, ROCKCAT_SET_MACRO_FEEDBACK, 1);
    for (int led = 0; led < caps->led_count; ++led)
        rockcat_profile_set_led(p, led, rockcat_color{255, 0, 100, 250}, 1);
    fill(s);
    update_effect_ui(s);
    update_view_preview(s);
    update_keyboard_preview(s);
    show_fx_options(s);
    set_status(s, "Illumination reset, press SAVE TO DEVICE to write it", nullptr);
    schedule_auto_apply(s);
}

// the boxes with the settings of the effect that is picked, and of the idle animation next to it. called whenever the
// effect or the profile changes, the controls get made again with the values of that profile
void show_fx_options(app_state *s)
{
    if (!s->fx_panel || !s->effect)
        return;
    const int effect = current_effect(s);
    const bool ours = engine_draws(s);
    const bool any = ours && fill_options(s, s->fx_box, effect) > 0;
    if (any) {
        // (fill_options empties the box first, so these get made again with it)
        // (the one for all effects sits at the very bottom, in the DANGER ZONE)
        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        GtkWidget *one = gtk_button_new_with_label("RESET THIS EFFECT");
        gtk_widget_set_tooltip_text(one, "The settings above back to how they come");
        g_signal_connect(one, "clicked", G_CALLBACK(on_fx_reset), s);
        gtk_box_pack_start(GTK_BOX(row), one, FALSE, FALSE, 0);
        gtk_widget_set_margin_top(row, 10);
        gtk_container_add(GTK_CONTAINER(s->fx_box), row);
    }
    show_panel(s->fx_panel, any);
    // what happens when nobody types goes with the effect: a keyboard does not go idle by itself while the engine sends
    // it frames, so with the engine on the engine does that too, and WHEN IDLE (HARDWARE) is what counts without it
    if (s->idle_fx_panel) {
        gtk_label_set_text(GTK_LABEL(s->idle_fx_note),
                           s->idle_panel ? "Handled by this host's Rockcat Swarm along with the effect. Falls back to the hardware one "
                                           "(WHEN IDLE) if unavailable."
                                         : "Handled by this host's Rockcat Swarm along with the effect. The keyboard has none of its own.");
        if (ours)
            fill_options(s, s->idle_fx_box, ROCKCAT_EFFECT_OPTIONS_IDLE);
        show_panel(s->idle_fx_panel, ours);
    }
    if (s->idle_hw_note)
        gtk_widget_set_visible(s->idle_hw_note, ours);
}

// the Effects Engine box got ticked or unticked: its effect list comes and goes with it, and so do the settings
void on_fx_toggled(GtkToggleButton *b, gpointer data)
{
    auto *s = static_cast<app_state *>(data);
    if (s->fx_effect_row)
        gtk_widget_set_visible(s->fx_effect_row, gtk_toggle_button_get_active(b));
    update_effect_ui(s);
    update_view_preview(s);
    update_keyboard_preview(s);
    show_fx_options(s);
}

void on_effect_changed(GtkComboBox *, gpointer data)
{
    update_effect_ui(static_cast<app_state *>(data));
    update_view_preview(static_cast<app_state *>(data));
    update_keyboard_preview(static_cast<app_state *>(data));
    show_fx_options(static_cast<app_state *>(data));
}

void on_flow_toggled(GtkToggleButton *, gpointer data)
{
    update_view_preview(static_cast<app_state *>(data));
    update_keyboard_preview(static_cast<app_state *>(data));
}

static void on_flow_way(GtkComboBox *, gpointer data)
{
    update_keyboard_preview(static_cast<app_state *>(data));
}

void on_theme_changed(GtkComboBox *, gpointer data)
{
    auto *s = static_cast<app_state *>(data);
    for (GtkWidget *w : s->theme_swatches)
        gtk_widget_queue_draw(w);
    redraw_light(s);
}

gboolean on_draw_swatch(GtkWidget *w, cairo_t *cr, gpointer data)
{
    auto *s = static_cast<app_state *>(data);
    int slot = 0;
    for (int i = 0; i < 3; ++i)
        if (s->theme_swatches[i] == w)
            slot = i;
    rockcat_color c[3];
    int th = combo_type(s->theme);
    rockcat_aimo_theme(th < 0 ? 0 : th, c);
    double W = gtk_widget_get_allocated_width(w), H = gtk_widget_get_allocated_height(w);
    rounded_rect(cr, 1, 1, W - 2, H - 2, 3);
    cairo_set_source_rgb(cr, c[slot].r / 255.0, c[slot].g / 255.0, c[slot].b / 255.0);
    cairo_fill_preserve(cr);
    cairo_set_source_rgb(cr, 0, 0, 0);
    cairo_stroke(cr);
    return FALSE;
}

// Status line under the effect: who is drawing the active profile's lighting.
void set_engine_label(app_state *s)
{
    if (!s->engine_label)
        return;
    if (!s->engine) {
        gtk_label_set_text(GTK_LABEL(s->engine_label),
                           s->engine_busy ? "Lighting engine: handled by `rockcat-cli engine` / the rockcat-engine service"
                                          : "Lighting engine: not running");
        return;
    }
    rockcat_engine_status st;
    rockcat_engine_get_status(s->engine, &st);
    char msg[160];
    if (st.last_error != ROCKCAT_OK)
        std::snprintf(msg, sizeof msg, "Lighting engine: %s", rockcat_strerror(st.last_error));
    else if (st.profile == 0xff)
        std::snprintf(msg, sizeof msg, "Lighting engine: starting\u2026");
    else {
        const char *n = rockcat_effect_name(st.effect);
        std::snprintf(msg, sizeof msg, "Active profile %d: %s, %s", st.profile + 1, n ? n : "?",
                      st.rendering ? "drawn by rockcat" : "drawn by the mouse");
    }
    gtk_label_set_text(GTK_LABEL(s->engine_label), msg);
}

// The GUI runs the engine for as long as it is open (window or tray); it idles
// while the active profile is drawn by the mouse. If another engine (CLI or
// the user service) holds the lock, retry every few seconds.
void start_engine(app_state *s)
{
    if (s->engine)
        return;
    int r = rockcat_engine_start(nullptr, ROCKCAT_ENGINE_AUTO, &s->engine);
    if (r != ROCKCAT_OK)
        s->engine = nullptr;
    s->engine_busy = r == ROCKCAT_ERR_BUSY;
    set_engine_label(s);
}

gboolean engine_tick(gpointer data)
{
    auto *s = static_cast<app_state *>(data);
    if (!s->engine && ++s->engine_retry % 10 == 0)
        start_engine(s);
    set_engine_label(s);
    // a key set to "open driver" on any keyboard: thats us
    bool open = false;
    for (auto &kb : s->kb_engines)
        open = rockcat_engine_driver_key(kb.second) > 0 || open;
    if (open)
        show_window(s);
    update_bluetooth(s);
    // three questions to the dongle and the engine has to wait for them, so not all the time
    int every = 0;
    if (s->dev && s->has_dongle && rockcat_tuning_get(s->info.product_id, ROCKCAT_TUNING_SIGNAL_CHECK, &every, nullptr, nullptr, nullptr) == ROCKCAT_OK &&
        every && ++s->signal_tick >= 2 * every) {
        s->signal_tick = 0;
        update_signal(s);
    }
    return G_SOURCE_CONTINUE;
}

void on_shift_toggled(GObject *, GParamSpec *, gpointer data)
{
    auto *s = static_cast<app_state *>(data);
    if (s->updating)
        return;
    // a custom Easy-Shift colour needs the engine to draw
    if (gtk_switch_get_active(GTK_SWITCH(s->shift_enable)) && s->fx_on)
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(s->fx_on), TRUE);
    update_effect_ui(s);
}

// the values a 0 to 255 setting really keeps, asked of a throwaway copy of the profile. empty when it keeps them all (or
// nearly), a handful when the device only has steps (the Isku: off and 1 to 5)
static std::vector<int> setting_levels(app_state *s, rockcat_setting which)
{
    std::vector<int> levels;
    rockcat_profile *p = rockcat_profile_clone(s->profile);
    if (!p)
        return levels;
    for (int v = 0; v < 256; ++v) {
        int got = -1;
        if (rockcat_profile_set_int(p, which, v) == ROCKCAT_OK && rockcat_profile_get_int(p, which, &got) == ROCKCAT_OK &&
            std::find(levels.begin(), levels.end(), got) == levels.end())
            levels.push_back(got);
    }
    rockcat_profile_free(p);
    std::sort(levels.begin(), levels.end());
    if (levels.size() > 16)
        levels.clear();
    return levels;
}

static const std::vector<int> *levels_of(GtkRange *r)
{
    return static_cast<const std::vector<int> *>(g_object_get_data(G_OBJECT(r), "rc-levels"));
}

// dragging or keys land on the nearest level the device has
static gboolean on_level_change(GtkRange *r, GtkScrollType, gdouble value, gpointer)
{
    const std::vector<int> &lv = *levels_of(r);
    int best = lv.front();
    for (int l : lv)
        if (std::fabs(l - value) < std::fabs(best - value))
            best = l;
    gtk_range_set_value(r, best);
    return TRUE;
}

// the number over the slider: Off, then the step the device counts in
static gchar *on_level_format(GtkScale *scale, gdouble value, gpointer)
{
    const std::vector<int> &lv = *levels_of(GTK_RANGE(scale));
    for (size_t i = 0; i < lv.size(); ++i)
        if (static_cast<int>(value + 0.5) == lv[i])
            return i == 0 && lv[i] == 0 ? g_strdup("Off") : g_strdup_printf("%d", static_cast<int>(i));
    return g_strdup_printf("%d", static_cast<int>(value));
}

// a 0 to 255 slider for a brightness. when the device only has a few steps, it snaps to them and counts them
static GtkWidget *brightness_scale(app_state *s, rockcat_setting which)
{
    GtkWidget *w = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, 0, 255, 1);
    gtk_widget_set_hexpand(w, TRUE);
    std::vector<int> lv = setting_levels(s, which);
    if (lv.size() < 2)
        return w;
    for (int l : lv)
        gtk_scale_add_mark(GTK_SCALE(w), l, GTK_POS_BOTTOM, nullptr);
    gtk_range_set_increments(GTK_RANGE(w), lv[1] - lv[0], lv[1] - lv[0]);
    g_object_set_data_full(G_OBJECT(w), "rc-levels", new std::vector<int>(lv),
                           [](gpointer d) { delete static_cast<std::vector<int> *>(d); });
    g_signal_connect(w, "change-value", G_CALLBACK(on_level_change), nullptr);
    g_signal_connect(w, "format-value", G_CALLBACK(on_level_format), nullptr);
    return w;
}

GtkWidget *build_illumination_page(app_state *s)
{
    const rockcat_caps *caps = s->caps;
    // the engine, the AIMO theme and the Easy-Shift colour all hang on the pc drawing effects, which only some devices need
    // (other devices have effects the pc draws too, but their engine needs none of these controls: it just follows the profile)
    const bool engine = is_kone(s);
    GtkWidget *page = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 14);
    gtk_container_set_border_width(GTK_CONTAINER(page), 16);

    if (s->view && !is_keyboard(s)) {
        // the picture of the mouse with its lights in the colours picked on the right
        s->mouse_light = gtk_drawing_area_new();
        int w = 0, h = 0;
        // same size and place as on the button page
        view_size(s->view, MOUSE_VIEW_HEIGHT, &w, &h);
        gtk_widget_set_size_request(s->mouse_light, w, h);
        gtk_widget_set_hexpand(s->mouse_light, TRUE);
        gtk_widget_set_vexpand(s->mouse_light, TRUE);
        g_signal_connect(s->mouse_light, "draw", G_CALLBACK(on_draw_view_lights), s);
        gtk_box_pack_start(GTK_BOX(page), s->mouse_light, TRUE, TRUE, 0);
    }

    GtkWidget *right = gtk_box_new(GTK_ORIENTATION_VERTICAL, 14);

    // effect
    GtkWidget *eg = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(eg), 12);
    gtk_grid_set_row_spacing(GTK_GRID(eg), 8);
    int row = 0;
    // a light that only knows how bright it is (Isku) gets no effect list at all
    if (caps->effects || engine) {
        // two lists where the device has effects of its own and the engine has more: this one only has what the
        // device does by itself, the engine's come further down
        const bool two = two_effect_choices(s);
        s->effect = gtk_combo_box_text_new();
        for (int e = 0; e < ROCKCAT_EFFECT_COUNT; ++e) {
            const char *name = rockcat_effect_name(static_cast<uint8_t>(e));
            if (!name || !((caps->effects >> e) & 1) || (two && pc_only(s, e)))
                continue;
            char id[8], text[64];
            std::snprintf(id, sizeof id, "%d", e);
            std::snprintf(text, sizeof text, pc_only(s, e) ? "%s  (engine)" : "%s", name);
            gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(s->effect), id, text);
        }
        g_signal_connect(s->effect, "changed", G_CALLBACK(on_effect_changed), s);
        GtkWidget *effbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
        gtk_box_pack_start(GTK_BOX(effbox), s->effect, TRUE, TRUE, 0);
        gtk_grid_attach(GTK_GRID(eg), label(two ? "HARDWARE EFFECT" : "EFFECT"), 0, row, 1, 1);
        gtk_grid_attach(GTK_GRID(eg), effbox, 1, row++, 1, 1);
    }
    if (has_setting(s, ROCKCAT_SET_EFFECT_SPEED)) {
        s->speed = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, caps->effect_speed_min, caps->effect_speed_max, 1);
        gtk_widget_set_hexpand(s->speed, TRUE);
        g_signal_connect(s->speed, "value-changed", G_CALLBACK(on_light_changed), s);
        gtk_grid_attach(GTK_GRID(eg), label("SPEED"), 0, row, 1, 1);
        gtk_grid_attach(GTK_GRID(eg), s->speed, 1, row++, 1, 1);
    }
    if (has_setting(s, ROCKCAT_SET_EFFECT_COLOR)) {
        s->effect_color = gtk_combo_box_text_new();
        for (int i = 0; const char *name = rockcat_effect_color(i, nullptr); ++i)
            gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(s->effect_color), std::to_string(i).c_str(), name);
        g_signal_connect(s->effect_color, "changed", G_CALLBACK(on_flow_way), s);
        gtk_grid_attach(GTK_GRID(eg), label("EFFECT COLOUR"), 0, row, 1, 1);
        gtk_grid_attach(GTK_GRID(eg), s->effect_color, 1, row++, 1, 1);
    }
    if (has_setting(s, ROCKCAT_SET_EFFECT_DIRECTION)) {
        s->effect_direction = gtk_combo_box_text_new();
        const std::pair<int, const char *> ways[] = {{ROCKCAT_FLOW_RIGHT, "To the right"}, {ROCKCAT_FLOW_LEFT, "To the left"},
                                                     {ROCKCAT_FLOW_UP, "Upwards"}, {ROCKCAT_FLOW_DOWN, "Downwards"}};
        for (const auto &w : ways)
            gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(s->effect_direction), std::to_string(w.first).c_str(), w.second);
        g_signal_connect(s->effect_direction, "changed", G_CALLBACK(on_flow_way), s);
        gtk_grid_attach(GTK_GRID(eg), label("DIRECTION"), 0, row, 1, 1);
        gtk_grid_attach(GTK_GRID(eg), s->effect_direction, 1, row++, 1, 1);
    }
    if (has_setting(s, ROCKCAT_SET_LIGHT_MOVEMENT)) {
        s->light_movement = gtk_combo_box_text_new();
        const char *const ways[] = {"None", "Clockwise", "Counterclockwise", "Up and down", "Left and right"};
        for (int i = 0; i < 5; ++i)
            gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(s->light_movement), std::to_string(i).c_str(), ways[i]);
        gtk_widget_set_tooltip_text(s->light_movement, "The lights take turns doing the effect, in this order");
        g_signal_connect(s->light_movement, "changed", G_CALLBACK(on_flow_way), s);
        gtk_grid_attach(GTK_GRID(eg), label("MOVEMENT"), 0, row, 1, 1);
        gtk_grid_attach(GTK_GRID(eg), s->light_movement, 1, row++, 1, 1);
    }
    if (has_setting(s, ROCKCAT_SET_RANDOM_COLORS)) {
        s->random_colors = gtk_check_button_new_with_label("The mouse picks the colours itself");
        gtk_widget_set_tooltip_text(s->random_colors, "Random colours, in place of the ones picked for its lights");
        g_signal_connect(s->random_colors, "toggled", G_CALLBACK(on_flow_toggled), s);
        gtk_grid_attach(GTK_GRID(eg), label("RANDOM COLOURS"), 0, row, 1, 1);
        gtk_grid_attach(GTK_GRID(eg), s->random_colors, 1, row++, 1, 1);
    }
    if (has_setting(s, ROCKCAT_SET_BRIGHTNESS)) {
        s->brightness = brightness_scale(s, ROCKCAT_SET_BRIGHTNESS);
        g_signal_connect(s->brightness, "value-changed", G_CALLBACK(on_light_changed), s);
        gtk_grid_attach(GTK_GRID(eg), label("BRIGHTNESS"), 0, row, 1, 1);
        gtk_grid_attach(GTK_GRID(eg), s->brightness, 1, row++, 1, 1);
    }
    // a device that knows more than on and off keeps the last way there is, any other makes a plain "on" of it
    int way_kept = 0;
    if (has_setting(s, ROCKCAT_SET_COLOR_FLOW))
        if (rockcat_profile *probe = rockcat_profile_clone(s->profile)) {
            rockcat_profile_set_int(probe, ROCKCAT_SET_COLOR_FLOW, ROCKCAT_FLOW_RIGHT);
            rockcat_profile_get_int(probe, ROCKCAT_SET_COLOR_FLOW, &way_kept);
            rockcat_profile_free(probe);
        }
    if (way_kept == ROCKCAT_FLOW_RIGHT) {
        s->flow_way = gtk_combo_box_text_new();
        const char *const ways[] = {"Off", "All lights together", "Upwards", "Downwards", "To the left", "To the right"};
        for (int i = 0; i < 6; ++i) {
            char id[8];
            std::snprintf(id, sizeof id, "%d", i);
            gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(s->flow_way), id, ways[i]);
        }
        gtk_widget_set_tooltip_text(s->flow_way, "The keyboard wanders through the colours by itself, in place of the colours picked for its lights");
        g_signal_connect(s->flow_way, "changed", G_CALLBACK(on_flow_way), s);
        gtk_grid_attach(GTK_GRID(eg), label("COLOUR FLOW"), 0, row, 1, 1);
        gtk_grid_attach(GTK_GRID(eg), s->flow_way, 1, row++, 1, 1);
    } else if (has_setting(s, ROCKCAT_SET_COLOR_FLOW)) {
        s->color_flow = gtk_check_button_new_with_label(is_keyboard(s) ? "The keyboard steps through the colours by itself"
                                                                       : "The mouse steps through the colours by itself");
        gtk_widget_set_tooltip_text(s->color_flow, "Done by the device, in visible steps. The effect \"Colour flow, smooth\" does the same without the steps, drawn by rockcat");
        g_signal_connect(s->color_flow, "toggled", G_CALLBACK(on_flow_toggled), s);
        gtk_grid_attach(GTK_GRID(eg), label("COLOUR FLOW"), 0, row, 1, 1);
        gtk_grid_attach(GTK_GRID(eg), s->color_flow, 1, row++, 1, 1);
    }
    if (has_setting(s, ROCKCAT_SET_COLOR_THEME)) {
        s->theme = gtk_combo_box_text_new();
        for (int i = 0; i < ROCKCAT_AIMO_THEMES; ++i) {
            char id[8], text[32];
            std::snprintf(id, sizeof id, "%d", i);
            std::snprintf(text, sizeof text, "Theme %d", i + 1);
            gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(s->theme), id, text);
        }
        g_signal_connect(s->theme, "changed", G_CALLBACK(on_theme_changed), s);
        GtkWidget *tb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        gtk_box_pack_start(GTK_BOX(tb), s->theme, FALSE, FALSE, 0);
        for (auto &sw : s->theme_swatches) {
            sw = gtk_drawing_area_new();
            gtk_widget_set_size_request(sw, 22, 22);
            g_signal_connect(sw, "draw", G_CALLBACK(on_draw_swatch), s);
            gtk_box_pack_start(GTK_BOX(tb), sw, FALSE, FALSE, 0);
        }
        gtk_grid_attach(GTK_GRID(eg), label("AIMO THEME"), 0, row, 1, 1);
        gtk_grid_attach(GTK_GRID(eg), tb, 1, row++, 1, 1);
    }
    if (engine) {
        s->engine_label = label("", "rc-hint");
        gtk_label_set_line_wrap(GTK_LABEL(s->engine_label), TRUE);
        gtk_label_set_max_width_chars(GTK_LABEL(s->engine_label), 60);
        gtk_grid_attach(GTK_GRID(eg), s->engine_label, 1, row++, 1, 1);
        GtkWidget *ehint = label("The Effects Engine runs while rockcat-swarm is open or in the tray; without the GUI use "
                                 "`rockcat-cli engine` or the rockcat-engine user service. While it draws, the mouse has "
                                 "AIMO stored. AIMO uses the colour theme instead of the per-LED colours.", "rc-hint");
        gtk_label_set_line_wrap(GTK_LABEL(ehint), TRUE);
        gtk_label_set_max_width_chars(GTK_LABEL(ehint), 60);
        gtk_grid_attach(GTK_GRID(eg), ehint, 0, row++, 2, 1);
    }
    if (two_effect_choices(s)) {
        s->fx_on = gtk_check_button_new_with_label("Enable Effects Engine");
        g_signal_connect(s->fx_on, "toggled", G_CALLBACK(on_fx_toggled), s);
        gtk_grid_attach(GTK_GRID(eg), s->fx_on, 0, row++, 2, 1);
        GtkWidget *hint = label("Lighting effects handled by this host's Rockcat Swarm. Falls back to the hardware effect "
                                "above if unavailable.", "rc-hint");
        gtk_label_set_line_wrap(GTK_LABEL(hint), TRUE);
        gtk_label_set_max_width_chars(GTK_LABEL(hint), 40);
        gtk_grid_attach(GTK_GRID(eg), hint, 0, row++, 2, 1);
        s->fx_effect = gtk_combo_box_text_new();
        for (int e = 0; e < ROCKCAT_EFFECT_COUNT; ++e) {
            const char *name = rockcat_effect_name(static_cast<uint8_t>(e));
            // what only the pc draws, and the keyboards own ones it can draw the same way
            if (!name || !((rockcat_engine_effects(caps) >> e) & 1) || !((caps->effects >> e) & 1))
                continue;
            char id[8];
            std::snprintf(id, sizeof id, "%d", e);
            gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(s->fx_effect), id, name);
        }
        gtk_combo_box_set_active(GTK_COMBO_BOX(s->fx_effect), 0);
        g_signal_connect(s->fx_effect, "changed", G_CALLBACK(on_effect_changed), s);
        // what only counts while the engine is on, in a box of its own so it can go away with it
        s->fx_effect_row = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
        GtkWidget *pick = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
        gtk_box_pack_start(GTK_BOX(pick), label("ENGINE EFFECT"), FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(pick), s->fx_effect, TRUE, TRUE, 0);
        gtk_box_pack_start(GTK_BOX(s->fx_effect_row), pick, FALSE, FALSE, 0);
        // (kept out of show_all so it can stay away, which means what is in it has to be shown by hand)
        GList *inside = gtk_container_get_children(GTK_CONTAINER(s->fx_effect_row));
        for (GList *c = inside; c; c = c->next)
            gtk_widget_show_all(GTK_WIDGET(c->data));
        g_list_free(inside);
        gtk_widget_set_no_show_all(s->fx_effect_row, TRUE);
        gtk_grid_attach(GTK_GRID(eg), s->fx_effect_row, 0, row++, 2, 1);
    } else if (!is_kone(s) && caps->software_effects) {
        GtkWidget *hint = label("The effects marked (engine) are drawn by rockcat-swarm, so they only run while it is open "
                                "or in the tray. Pick one, press APPLY, then play with its settings below.", "rc-hint");
        gtk_label_set_line_wrap(GTK_LABEL(hint), TRUE);
        gtk_label_set_max_width_chars(GTK_LABEL(hint), 40);
        gtk_grid_attach(GTK_GRID(eg), hint, 0, row++, 2, 1);
    }
    gtk_box_pack_start(GTK_BOX(right), box_panel(s->effect ? "LIGHTING EFFECT" : "LIGHT", eg), FALSE, FALSE, 0);
    if (caps->software_effects) {
        // filled by show_fx_options() with whatever the picked effect can be told. stays away for effects without settings
        s->fx_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
        s->fx_panel = box_panel("EFFECT SETTINGS (take effect at once)", s->fx_box);
        gtk_widget_set_no_show_all(s->fx_panel, TRUE);
        gtk_box_pack_start(GTK_BOX(right), s->fx_panel, FALSE, FALSE, 0);
    }
    if (caps->software_effects && is_keyboard(s) && rockcat_keyboard_tells_keys(caps)) {
        // the idle animation of the effects the pc draws. a thing of its own, the same whichever of them is on.
        // (only where keys can wake it up again, a mouse says nothing about being moved on the interface we listen to)
        s->idle_fx_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
        GtkWidget *ib = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
        s->idle_fx_note = label("", "rc-hint");
        gtk_label_set_line_wrap(GTK_LABEL(s->idle_fx_note), TRUE);
        gtk_label_set_max_width_chars(GTK_LABEL(s->idle_fx_note), 40);
        gtk_label_set_xalign(GTK_LABEL(s->idle_fx_note), 0);
        gtk_box_pack_start(GTK_BOX(ib), s->idle_fx_note, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(ib), s->idle_fx_box, FALSE, FALSE, 0);
        GtkWidget *play = gtk_button_new_with_label("PREVIEW");
        gtk_widget_set_tooltip_text(play, "Plays it once on the keyboard and on the picture, then wakes up again. Needs this profile to be the active one");
        gtk_widget_set_halign(play, GTK_ALIGN_START);
        g_signal_connect(play, "clicked", G_CALLBACK(on_idle_fx_preview), s);
        gtk_box_pack_start(GTK_BOX(ib), play, FALSE, FALSE, 0);
        // (only there while the engine draws, see show_fx_options)
        s->idle_fx_panel = box_panel("IDLE ANIMATION (ENGINE, takes effect at once)", ib);
        // what the keys do while Easy-Shift is held, shown when that layer is the one being painted on the left
        GtkWidget *eb = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
        s->es_effect = gtk_combo_box_text_new();
        gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(s->es_effect), "1", "Its colours, standing still");
        for (int e = 0; e < ROCKCAT_EFFECT_COUNT; ++e)
            if ((caps->software_effects >> e) & 1) {
                char eid[8];
                std::snprintf(eid, sizeof eid, "%d", e);
                gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(s->es_effect), eid, rockcat_effect_name(e));
            }
        g_object_set_data(G_OBJECT(s->es_effect), "rc-no-autoapply", GINT_TO_POINTER(1));
        g_signal_connect(s->es_effect, "changed", G_CALLBACK(on_es_effect), s);
        s->es_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
        gtk_box_pack_start(GTK_BOX(eb), s->es_effect, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(eb), s->es_box, FALSE, FALSE, 0);
        GtkWidget *eh = label("Uses the colours painted on the Easy-Shift layer. Takes effect at once, while rockcat runs.", "rc-hint");
        gtk_label_set_line_wrap(GTK_LABEL(eh), TRUE);
        gtk_label_set_xalign(GTK_LABEL(eh), 0);
        gtk_box_pack_start(GTK_BOX(eb), eh, FALSE, FALSE, 0);
        s->es_panel = box_panel("EASY-SHIFT EFFECT", eb);
        gtk_widget_set_no_show_all(s->es_panel, TRUE);
        gtk_box_pack_start(GTK_BOX(right), s->es_panel, FALSE, FALSE, 0);
        gtk_widget_set_no_show_all(s->idle_fx_panel, TRUE);
        gtk_box_pack_start(GTK_BOX(right), s->idle_fx_panel, FALSE, FALSE, 0);
    }

    // colours
    GtkWidget *cg = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(cg), 10);
    gtk_grid_set_row_spacing(GTK_GRID(cg), 4);
    const bool alpha = caps->features & ROCKCAT_HAS_LED_BRIGHTNESS;
    if (caps->led_count == 0) {
        // one light for the whole board, nothing to paint. a keyboard still gets its picture, every key in the one glow
        if (is_keyboard(s) && s->kb)
            s->colors_panel = box_panel("BACKLIGHT", build_keyboard_view(s));
    } else if (is_keyboard(s) && s->kb && light_zones(s)) {
        s->colors_panel = box_panel("LIGHT COLOURS", build_keyboard_view(s));
    } else if (is_keyboard(s) && s->kb && caps->led_count >= 64) {
        // the keyboard with every key in its colour, click keys and choose a colour. sits on top of everything else on this page
        s->colors_panel = box_panel(one_colour(s) ? "KEY LIGHTS" : "KEY COLOURS", build_keyboard_view(s));
    } else {
        const int leds = caps->led_count;
        s->led_color.assign(static_cast<size_t>(leds), nullptr);
        s->led_enable.assign(static_cast<size_t>(leds), nullptr);
        // the left lights in the left column and the right ones in the right, the way they sit on the mouse. whatever is
        // neither (a wheel) comes first. without any sides its simply one after the other
        auto side = [&](int led) {
            const std::string name = rockcat_led_label(caps, led);
            return name.find("eft") != std::string::npos ? 0 : name.find("ight") != std::string::npos ? 1 : -1;
        };
        int rows[2] = {0, 0}, middle = 0;
        bool sides = false;
        for (int i = 0; i < leds; ++i) {
            sides = sides || side(i) >= 0;
            middle += side(i) < 0;
        }
        rows[0] = rows[1] = (middle + 1) / 2;
        // the dock of the Kone XP Air counts once around: seen from the top its back row is the upper one
        const bool around = caps->kind == ROCKCAT_KIND_PAD && std::strstr(rockcat_led_label(caps, 0), "back");
        for (int i = 0, n = 0; i < leds; ++i) {
            const int at = sides ? side(i) : -1;
            const int col = (at < 0 ? n % 2 : at) * 3, r = around ? std::strstr(rockcat_led_label(caps, i), "front") != nullptr : at < 0 ? n / 2 : rows[at]++;
            n += at < 0;
            char t[40];
            std::snprintf(t, sizeof t, "%d  %s", i + 1, rockcat_led_label(caps, i));
            GtkWidget *en = s->led_enable[static_cast<size_t>(i)] = gtk_check_button_new();
            GtkWidget *cb = s->led_color[static_cast<size_t>(i)] = gtk_color_button_new();
            gtk_color_chooser_set_use_alpha(GTK_COLOR_CHOOSER(cb), alpha);
            add_class(cb, "rc-swatch");
            g_signal_connect(cb, "color-set", G_CALLBACK(on_light_changed), s);
            g_signal_connect(en, "toggled", G_CALLBACK(on_light_changed), s);
            gtk_grid_attach(GTK_GRID(cg), en, col, r, 1, 1);
            gtk_grid_attach(GTK_GRID(cg), cb, col + 1, r, 1, 1);
            // a light with one colour of its own (the Lua) only goes on and off. the button stays for sync.cpp, unseen
            if (one_colour(s))
                gtk_widget_set_no_show_all(cb, TRUE);
            gtk_grid_attach(GTK_GRID(cg), label(t), col + 2, r, 1, 1);
        }
        GtkWidget *gb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        s->group_color = gtk_color_button_new();
        gtk_color_chooser_set_use_alpha(GTK_COLOR_CHOOSER(s->group_color), alpha);
        GdkRGBA def{0, 0, 1, 1};
        gtk_color_chooser_set_rgba(GTK_COLOR_CHOOSER(s->group_color), &def);
        gtk_box_pack_start(GTK_BOX(gb), label("Set colour for:"), FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(gb), s->group_color, FALSE, FALSE, 0);
        // wheel and the two sides are how the leds of a Kone AIMO are laid out, any other mouse just gets "all"
        struct { const char *t; GCallback cb; bool kone_only; } groups[] = {
            {"ALL", G_CALLBACK(on_group_all), false}, {"WHEEL", G_CALLBACK(on_group_wheel), true},
            {"LEFT SIDE", G_CALLBACK(on_group_left), true}, {"RIGHT SIDE", G_CALLBACK(on_group_right), true}};
        for (const auto &g : groups) {
            if (g.kone_only && !is_kone(s))
                continue;
            GtkWidget *b = gtk_button_new_with_label(g.t);
            g_signal_connect(b, "clicked", g.cb, s);
            gtk_box_pack_start(GTK_BOX(gb), b, FALSE, FALSE, 0);
        }
        gtk_grid_attach(GTK_GRID(cg), gb, 0, (leds + 1) / 2, 6, 1);
        // (hidden and not thrown away: shell.cpp and the group buttons still talk to the colour button in there)
        if (one_colour(s))
            gtk_widget_set_no_show_all(gb, TRUE);
        s->colors_panel = box_panel(one_colour(s) ? "LIGHTS (checkbox = light on, they only have their own colour)"
                                    : alpha       ? "COLOURS (checkbox = LED enabled, alpha = LED brightness)"
                                                  : "COLOURS (checkbox = light on)",
                                    cg);
    }
    if (!s->kb_view && s->colors_panel)
        gtk_box_pack_start(GTK_BOX(right), s->colors_panel, FALSE, FALSE, 0);

    if (has_setting(s, ROCKCAT_SET_IDLE_MINUTES)) {
        // what the lights do when nobody has touched a key for a while
        GtkWidget *ig = gtk_grid_new();
        gtk_grid_set_column_spacing(GTK_GRID(ig), 12);
        gtk_grid_set_row_spacing(GTK_GRID(ig), 8);
        // (from 1: 0 should mean never and upsets a Ryos MK FX, the library refuses it)
        s->idle_minutes = gtk_spin_button_new_with_range(1, 255, 1);
        GtkWidget *mb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        gtk_box_pack_start(GTK_BOX(mb), s->idle_minutes, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(mb), label("minutes", "rc-hint"), FALSE, FALSE, 0);
        gtk_grid_attach(GTK_GRID(ig), label("AFTER"), 0, 0, 1, 1);
        gtk_grid_attach(GTK_GRID(ig), mb, 1, 0, 1, 1);
        // one that has no say in how (Skeltr) just goes to sleep
        const bool says_how = has_setting(s, ROCKCAT_SET_IDLE_STYLE) || has_setting(s, ROCKCAT_SET_IDLE_BRIGHTNESS);
        if (!says_how)
            gtk_grid_attach(GTK_GRID(ig), label(is_keyboard(s) ? "the lights go to sleep, a key wakes them up" : "the lights go out until the mouse is used again", "rc-hint"), 1, 1, 1, 1);
        if (says_how) {
            s->idle_style = gtk_combo_box_text_new();
            gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(s->idle_style), "0", "Dim");
            // the Isku can only dim
            if (has_setting(s, ROCKCAT_SET_IDLE_STYLE)) {
                gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(s->idle_style), "1", "Starlit sky");
                gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(s->idle_style), "3", "Fall asleep");
            }
            s->idle_brightness = brightness_scale(s, ROCKCAT_SET_IDLE_BRIGHTNESS);
            gtk_grid_attach(GTK_GRID(ig), label("THEN"), 0, 1, 1, 1);
            gtk_grid_attach(GTK_GRID(ig), s->idle_style, 1, 1, 1, 1);
            gtk_grid_attach(GTK_GRID(ig), label("DIM TO"), 0, 2, 1, 1);
            gtk_grid_attach(GTK_GRID(ig), s->idle_brightness, 1, 2, 1, 1);
        }
        if (has_setting(s, ROCKCAT_SET_MACRO_FEEDBACK)) {
            s->macro_feedback = gtk_check_button_new_with_label("Light show while a macro runs");
            gtk_grid_attach(GTK_GRID(ig), s->macro_feedback, 1, 3, 1, 1);
        }
        if (s->kb_view && s->idle_style) {
            GtkWidget *play = gtk_button_new_with_label("PREVIEW");
            gtk_widget_set_tooltip_text(play, "Play it on the picture above for a few seconds. Nothing is sent to the keyboard");
            gtk_widget_set_halign(play, GTK_ALIGN_START);
            g_signal_connect(play, "clicked", G_CALLBACK(on_idle_preview), s);
            gtk_grid_attach(GTK_GRID(ig), play, 1, 4, 1, 1);
        }
        // (what the keyboard does by itself. with the engine on the engine has its own, see show_fx_options)
        if (two_effect_choices(s) && is_keyboard(s)) {
            s->idle_hw_note = label("The Effects Engine is on: this only counts while Rockcat Swarm is not running. The keyboard "
                                    "does not go idle by itself while the engine sends it frames.", "rc-hint");
            gtk_label_set_line_wrap(GTK_LABEL(s->idle_hw_note), TRUE);
            gtk_label_set_max_width_chars(GTK_LABEL(s->idle_hw_note), 40);
            gtk_label_set_xalign(GTK_LABEL(s->idle_hw_note), 0);
            gtk_widget_set_no_show_all(s->idle_hw_note, TRUE);
            gtk_grid_attach(GTK_GRID(ig), s->idle_hw_note, 0, 5, 2, 1);
        }
        s->idle_panel = box_panel("WHEN IDLE (HARDWARE)", ig);
        gtk_box_pack_start(GTK_BOX(right), s->idle_panel, FALSE, FALSE, 0);
    }

    if (engine) {
        GtkWidget *sg = gtk_grid_new();
        gtk_grid_set_column_spacing(GTK_GRID(sg), 12);
        gtk_grid_set_row_spacing(GTK_GRID(sg), 8);
        s->shift_enable = gtk_switch_new();
        gtk_widget_set_valign(s->shift_enable, GTK_ALIGN_CENTER);
        g_signal_connect(s->shift_enable, "notify::active", G_CALLBACK(on_shift_toggled), s);
        s->shift_color = gtk_color_button_new();
        gtk_color_chooser_set_use_alpha(GTK_COLOR_CHOOSER(s->shift_color), TRUE);
        add_class(s->shift_color, "rc-swatch");
        s->shift_style = gtk_combo_box_text_new();
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(s->shift_style), "Solid");
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(s->shift_style), "Pulse");
        gtk_combo_box_set_active(GTK_COMBO_BOX(s->shift_style), 0);
        GtkWidget *srow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
        gtk_box_pack_start(GTK_BOX(srow), s->shift_enable, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(srow), s->shift_color, FALSE, FALSE, 0);
        // (still there for sync.cpp to read, just out of sight)
        if (one_colour(s))
            gtk_widget_set_no_show_all(s->shift_color, TRUE);
        gtk_box_pack_start(GTK_BOX(srow), s->shift_style, FALSE, FALSE, 0);
        gtk_grid_attach(GTK_GRID(sg), srow, 0, 0, 1, 1);
        s->shift_hint = label("", "rc-hint");
        gtk_label_set_line_wrap(GTK_LABEL(s->shift_hint), TRUE);
        gtk_label_set_max_width_chars(GTK_LABEL(s->shift_hint), 60);
        gtk_grid_attach(GTK_GRID(sg), s->shift_hint, 0, 1, 1, 1);
        gtk_box_pack_start(GTK_BOX(right), box_panel("EASY-SHIFT[+] LIGHTING", sg), FALSE, FALSE, 0);
    }

    if (s->effect || caps->led_count > 0) {
        // the two buttons that throw settings away, at the very bottom and red, each asks before it does anything
        GtkWidget *dz = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
        GtkWidget *what = label("Reset all engine illumination effect settings, or the device illumination settings, to default.", "rc-hint");
        gtk_label_set_line_wrap(GTK_LABEL(what), TRUE);
        gtk_label_set_max_width_chars(GTK_LABEL(what), 40);
        gtk_box_pack_start(GTK_BOX(dz), what, FALSE, FALSE, 0);
        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        if (caps->software_effects && !is_kone(s)) {
            GtkWidget *engine_reset = gtk_button_new_with_label("RESET ENGINE");
            add_class(engine_reset, "destructive-action");
            gtk_widget_set_tooltip_text(engine_reset, "The settings of every engine effect and the engine's idle animation, for this device and profile. Asks first");
            g_object_set_data(G_OBJECT(engine_reset), "rc-no-autoapply", GINT_TO_POINTER(1));
            g_signal_connect(engine_reset, "clicked", G_CALLBACK(on_fx_reset_all), s);
            gtk_box_pack_start(GTK_BOX(row), engine_reset, FALSE, FALSE, 0);
        }
        GtkWidget *device_reset = gtk_button_new_with_label("RESET DEVICE");
        add_class(device_reset, "destructive-action");
        gtk_widget_set_tooltip_text(device_reset, "Effect, brightness, colours and idle settings the device keeps for this profile. Asks first");
        g_object_set_data(G_OBJECT(device_reset), "rc-no-autoapply", GINT_TO_POINTER(1));
        g_signal_connect(device_reset, "clicked", G_CALLBACK(on_light_reset_device), s);
        gtk_box_pack_start(GTK_BOX(row), device_reset, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(dz), row, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(right), box_panel("DANGER ZONE", dz), FALSE, FALSE, 0);
    }

    // next to a picture the settings keep one width (the picture gets the rest), alone they spread out
    const bool picture = s->mouse_light && s->view;
    if (picture) {
        gtk_widget_set_size_request(right, MOUSE_SIDE_WIDTH, -1);
        gtk_widget_set_hexpand(right, FALSE);
        // the mouse stays put and only the settings scroll next to it, same as the keyboards. with the whole page scrolling
        // the picture got stretched over all of it and a long column (the Kone with its eleven colours) cut its butt off
        GtkWidget *scroll = gtk_scrolled_window_new(nullptr, nullptr);
        gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
        gtk_scrolled_window_set_propagate_natural_width(GTK_SCROLLED_WINDOW(scroll), TRUE);
        gtk_widget_set_hexpand(scroll, FALSE);
        gtk_container_add(GTK_CONTAINER(scroll), right);
        gtk_box_pack_start(GTK_BOX(page), scroll, FALSE, TRUE, 0);
    } else {
        gtk_box_pack_start(GTK_BOX(page), right, TRUE, TRUE, 0);
    }
    if (s->kb_view) {
        // keyboards: the board on the left, the settings in a column next to it
        GtkWidget *all = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 14);
        gtk_container_set_border_width(GTK_CONTAINER(all), 16);
        // the board takes all the room there is (it grows with the window, keeps its shape and stays centred), the
        // settings next to it keep one width
        gtk_widget_set_hexpand(s->kb_view, TRUE);
        gtk_container_set_border_width(GTK_CONTAINER(page), 0);
        gtk_box_pack_start(GTK_BOX(all), s->colors_panel, TRUE, TRUE, 0);
        // the board stays where it is and the settings scroll next to it: whoever changes one wants to see what it
        // does to the keys
        GtkWidget *below = gtk_scrolled_window_new(nullptr, nullptr);
        gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(below), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
        // (without propagating its insides width, a scrolled window asks for exactly its min content width)
        gtk_scrolled_window_set_min_content_width(GTK_SCROLLED_WINDOW(below), 400);
        gtk_widget_set_size_request(below, 400, -1);
        // the sliders inside want to grow, which would make the whole column grow with the window. it doesnt
        gtk_widget_set_hexpand(below, FALSE);
        gtk_container_add(GTK_CONTAINER(below), page);
        gtk_box_pack_start(GTK_BOX(all), below, FALSE, TRUE, 0);
        return all;
    }
    return page;
}

} // namespace gui
