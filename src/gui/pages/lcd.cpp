// the LCD page (Valo): the text, how bright it is, and if the kernel driver it needs is there
#include "../app.h"

#include <algorithm>
#include <string>
#include <vector>

#include <sys/utsname.h>
#include <unistd.h>

namespace gui {

namespace {

// the text on the LCD (Valo): what is typed gets kept on the pc right away, the engine puts it on the keyboard
struct lcd_page {
    app_state *s;
    GtkWidget *text[ROCKCAT_LCD_ROWS][ROCKCAT_LCD_LINES], *seconds[ROCKCAT_LCD_ROWS], *scroll[ROCKCAT_LCD_ROWS], *centered[ROCKCAT_LCD_ROWS], *speed, *screen;
    rockcat_lcd_player play[ROCKCAT_LCD_ROWS];
    std::string drawn;
    GtkWidget *notice, *what, *command, *copy;
    guint tick = 0, save = 0;
    int age = 0, driver = -1;
};

std::string lcd_typed(const lcd_page *p, int row, int line)
{
    const char *t = gtk_entry_get_text(GTK_ENTRY(gtk_bin_get_child(GTK_BIN(p->text[row][line]))));
    return t ? t : "";
}

void lcd_draw(lcd_page *p)
{
    std::string both;
    bool any = false;
    for (int r = 0; r < ROCKCAT_LCD_ROWS; ++r) {
        std::string typed[ROCKCAT_LCD_LINES];
        const char *lines[ROCKCAT_LCD_LINES];
        for (int l = 0; l < ROCKCAT_LCD_LINES; ++l) {
            typed[l] = lcd_typed(p, r, l);
            lines[l] = typed[l].c_str();
            any = any || !typed[l].empty();
        }
        char now[ROCKCAT_LCD_WIDTH + 1];
        const int stays = std::max(1, gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(p->seconds[r])));
        rockcat_lcd_play(&p->play[r], lines, stays, gtk_combo_box_get_active(GTK_COMBO_BOX(p->scroll[r])),
                         gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(p->centered[r])),
                         gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(p->speed)), g_get_monotonic_time() / 1000, p->s->active_profile, 0, now);
        both += (r ? "\n" : "") + std::string(now);
    }
    if (!any)
        both = "     ROCCAT     \n SET THE RULES  ";
    if (both == p->drawn)
        return;
    p->drawn = both;
    gchar *safe = g_markup_printf_escaped("<span font_family='monospace' size='x-large' weight='bold' foreground='#bfe3ff'>%s</span>", both.c_str());
    gtk_label_set_markup(GTK_LABEL(p->screen), safe);
    g_free(safe);
}

// what to type to get the driver going. nothing in here may need more than a terminal
std::string lcd_commands(int driver)
{
    // apt wants the package, everybody else builds it right there
    const bool deb = access("/usr/bin/apt", X_OK) == 0;
    utsname kernel{};
    uname(&kernel);
    switch (driver) {
    case ROCKCAT_LCD_NO_DRIVER:
        return std::string("git clone https://github.com/crt0512/rockcat-swarm\ncd rockcat-swarm/driver/valo-lcd\n") +
               (deb ? "make deb\nsudo apt install ../../dist/rockcat-valo-dkms_*_all.deb"
                    : "make\nsudo make install\nsudo cp ../../data/70-rockcat.rules /usr/lib/udev/rules.d/\nsudo udevadm control --reload\nsudo modprobe rockcat_valo");
    case ROCKCAT_LCD_NOT_BUILT:
        return (deb ? "sudo apt install linux-headers-" + std::string(kernel.release) + "\n" : std::string()) + "sudo dkms autoinstall\nsudo modprobe rockcat_valo";
    case ROCKCAT_LCD_NOT_LOADED: return "sudo modprobe rockcat_valo";
    case ROCKCAT_LCD_NO_ACCESS:  return "sudo udevadm control --reload\nsudo udevadm trigger --subsystem-match=misc";
    default:                     return "";
    }
}

