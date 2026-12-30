// the Button assignment page: every button of a mouse, once per layer. keyboards get their keys with the keyboard view

#include "../app.h"

namespace gui {

void on_button_combo_changed(GtkComboBox *combo, gpointer data)
{
    auto *s = static_cast<app_state *>(data);
    int idx = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(combo), "button"));
    update_button_row_sensitivity(s, idx);
}

// the button somebody is looking at, whether they point at its marker on the picture or at its row in the list:
// both light up together. -1 = none
void set_highlight(app_state *s, int input)
{
    if (input == s->highlighted_button)
        return;
    const int inputs = n_inputs(s);
    for (int which : {s->highlighted_button, input}) {
        if (which < 0 || which >= inputs)
            continue;
        std::vector<GtkWidget *> row;
        if (static_cast<size_t>(which) < s->button_names.size())
            row.push_back(s->button_names[static_cast<size_t>(which)]);
        for (int layer = 0; layer < n_layers(s); ++layer)
            if (static_cast<size_t>(which + layer * inputs) < s->buttons.size())
                row.push_back(s->buttons[static_cast<size_t>(which + layer * inputs)].combo);
        for (GtkWidget *w : row) {
            if (!w)
                continue;
            if (which == input)
                gtk_style_context_add_class(gtk_widget_get_style_context(w), "rc-row-on");
            else
                gtk_style_context_remove_class(gtk_widget_get_style_context(w), "rc-row-on");
        }
    }
    s->highlighted_button = input;
    if (s->mouse_buttons)
        gtk_widget_queue_draw(s->mouse_buttons);
    if (s->side_view)
        gtk_widget_queue_draw(s->side_view);
}

int button_number(const app_state *s, int input)
{
    int n = view_button_number(s->view, input);
    return n ? n : input + 1;
}

// a mouse with a TOP and a SIDE picture lists only the buttons of the picture showing, so the numbers in the list
// are the ones on the markers. the side ones only while a cap you can press sits on them
void side_apply_rows(app_state *s)
{
    if (!s->side)
        return;
    const int inputs = n_inputs(s);
    const char *showing = s->button_stack ? gtk_stack_get_visible_child_name(GTK_STACK(s->button_stack)) : nullptr;
    // (nothing showing yet while the page gets built: the TOP tab comes first, if there is one)
    const bool side_tab = showing ? std::strcmp(showing, "side") == 0 : !s->mouse_buttons;
    for (int i = 0; i < inputs; ++i) {
        const bool on = side_input(s, i) ? side_tab && side_input_fitted(s, i) : !side_tab;
        std::vector<GtkWidget *> row;
        if (static_cast<size_t>(i) < s->button_names.size())
            row.push_back(s->button_names[static_cast<size_t>(i)]);
        for (int layer = 0; layer < n_layers(s); ++layer)
            if (static_cast<size_t>(i + layer * inputs) < s->button_cells.size())
                row.push_back(s->button_cells[static_cast<size_t>(i + layer * inputs)]);
        for (GtkWidget *w : row) {
            if (!w)
                continue;
            // (no_show_all, or the next show_all of the window brings it back)
            gtk_widget_set_no_show_all(w, !on);
            if (on)
                gtk_widget_show_all(w);
            else
                gtk_widget_hide(w);
        }
        // the cell shows its macro text box only for some types, show_all just showed it for everyone
        for (int layer = 0; on && layer < n_layers(s); ++layer)
            if (static_cast<size_t>(i + layer * inputs) < s->buttons.size())
                update_button_row_sensitivity(s, i + layer * inputs);
    }
}

gboolean on_button_row_focus(GtkWidget *w, GdkEvent *, gpointer data)
{
    auto *s = static_cast<app_state *>(data);
    if (n_inputs(s) > 0)
        set_highlight(s, GPOINTER_TO_INT(g_object_get_data(G_OBJECT(w), "button")) % n_inputs(s));
    return FALSE;
}

