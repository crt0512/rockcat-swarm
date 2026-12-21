// little helpers every page uses: labels, panels, the status line, colour conversion

#include "app.h"

#include <cstring>
#include <string>

namespace gui {

GtkWidget *label(const char *text, const char *cls, float xalign)
{
    GtkWidget *l = gtk_label_new(text);
    gtk_label_set_xalign(GTK_LABEL(l), xalign);
    if (cls)
        gtk_style_context_add_class(gtk_widget_get_style_context(l), cls);
    return l;
}

bool own_button_types(const rockcat_caps *caps)
{
    if (!caps)
        return false;
    for (int t = 0; t < 256; ++t) {
        const char *shared = rockcat_button_type_name(static_cast<uint8_t>(t));
        if (std::strcmp(rockcat_assignment_name(caps, static_cast<uint8_t>(t)), shared ? shared : "?") != 0)
            return true;
    }
    return false;
}

void center_children(GtkWidget *box)
{
    GList *kids = gtk_container_get_children(GTK_CONTAINER(box));
    for (GList *k = kids; k; k = k->next)
        gtk_widget_set_valign(GTK_WIDGET(k->data), GTK_ALIGN_CENTER);
    g_list_free(kids);
}

void add_class(GtkWidget *w, const char *cls)
{
    gtk_style_context_add_class(gtk_widget_get_style_context(w), cls);
}

// the title of a panel, for lining panels up (the first thing in it)
// the spacing between the letters goes in as markup and not as css: gtk3 measures a label with css letter-spacing wrong
// at 2x scale (a third too tall) until something restyles it, so the same title came out at another height on every page
GtkWidget *title_label(const char *text)
{
    GtkWidget *l = label("", "rc-box-title");
    gchar *esc = g_markup_escape_text(text, -1);
    // and the spaces dont break: gtk3 still measured "KEY COLOURS" as two lines high at a small width (single line mode
    // or not) and that panel came out a line taller than "KEYS" next door
    std::string spaced;
    for (const char *c = esc; *c; ++c)
        spaced += *c == ' ' ? std::string("&#160;") : std::string(1, *c);
    gchar *markup = g_strdup_printf("<span letter_spacing=\"1536\">%s</span>", spaced.c_str());
    gtk_label_set_markup(GTK_LABEL(l), markup);
    g_free(markup);
    g_free(esc);
    return l;
}

GtkWidget *panel_title(GtkWidget *panel)
{
    GList *kids = gtk_container_get_children(GTK_CONTAINER(panel));
    GtkWidget *first = kids ? GTK_WIDGET(kids->data) : nullptr;
    g_list_free(kids);
    return first;
}

GtkWidget *box_panel(const char *title, GtkWidget *content)
{
    GtkWidget *outer = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    add_class(outer, "rc-box");
    gtk_box_pack_start(GTK_BOX(outer), title_label(title), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(outer), content, TRUE, TRUE, 0);
    return outer;
}

void set_status(app_state *s, const char *text, const char *cls)
{
    gtk_label_set_text(GTK_LABEL(s->status_label), text);
    GtkStyleContext *ctx = gtk_widget_get_style_context(s->status_label);
    gtk_style_context_remove_class(ctx, "connected");
    gtk_style_context_remove_class(ctx, "error");
    if (cls)
        gtk_style_context_add_class(ctx, cls);
}

void report_error(app_state *s, const char *what, int err)
{
    char msg[256];
    // the first Kone opens fine (hidraw) and then cant be talked to: thats the kernel drivers files, which the udev rule
    // hands to the input group. "check udev permissions" would send people looking in the wrong place
    if (err == ROCKCAT_ERR_ACCESS && s->caps && std::strcmp(s->caps->family, "kone") == 0)
        std::snprintf(msg, sizeof msg, "%s: the Kone needs you in the 'input' group. Run 'sudo usermod -aG input $USER', then log out and back in", what);
    else
        std::snprintf(msg, sizeof msg, "%s: %s", what, rockcat_strerror(err));
    set_status(s, msg, "error");
}

GdkRGBA to_rgba(const rockcat_color &c)
{
    return GdkRGBA{c.r / 255.0, c.g / 255.0, c.b / 255.0, c.a / 255.0};
}

rockcat_color from_rgba(const GdkRGBA &c)
{
    auto cv = [](double v) { return static_cast<uint8_t>(std::lround(std::fmin(std::fmax(v, 0.0), 1.0) * 255)); };
    return rockcat_color{cv(c.alpha), cv(c.red), cv(c.green), cv(c.blue)};
}

void rounded_rect(cairo_t *cr, double x, double y, double w, double h, double r)
{
    cairo_new_sub_path(cr);
    cairo_arc(cr, x + w - r, y + r, r, -M_PI / 2, 0);
    cairo_arc(cr, x + w - r, y + h - r, r, 0, M_PI / 2);
    cairo_arc(cr, x + r, y + h - r, r, M_PI / 2, M_PI);
    cairo_arc(cr, x + r, y + r, r, M_PI, 3 * M_PI / 2);
    cairo_close_path(cr);
}

bool key_path(const rockcat_caps *caps, int region, cairo_t *cr, const rockcat_key &key, double inset)
{
    int xy[24];
    const int n = std::min(rockcat_keyboard_key_outline(caps, region, key.name, xy, 12), 12);
    if (n < 3) {
        rounded_rect(cr, key.x + inset, key.y + inset, key.w - 2 * inset, key.h - 2 * inset, 3);
        return false;
    }
    cairo_new_sub_path(cr);
    for (int p = 0; p < n; ++p)
        cairo_line_to(cr, xy[2 * p], xy[2 * p + 1]);
    cairo_close_path(cr);
    return true;
}

void key_fill(const rockcat_caps *caps, int region, cairo_t *cr, const rockcat_key &key, double inset)
{
    if (!key_path(caps, region, cr, key, inset)) {
        cairo_fill(cr);
        return;
    }
    // an outline cant be shrunk or grown by moving its corners, a stroke along it does that instead
    cairo_save(cr);
    if (inset < 0) {
        cairo_fill_preserve(cr);
        cairo_set_line_width(cr, -2 * inset);
        cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
        cairo_stroke(cr);
    } else {
        cairo_fill(cr);
    }
    cairo_restore(cr);
}

} // namespace gui