// asks again and again, so the notice goes by itself once its installed
void lcd_look(lcd_page *p)
{
    const int now = p->s->dev ? rockcat_lcd_state(p->s->dev) : static_cast<int>(ROCKCAT_LCD_READY);
    if (now == p->driver)
        return;
    p->driver = now;
    gtk_widget_set_visible(p->notice, now != ROCKCAT_LCD_READY);
    if (now == ROCKCAT_LCD_READY)
        return;
    gtk_label_set_text(GTK_LABEL(p->what),
                       now == ROCKCAT_LCD_NO_DRIVER    ? "The driver for the LCD is not installed. Linux doesnt let a normal program write on this LCD, so it takes a small kernel driver. Please "
                                                         "install it, everything else on the keyboard works without. In a terminal:"
                       : now == ROCKCAT_LCD_NOT_BUILT  ? "The driver for the LCD is installed, but not built for the kernel that is running. DKMS does that as soon as the headers of the kernel "
                                                         "are there (for a kernel you built yourself they come from that build). In a terminal:"
                       : now == ROCKCAT_LCD_NOT_LOADED ? "The driver for the LCD is installed but not running. Plug the keyboard in again, or in a terminal:"
                       : now == ROCKCAT_LCD_NO_ACCESS  ? "The driver for the LCD is running, but you are not allowed to use it. The udev rules are missing or too old, they come with Rockcat and "
                                                         "with the driver package. If they are up to date this makes them count, in a terminal:"
                                                       : rockcat_strerror(now));
    gtk_label_set_text(GTK_LABEL(p->command), lcd_commands(now).c_str());
}

void on_lcd_copy(GtkButton *, gpointer data)
{
    auto *p = static_cast<lcd_page *>(data);
    gtk_clipboard_set_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD), gtk_label_get_text(GTK_LABEL(p->command)), -1);
    set_status(p->s, "Copied, paste it into a terminal", "connected");
}

GtkWidget *lcd_notice(lcd_page *p)
{
    GtkWidget *in = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    p->what = label("");
    gtk_label_set_line_wrap(GTK_LABEL(p->what), TRUE);
    gtk_label_set_xalign(GTK_LABEL(p->what), 0);
    gtk_box_pack_start(GTK_BOX(in), p->what, FALSE, FALSE, 0);
    p->command = label("");
    gtk_label_set_selectable(GTK_LABEL(p->command), TRUE);
    gtk_label_set_line_wrap(GTK_LABEL(p->command), TRUE);
    gtk_label_set_xalign(GTK_LABEL(p->command), 0);
    // (or a click on the tab picks the whole text)
    gtk_widget_set_can_focus(p->command, FALSE);
    PangoAttrList *mono = pango_attr_list_new();
    pango_attr_list_insert(mono, pango_attr_family_new("monospace"));
    gtk_label_set_attributes(GTK_LABEL(p->command), mono);
    pango_attr_list_unref(mono);
    gtk_box_pack_start(GTK_BOX(in), p->command, FALSE, FALSE, 0);
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    p->copy = gtk_button_new_with_label("COPY");
    g_signal_connect(p->copy, "clicked", G_CALLBACK(on_lcd_copy), p);
    gtk_box_pack_start(GTK_BOX(row), p->copy, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), gtk_link_button_new_with_label("https://github.com/crt0512/rockcat-swarm/blob/master/driver/valo-lcd/README.md", "More about it"),
                       FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(in), row, FALSE, FALSE, 0);
    GtkWidget *h = label("This goes away by itself once it works. What you type below is kept until then.", "rc-hint");
    gtk_label_set_xalign(GTK_LABEL(h), 0);
    gtk_box_pack_start(GTK_BOX(in), h, FALSE, FALSE, 0);
    GtkWidget *box = box_panel("LCD DRIVER", in);
    gtk_widget_show_all(box);
    // only lcd_look says when its there, not whoever shows the whole page
    gtk_widget_set_no_show_all(box, TRUE);
    gtk_widget_hide(box);
    return box;
}