GtkWidget *button_combo(app_state *s, int idx)
{
    // everything this button can do, then into sub menus by what it is about when there are many (62 on a Kone AIMO)
    std::vector<std::pair<int, const char *>> types;
    if (own_button_types(s->caps)) {
        // a mouse with a list of its own (the Lua): only what it knows, under its names
        for (int t = 0; t < 256; ++t) {
            const char *name = rockcat_assignment_name(s->caps, static_cast<uint8_t>(t));
            if (std::strcmp(name, "?") != 0 && rockcat_assignment_settable(s->caps, static_cast<uint8_t>(t)))
                types.push_back({t, name});
        }
    } else {
        for (int i = 0; i < rockcat_button_type_count(); ++i) {
            int t = rockcat_button_type_at(i);
            types.push_back({t, rockcat_button_type_name(static_cast<uint8_t>(t))});
        }
    }
    GtkWidget *combo = grouped_combo_new();
    const bool grouped = static_cast<int>(types.size()) >= GROUP_FROM;
    for (const auto &t : types) {
        char id[8];
        std::snprintf(id, sizeof id, "%d", t.first);
        grouped_combo_add(combo, grouped ? assignment_group(t.second) : nullptr, id, t.second);
    }
    // long names get cut short in a narrow window instead of making the window wide
    GList *cells = gtk_cell_layout_get_cells(GTK_CELL_LAYOUT(combo));
    for (GList *c = cells; c; c = c->next)
        g_object_set(c->data, "ellipsize", PANGO_ELLIPSIZE_END, "width-chars", 12, nullptr);
    g_list_free(cells);
    g_object_set_data(G_OBJECT(combo), "button", GINT_TO_POINTER(idx));
    g_signal_connect(combo, "changed", G_CALLBACK(on_button_combo_changed), s);
    g_signal_connect(combo, "focus-in-event", G_CALLBACK(on_button_row_focus), s);
    g_signal_connect(combo, "enter-notify-event", G_CALLBACK(on_button_row_focus), s);
    gtk_widget_add_events(combo, GDK_ENTER_NOTIFY_MASK);
    return combo;
}

void on_reset_buttons(GtkButton *, gpointer data)
{
    auto *s = static_cast<app_state *>(data);
    if (!s->profile || rockcat_profile_reset_inputs(s->profile) != ROCKCAT_OK)
        return;
    s->updating = true;
    for (int i = 0; i < static_cast<int>(s->buttons.size()); ++i) {
        rockcat_assignment b{};
        rockcat_profile_get_input(s->profile, i / n_inputs(s), i % n_inputs(s), &b);
        ensure_combo_id(s, s->buttons[i].combo, b.type);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(s->buttons[i].p1), 0);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(s->buttons[i].p2), 0);
        update_button_row_sensitivity(s, i);
    }
    s->updating = false;
    set_status(s, "Factory layout loaded, press APPLY to write it", nullptr);
    schedule_auto_apply(s);
}