namespace gui {

// ---- drop-downs with sub menus --------------------------------------------------------------------------------------

GtkWidget *grouped_combo_new()
{
    // the same columns GtkComboBoxText has (text, id), so ids work the same. a row with children opens as a sub menu
    GtkTreeStore *store = gtk_tree_store_new(2, G_TYPE_STRING, G_TYPE_STRING);
    GtkWidget *combo = gtk_combo_box_new_with_model(GTK_TREE_MODEL(store));
    g_object_unref(store);
    gtk_combo_box_set_id_column(GTK_COMBO_BOX(combo), 1);
    GtkCellRenderer *cell = gtk_cell_renderer_text_new();
    gtk_cell_layout_pack_start(GTK_CELL_LAYOUT(combo), cell, TRUE);
    gtk_cell_layout_set_attributes(GTK_CELL_LAYOUT(combo), cell, "text", 0, nullptr);
    return combo;
}

void grouped_combo_add(GtkWidget *combo, const char *group, const char *id, const char *text)
{
    GtkTreeStore *store = GTK_TREE_STORE(gtk_combo_box_get_model(GTK_COMBO_BOX(combo)));
    GtkTreeModel *model = GTK_TREE_MODEL(store);
    GtkTreeIter it, first_group, parent, row;
    bool have_first = false, have_parent = false;
    for (bool ok = gtk_tree_model_get_iter_first(model, &it); ok; ok = gtk_tree_model_iter_next(model, &it)) {
        if (!gtk_tree_model_iter_has_child(model, &it))
            continue;
        if (!have_first) {
            first_group = it;
            have_first = true;
        }
        gchar *name = nullptr;
        gtk_tree_model_get(model, &it, 0, &name, -1);
        if (group && name && std::strcmp(name, group) == 0) {
            parent = it;
            have_parent = true;
        }
        g_free(name);
    }
    if (!group) {
        // what is used most stays at the top, above the sub menus
        gtk_tree_store_insert_before(store, &row, nullptr, have_first ? &first_group : nullptr);
    } else {
        if (!have_parent)
            gtk_tree_store_insert_with_values(store, &parent, nullptr, -1, 0, group, 1, nullptr, -1);
        gtk_tree_store_append(store, &row, &parent);
    }
    gtk_tree_store_set(store, &row, 0, text, 1, id, -1);
}

bool combo_set_id(GtkWidget *combo, const char *id)
{
    // gtk_combo_box_set_active_id only looks at the top level, an entry in a sub menu it never finds
    GtkTreeModel *model = gtk_combo_box_get_model(GTK_COMBO_BOX(combo));
    const int column = gtk_combo_box_get_id_column(GTK_COMBO_BOX(combo));
    if (!model || column < 0 || !id)
        return gtk_combo_box_set_active_id(GTK_COMBO_BOX(combo), id);
    struct look {
        const char *id;
        int column;
        GtkTreeIter found;
        bool ok;
    } l{id, column, {}, false};
    gtk_tree_model_foreach(model, [](GtkTreeModel *m, GtkTreePath *, GtkTreeIter *it, gpointer data) -> gboolean {
        auto *l = static_cast<look *>(data);
        gchar *here = nullptr;
        gtk_tree_model_get(m, it, l->column, &here, -1);
        l->ok = here && std::strcmp(here, l->id) == 0;
        if (l->ok)
            l->found = *it;
        g_free(here);
        return l->ok;
    }, &l);
    if (l.ok)
        gtk_combo_box_set_active_iter(GTK_COMBO_BOX(combo), &l.found);
    return l.ok;
}

void combo_append(GtkWidget *combo, const char *id, const char *text)
{
    if (GTK_IS_COMBO_BOX_TEXT(combo))
        gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(combo), id, text);
    else
        grouped_combo_add(combo, nullptr, id, text);
}