gboolean lcd_tick(gpointer data)
{
    auto *p = static_cast<lcd_page *>(data);
    ++p->age;
    lcd_draw(p);
    if (p->age % 20 == 0)
        lcd_look(p);
    return G_SOURCE_CONTINUE;
}

void lcd_store(lcd_page *p)
{
    if (!p->s->dev)
        return;
    int r = ROCKCAT_OK;
    int fast = 0;
    const int speed = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(p->speed));
    if (rockcat_lcd_get_speed(p->s->dev, &fast) == ROCKCAT_OK && fast != speed)
        r = rockcat_lcd_set_speed(p->s->dev, speed);
    for (int row = 0; row < ROCKCAT_LCD_ROWS && r == ROCKCAT_OK; ++row) {
        int had = 0, way = 0, mid = 0;
        const int how = gtk_combo_box_get_active(GTK_COMBO_BOX(p->scroll[row]));
        if (rockcat_lcd_get_scroll(p->s->dev, row, &way) == ROCKCAT_OK && way != how)
            r = rockcat_lcd_set_scroll(p->s->dev, row, how);
        const int middle = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(p->centered[row])) ? 1 : 0;
        if (r == ROCKCAT_OK && rockcat_lcd_get_centered(p->s->dev, row, &mid) == ROCKCAT_OK && mid != middle)
            r = rockcat_lcd_set_centered(p->s->dev, row, middle);
        const int want = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(p->seconds[row]));
        if (rockcat_lcd_get_seconds(p->s->dev, row, &had) == ROCKCAT_OK && had != want)
            r = rockcat_lcd_set_seconds(p->s->dev, row, want);
        for (int line = 0; line < ROCKCAT_LCD_LINES && r == ROCKCAT_OK; ++line) {
            char was[ROCKCAT_LCD_TEXT];
            const std::string now = lcd_typed(p, row, line);
            if (rockcat_lcd_get_line(p->s->dev, row, line, was, sizeof was) == ROCKCAT_OK && now != was)
                r = rockcat_lcd_set_line(p->s->dev, row, line, now.c_str());
        }
    }
    if (r != ROCKCAT_OK)
        report_error(p->s, "Could not keep the LCD text", r);
}

gboolean lcd_save(gpointer data)
{
    auto *p = static_cast<lcd_page *>(data);
    p->save = 0;
    lcd_store(p);
    return G_SOURCE_REMOVE;
}

// not with every letter, half a word on the keyboard looks silly
void on_lcd_changed(GtkWidget *, gpointer data)
{
    auto *p = static_cast<lcd_page *>(data);
    if (p->save)
        g_source_remove(p->save);
    p->save = g_timeout_add(700, lcd_save, p);
    for (rockcat_lcd_player &one : p->play)
        one = {};
    lcd_draw(p);
}

void lcd_page_gone(gpointer data)
{
    auto *p = static_cast<lcd_page *>(data);
    if (p->tick)
        g_source_remove(p->tick);
    if (p->save)
        g_source_remove(p->save);
    delete p;
}

} // namespace