GtkWidget *build_buttons_page(app_state *s)
{
    GtkWidget *page = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 14);
    gtk_container_set_border_width(GTK_CONTAINER(page), 16);

    const int inputs = n_inputs(s), layers = n_layers(s);
    s->buttons.assign(static_cast<size_t>(inputs * layers), button_row{});
    s->button_names.assign(static_cast<size_t>(inputs), nullptr);
    s->button_cells.assign(static_cast<size_t>(inputs * layers), nullptr);
    // every other mouse gets ROCCATs picture of it with a marker on every button, if the build has one
    if (s->view) {
        s->mouse_buttons = gtk_drawing_area_new();
        int w = 0, h = 0;
        // as high as on the lighting page. what is below the buttons (the back of the Nyth) is left out here
        view_buttons_size(s->view, MOUSE_VIEW_HEIGHT, &w, &h);
        gtk_widget_set_size_request(s->mouse_buttons, w, h);
        gtk_widget_set_hexpand(s->mouse_buttons, TRUE);
        gtk_widget_set_vexpand(s->mouse_buttons, TRUE);
        gtk_widget_add_events(s->mouse_buttons, GDK_POINTER_MOTION_MASK | GDK_BUTTON_PRESS_MASK);
        g_signal_connect(s->mouse_buttons, "draw", G_CALLBACK(on_draw_view_buttons), s);
        g_signal_connect(s->mouse_buttons, "motion-notify-event", G_CALLBACK(on_view_motion), s);
        g_signal_connect(s->mouse_buttons, "button-press-event", G_CALLBACK(on_view_click), s);
        gtk_widget_add_events(s->mouse_buttons, GDK_LEAVE_NOTIFY_MASK);
        g_signal_connect(s->mouse_buttons, "leave-notify-event", G_CALLBACK(on_view_leave), s);
    }
    // a mouse with caps on its side to put in yourself: the picture gets a TOP and a SIDE tab
    if (s->side) {
        s->button_stack = gtk_stack_new();
        gtk_stack_set_transition_type(GTK_STACK(s->button_stack), GTK_STACK_TRANSITION_TYPE_CROSSFADE);
        if (s->mouse_buttons)
            gtk_stack_add_titled(GTK_STACK(s->button_stack), s->mouse_buttons, "top", "TOP");
        gtk_stack_add_titled(GTK_STACK(s->button_stack), build_side_view(s), "side", "SIDE");
        GtkWidget *tabs = gtk_stack_switcher_new();
        gtk_stack_switcher_set_stack(GTK_STACK_SWITCHER(tabs), GTK_STACK(s->button_stack));
        gtk_widget_set_halign(tabs, GTK_ALIGN_CENTER);
        g_signal_connect_swapped(s->button_stack, "notify::visible-child-name", G_CALLBACK(side_apply_rows), s);
        // which picture is showing is no change to the profile
        g_object_set_data(G_OBJECT(tabs), "rc-no-autoapply", GINT_TO_POINTER(1));
        GtkWidget *col = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
        gtk_box_pack_start(GTK_BOX(col), tabs, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(col), s->button_stack, TRUE, TRUE, 0);
        gtk_widget_set_hexpand(col, TRUE);
        gtk_box_pack_start(GTK_BOX(page), col, TRUE, TRUE, 0);
    } else if (s->mouse_buttons) {
        gtk_box_pack_start(GTK_BOX(page), s->mouse_buttons, TRUE, TRUE, 0);
    }
    // the list goes in the order of the numbers on the markers, which is the order Swarm had. without a view its our own order
    std::vector<int> order(static_cast<size_t>(inputs));
    for (int i = 0; i < inputs; ++i)
        order[static_cast<size_t>(i)] = i;
    // the side buttons go after the top ones and count 1 to 12 like the markers on the side
    auto number = [s](int input) { return side_input(s, input) ? side_number(s, input) : button_number(s, input); };
    auto place = [s, &number](int input) { return (side_input(s, input) ? 1000 : 0) + number(input); };
    if (s->view)
        std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return place(a) < place(b); });

    GtkWidget *grid = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(grid), 10);
    gtk_grid_set_row_spacing(GTK_GRID(grid), 4);
    gtk_grid_attach(GTK_GRID(grid), label("BUTTON", "rc-hint"), 0, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), label("STANDARD FUNCTION", "rc-hint"), 1, 0, 1, 1);
    if (layers > 1)
        gtk_grid_attach(GTK_GRID(grid), label("EASY-SHIFT[+] FUNCTION", "rc-hint"), 2, 0, 1, 1);

    for (int line = 0; line < inputs; ++line) {
        const int i = order[static_cast<size_t>(line)];
        char t[64];
        std::snprintf(t, sizeof t, "%d  %s", number(i), rockcat_input_label(s->caps, i));
        GtkWidget *name = label(t);
        add_class(name, "rc-row-name");
        s->button_names[static_cast<size_t>(i)] = name;
        gtk_grid_attach(GTK_GRID(grid), name, 0, line + 1, 1, 1);
        for (int layer = 0; layer < layers; ++layer) {
            int idx = i + layer * inputs;
            button_row &r = s->buttons[static_cast<size_t>(idx)];
            r.combo = button_combo(s, idx);
            r.p1 = gtk_spin_button_new_with_range(0, 255, 1);
            r.p2 = gtk_spin_button_new_with_range(0, 255, 1);
            // raw parameter holders; shortcuts are edited as text
            gtk_widget_set_no_show_all(r.p1, TRUE);
            gtk_widget_set_no_show_all(r.p2, TRUE);
            r.text = gtk_entry_new();
            gtk_entry_set_placeholder_text(GTK_ENTRY(r.text), "macro text (optional)");
            gtk_entry_set_width_chars(GTK_ENTRY(r.text), 14);
            GtkWidget *cell = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
            gtk_box_pack_start(GTK_BOX(cell), r.combo, TRUE, TRUE, 0);
            gtk_box_pack_start(GTK_BOX(cell), r.p1, FALSE, FALSE, 0);
            gtk_box_pack_start(GTK_BOX(cell), r.p2, FALSE, FALSE, 0);
            gtk_box_pack_start(GTK_BOX(cell), r.text, FALSE, FALSE, 0);
            gtk_widget_set_no_show_all(r.p1, TRUE);
            gtk_widget_set_no_show_all(r.p2, TRUE);
            gtk_widget_set_no_show_all(r.text, TRUE);
            s->button_cells[static_cast<size_t>(idx)] = cell;
            gtk_grid_attach(GTK_GRID(grid), cell, 1 + layer, line + 1, 1, 1);
        }
    }
    GtkWidget *reset = gtk_button_new_with_label("RESTORE FACTORY LAYOUT");
    g_signal_connect(reset, "clicked", G_CALLBACK(on_reset_buttons), s);
    GtkWidget *hint = label("Shortcut: type a key combination such as ctrl+c or alt+f4. "
                            "Macro: type text to store it as a keystroke macro on APPLY. "
                            "The Easy-Shift[+] column is active while the thumb Easy-Shift button is held.", "rc-hint");
    gtk_label_set_line_wrap(GTK_LABEL(hint), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(hint), 70);
    gtk_label_set_xalign(GTK_LABEL(hint), 0);
    gtk_grid_attach(GTK_GRID(grid), hint, 0, inputs + 1, 3, 1);
    gtk_grid_attach(GTK_GRID(grid), reset, 0, inputs + 2, 1, 1);

    GtkWidget *scroll = gtk_scrolled_window_new(nullptr, nullptr);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_container_add(GTK_CONTAINER(scroll), grid);
    // a row that gets the focus (a click on its marker does that) scrolls itself into sight
    gtk_container_set_focus_vadjustment(GTK_CONTAINER(grid), gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(scroll)));
    // the table keeps its own width, a bigger window gives the room to the picture. without a picture it may spread
    const bool picture = s->mouse_buttons != nullptr || s->side;
    gtk_scrolled_window_set_propagate_natural_width(GTK_SCROLLED_WINDOW(scroll), picture);
    GtkWidget *panel = box_panel("BUTTON ASSIGNMENT", scroll);
    // next to the picture the table has the width every mouse page has on that side
    if (picture) {
        gtk_widget_set_size_request(panel, MOUSE_SIDE_WIDTH, -1);
        gtk_widget_set_hexpand(panel, FALSE);
        gtk_scrolled_window_set_propagate_natural_width(GTK_SCROLLED_WINDOW(scroll), FALSE);
    }
    gtk_box_pack_start(GTK_BOX(page), panel, !picture, TRUE, 0);
    side_apply_rows(s);
    return page;
}

} // namespace gui