// which sub menu an assignment goes into, by its name (the Swarm list, a mouse's own list, the functions of a keyboard all
// come through here). nullptr = right at the top. the order of the checks matters: "Timer stop" is no media key and
// "Easy-Shift[+] lock" doesnt lock the pc
const char *assignment_group(const char *name)
{
    std::string n;
    for (const char *p = name ? name : ""; *p; ++p)
        n += *p == '-' || *p == '_' ? ' ' : static_cast<char>(g_ascii_tolower(*p));
    auto is = [&](std::initializer_list<const char *> words) {
        for (const char *w : words)
            if (n == w)
                return true;
        return false;
    };
    auto has = [&](std::initializer_list<const char *> words) {
        for (const char *w : words)
            if (n.find(w) != std::string::npos)
                return true;
        return false;
    };
    if (is({"click", "menu", "universal scrolling", "universal scroll", "double click", "shortcut", "macro", "disabled",
            "unassigned", "unused", "standard", "fn", "kept"}))
        return nullptr;
    if (has({"easy shift", "easyshift", "easywheel", "easy wheel"}))
        return "Easy-Shift[+] and EasyWheel";
    if (has({"dpi", "easyaim", "easy aim"}))
        return "DPI and EasyAim";
    if (has({"profile"}))
        return "Profiles";
    if (has({"macro", "timer"}) || is({"m1", "m2", "m3", "m4", "m5"}) || n.rfind("shift ", 0) == 0 || n.rfind("ctrl ", 0) == 0)
        return "Macros and timers";
    if ((has({"scroll", "tilt", "browser forward", "browser back", "page up", "page down"}) || is({"home", "end"})) && !has({"www"}))
        return "Scrolling and navigation";
    if (has({"www", "browser", "email", "website"}))
        return "Internet";
    if (has({"volume", "mute", "track", "play", "player", "record", "microphone"}) || is({"stop"}))
        return "Media and sound";
    if (has({"light", "brightness"}))
        return "Lights";
    if (has({"windows key", "left ctrl", "left shift", "left alt"}))
        return "Keys";
    if (has({"folder"}))
        return "Folders";
    if (is({"shutdown", "sleep", "wake", "hibernate", "reboot", "lock", "logoff"}))
        return "Power and session";
    return "Programs and system";
}

} // namespace gui