GtkWidget *build_lcd_page(app_state *s)
{
    auto *p = new lcd_page{};
    p->s = s;
    GtkWidget *all = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    GtkWidget *frame = gtk_event_box_new();
    p->screen = gtk_label_new("");
    gtk_widget_set_margin_top(p->screen, 10);
    gtk_widget_set_margin_bottom(p->screen, 10);
    gtk_widget_set_margin_start(p->screen, 18);
    gtk_widget_set_margin_end(p->screen, 18);
    gtk_container_add(GTK_CONTAINER(frame), p->screen);
    GtkCssProvider *css = gtk_css_provider_new();
    gtk_css_provider_load_from_data(css, "* { background: #0b2a5c; border-radius: 4px; }", -1, nullptr);
    gtk_style_context_add_provider(gtk_widget_get_style_context(frame), GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css);
    gtk_widget_set_halign(frame, GTK_ALIGN_START);
    gtk_box_pack_start(GTK_BOX(all), frame, FALSE, FALSE, 0);

    GtkWidget *grid = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(grid), 18);
    gtk_grid_set_row_spacing(GTK_GRID(grid), 8);
    const char *const ideas[] = {"{time}", "{date}", "{%H:%M:%S}", "{%a} {date}", "CPU {cpu} RAM {ram}", "PROFILE {profile}", "LAYER {layer}"};
    for (int r = 0; r < ROCKCAT_LCD_ROWS; ++r) {
        GtkWidget *name = label(r ? "ROW 2" : "ROW 1");
        gtk_label_set_xalign(GTK_LABEL(name), 0);
        gtk_grid_attach(GTK_GRID(grid), name, r, 0, 1, 1);
        for (int l = 0; l < ROCKCAT_LCD_LINES; ++l) {
            GtkWidget *c = p->text[r][l] = gtk_combo_box_text_new_with_entry();
            for (const char *i : ideas)
                gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(c), i);
            GtkWidget *entry = gtk_bin_get_child(GTK_BIN(c));
            // (a letter can be 4 bytes)
            gtk_entry_set_max_length(GTK_ENTRY(entry), (ROCKCAT_LCD_TEXT - 1) / 4);
            gtk_entry_set_placeholder_text(GTK_ENTRY(entry), l ? "takes turns with the one above" : "nothing");
            char was[ROCKCAT_LCD_TEXT] = "";
            if (s->dev)
                rockcat_lcd_get_line(s->dev, r, l, was, sizeof was);
            gtk_entry_set_text(GTK_ENTRY(entry), was);
            for (GtkWidget *w : {c, entry})
                g_object_set_data(G_OBJECT(w), "rc-no-autoapply", GINT_TO_POINTER(1));
            gtk_widget_set_hexpand(c, TRUE);
            gtk_grid_attach(GTK_GRID(grid), c, r, l + 1, 1, 1);
        }
        int stays = 5;
        if (s->dev)
            rockcat_lcd_get_seconds(s->dev, r, &stays);
        GtkWidget *b = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        p->seconds[r] = gtk_spin_button_new_with_range(1, 255, 1);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(p->seconds[r]), stays);
        g_object_set_data(G_OBJECT(p->seconds[r]), "rc-no-autoapply", GINT_TO_POINTER(1));
        gtk_box_pack_start(GTK_BOX(b), label("Every line stays"), FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(b), p->seconds[r], FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(b), label("seconds"), FALSE, FALSE, 0);
        gtk_grid_attach(GTK_GRID(grid), b, r, ROCKCAT_LCD_LINES + 1, 1, 1);
        // in the order of rockcat_lcd_scroll
        int how = ROCKCAT_LCD_SCROLL_LEFT;
        if (s->dev)
            rockcat_lcd_get_scroll(s->dev, r, &how);
        GtkWidget *w = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        p->scroll[r] = gtk_combo_box_text_new();
        for (const char *t : {"scrolls to the left", "scrolls to the right", "goes back and forth", "gets cut off"})
            gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(p->scroll[r]), t);
        gtk_combo_box_set_active(GTK_COMBO_BOX(p->scroll[r]), how);
        g_object_set_data(G_OBJECT(p->scroll[r]), "rc-no-autoapply", GINT_TO_POINTER(1));
        gtk_box_pack_start(GTK_BOX(w), label("A line that is too long"), FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(w), p->scroll[r], FALSE, FALSE, 0);
        gtk_grid_attach(GTK_GRID(grid), w, r, ROCKCAT_LCD_LINES + 2, 1, 1);
        int middle = 0;
        if (s->dev)
            rockcat_lcd_get_centered(s->dev, r, &middle);
        p->centered[r] = gtk_check_button_new_with_label("Center a line that fits");
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(p->centered[r]), middle);
        g_object_set_data(G_OBJECT(p->centered[r]), "rc-no-autoapply", GINT_TO_POINTER(1));
        gtk_grid_attach(GTK_GRID(grid), p->centered[r], r, ROCKCAT_LCD_LINES + 3, 1, 1);
    }
    int fast = 3;
    if (s->dev)
        rockcat_lcd_get_speed(s->dev, &fast);
    GtkWidget *how_fast = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    p->speed = gtk_spin_button_new_with_range(1, ROCKCAT_LCD_SPEED_MAX, 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(p->speed), fast);
    gtk_widget_set_tooltip_text(p->speed, "For both rows. The keyboard needs a moment for every text, so it cant go faster than 4");
    g_object_set_data(G_OBJECT(p->speed), "rc-no-autoapply", GINT_TO_POINTER(1));
    gtk_box_pack_start(GTK_BOX(how_fast), label("Scrolls"), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(how_fast), p->speed, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(how_fast), label("characters per second"), FALSE, FALSE, 0);
    gtk_grid_attach(GTK_GRID(grid), how_fast, 0, ROCKCAT_LCD_LINES + 4, 2, 1);
    gtk_box_pack_start(GTK_BOX(all), grid, FALSE, FALSE, 0);
    GtkWidget *hint = label("16 characters per row. Rockcat has to run for the time and the rest to move on, in the tray is enough.", "rc-hint");
    gtk_label_set_line_wrap(GTK_LABEL(hint), TRUE);
    gtk_label_set_xalign(GTK_LABEL(hint), 0);
    gtk_box_pack_start(GTK_BOX(all), hint, FALSE, FALSE, 0);
    lcd_draw(p);
    for (int r = 0; r < ROCKCAT_LCD_ROWS; ++r) {
        for (GtkWidget *w : p->text[r])
            g_signal_connect(w, "changed", G_CALLBACK(on_lcd_changed), p);
        g_signal_connect(p->seconds[r], "value-changed", G_CALLBACK(on_lcd_changed), p);
        g_signal_connect(p->scroll[r], "changed", G_CALLBACK(on_lcd_changed), p);
        g_signal_connect(p->centered[r], "toggled", G_CALLBACK(on_lcd_changed), p);
    }
    g_signal_connect(p->speed, "value-changed", G_CALLBACK(on_lcd_changed), p);
    p->tick = g_timeout_add(100, lcd_tick, p);

    GtkWidget *light = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(light), 12);
    gtk_grid_set_row_spacing(GTK_GRID(light), 8);
    static const char *const dark[] = {"Off", "1", "2", "3", "4", "5"}, *const level[] = {"0", "1", "2", "3", "4", "5"};
    static const int levels[] = {0, 1, 2, 3, 4, 5};
    auto row = [&](int at, const char *what, GtkWidget *w) {
        GtkWidget *l = label(what);
        gtk_label_set_xalign(GTK_LABEL(l), 0);
        gtk_grid_attach(GTK_GRID(light), l, 0, at, 1, 1);
        gtk_grid_attach(GTK_GRID(light), w, 1, at, 1, 1);
    };
    row(0, "Brightness", device_choice(s, ROCKCAT_DEVICE_LCD_LIGHT, dark, levels, 6));
    row(1, "Contrast", device_choice(s, ROCKCAT_DEVICE_LCD_CONTRAST, level, levels, 6));
    GtkWidget *kept = label("The keyboard keeps these two itself, they work without the driver.", "rc-hint");
    gtk_label_set_xalign(GTK_LABEL(kept), 0);
    gtk_grid_attach(GTK_GRID(light), kept, 0, 2, 2, 1);

    GtkWidget *page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 14);
    gtk_container_set_border_width(GTK_CONTAINER(page), 16);
    p->notice = lcd_notice(p);
    gtk_box_pack_start(GTK_BOX(page), p->notice, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(page), box_panel("TEXT", all), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(page), box_panel("DISPLAY", light), FALSE, FALSE, 0);
    lcd_look(p);
    // (with the page, so it goes once that does)
    g_object_set_data_full(G_OBJECT(page), "rc-lcd", p, lcd_page_gone);
    return page;
}

} // namespace gui
