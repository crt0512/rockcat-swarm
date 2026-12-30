// the macro manager: macros kept on the pc, in groups, that belong to no device. made, recorded and changed here with
// nothing plugged in, copied in from the devices that are, and put on a key from the key assignment page.
// they live in ~/.config/rockcat/macros.ini: a section per group, a line per macro, "loop|key.action.delay key.action.delay .."

#include "app.h"

#include <memory>
#include <set>

namespace gui {

namespace {

struct lib_macro {
    std::string group, name;
    rockcat_macro m{};
};

// (a group with nothing in it still has to be a group after a restart)
const char *const EMPTY_GROUP = "__group";

std::string library_path()
{
    return std::string(rockcat_config_dir()) + "/macros.ini";
}

struct library {
    std::vector<std::string> groups;
    std::vector<lib_macro> macros;
};

library library_load()
{
    library lib;
    GKeyFile *kf = g_key_file_new();
    if (g_key_file_load_from_file(kf, library_path().c_str(), G_KEY_FILE_NONE, nullptr)) {
        gsize n_groups = 0;
        gchar **groups = g_key_file_get_groups(kf, &n_groups);
        for (gsize g = 0; g < n_groups; ++g) {
            lib.groups.push_back(groups[g]);
            gsize n_keys = 0;
            gchar **keys = g_key_file_get_keys(kf, groups[g], &n_keys, nullptr);
            for (gsize k = 0; keys && k < n_keys; ++k) {
                if (std::strcmp(keys[k], EMPTY_GROUP) == 0)
                    continue;
                gchar *value = g_key_file_get_string(kf, groups[g], keys[k], nullptr);
                lib_macro one;
                one.group = groups[g];
                one.name = keys[k];
                std::snprintf(one.m.name, sizeof one.m.name, "%s", keys[k]);
                std::snprintf(one.m.set_name, sizeof one.m.set_name, "%s", groups[g]);
                const char *at = value ? value : "";
                one.m.loop = static_cast<uint8_t>(std::max(1L, std::min(255L, std::strtol(at, nullptr, 10))));
                at = std::strchr(at, '|');
                while (at && *++at && one.m.count < ROCKCAT_MACRO_KEYSTROKES) {
                    int key = 0, action = 0, delay = 0;
                    if (std::sscanf(at, "%d.%d.%d", &key, &action, &delay) != 3)
                        break;
                    one.m.keys[one.m.count++] = rockcat_keystroke{static_cast<uint8_t>(key), static_cast<uint8_t>(action),
                                                                  static_cast<uint16_t>(std::max(0, std::min(65535, delay)))};
                    at = std::strchr(at, ' ');
                }
                g_free(value);
                lib.macros.push_back(one);
            }
            g_strfreev(keys);
        }
        g_strfreev(groups);
    }
    g_key_file_free(kf);
    return lib;
}

void library_save(const library &lib)
{
    GKeyFile *kf = g_key_file_new();
    for (const std::string &g : lib.groups)
        g_key_file_set_string(kf, g.c_str(), EMPTY_GROUP, "1");
    for (const lib_macro &one : lib.macros) {
        std::string value = std::to_string(one.m.loop ? one.m.loop : 1) + "|";
        for (int i = 0; i < one.m.count; ++i)
            value += (i ? " " : "") + std::to_string(one.m.keys[i].key) + "." + std::to_string(one.m.keys[i].action) + "." +
                     std::to_string(one.m.keys[i].delay_ms);
        g_key_file_set_string(kf, one.group.c_str(), one.name.c_str(), value.c_str());
    }
    g_mkdir_with_parents(rockcat_config_dir(), 0700);
    g_key_file_save_to_file(kf, library_path().c_str(), nullptr);
    g_key_file_free(kf);
}

// a name that is not taken yet in that group: "Macro", "Macro 2", "Macro 3"
std::string free_name(const library &lib, const std::string &group, std::string want)
{
    if (want.empty())
        want = "Macro";
    // (the file format has its own ideas about a few characters in a name)
    for (char &c : want)
        if (c == '=' || c == '[' || c == ']' || c == '\n' || c == '\r')
            c = ' ';
    auto taken = [&](const std::string &n) {
        for (const lib_macro &one : lib.macros)
            if (one.group == group && one.name == n)
                return true;
        return false;
    };
    if (!taken(want))
        return want;
    for (int i = 2;; ++i)
        if (!taken(want + " " + std::to_string(i)))
            return want + " " + std::to_string(i);
}

std::string free_group(const library &lib, std::string want)
{
    for (char &c : want)
        if (c == '[' || c == ']' || c == '\n' || c == '\r')
            c = ' ';
    auto taken = [&](const std::string &n) { return std::find(lib.groups.begin(), lib.groups.end(), n) != lib.groups.end(); };
    if (!taken(want))
        return want;
    for (int i = 2;; ++i)
        if (!taken(want + " " + std::to_string(i)))
            return want + " " + std::to_string(i);
}

/* ---- the window ------------------------------------------------------------ */

enum { COL_NAME, COL_GROUP, COL_INDEX }; // index into library.macros, -1 for a group row

struct manager {
    app_state *app = nullptr;
    library lib;
    GtkWidget *window = nullptr, *tree = nullptr, *steps = nullptr, *editor = nullptr, *record = nullptr, *loop = nullptr, *fixed = nullptr,
              *count = nullptr, *status = nullptr, *import_button = nullptr;
    GtkTreeStore *store = nullptr;
    GtkListStore *step_store = nullptr;
    int selected = -1; // index into lib.macros
    std::string selected_group;
    bool filling = false, recording = false;
    std::vector<int> held;
    gint64 last_event = 0;
};

manager *g_manager = nullptr;

void say(manager *m, const char *text)
{
    gtk_label_set_text(GTK_LABEL(m->status), text);
}

void fill_steps(manager *m)
{
    m->filling = true;
    gtk_list_store_clear(m->step_store);
    const bool has = m->selected >= 0 && m->selected < static_cast<int>(m->lib.macros.size());
    gtk_widget_set_sensitive(m->editor, has);
    if (has) {
        const rockcat_macro &mac = m->lib.macros[static_cast<size_t>(m->selected)].m;
        for (int i = 0; i < mac.count; ++i) {
            GtkTreeIter it;
            gtk_list_store_append(m->step_store, &it);
            gtk_list_store_set(m->step_store, &it, 0, i + 1, 1, key_usage_text(mac.keys[i].key).c_str(), 2,
                               mac.keys[i].action == ROCKCAT_KEY_PRESS ? "down" : "up", 3, static_cast<int>(mac.keys[i].delay_ms), -1);
        }
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(m->loop), mac.loop ? mac.loop : 1);
        char n[64];
        std::snprintf(n, sizeof n, "%d of %d steps", mac.count, ROCKCAT_MACRO_KEYSTROKES);
        gtk_label_set_text(GTK_LABEL(m->count), n);
    } else {
        gtk_label_set_text(GTK_LABEL(m->count), "");
    }
    m->filling = false;
}

// the tree again from the library, with the same thing picked as before if it is still there
void fill_tree(manager *m)
{
    m->filling = true;
    gtk_tree_store_clear(m->store);
    GtkTreePath *pick = nullptr;
    for (const std::string &g : m->lib.groups) {
        GtkTreeIter group;
        gtk_tree_store_append(m->store, &group, nullptr);
        gtk_tree_store_set(m->store, &group, COL_NAME, g.c_str(), COL_GROUP, g.c_str(), COL_INDEX, -1, -1);
        if (m->selected < 0 && g == m->selected_group)
            pick = gtk_tree_model_get_path(GTK_TREE_MODEL(m->store), &group);
        for (size_t i = 0; i < m->lib.macros.size(); ++i) {
            if (m->lib.macros[i].group != g)
                continue;
            GtkTreeIter it;
            gtk_tree_store_append(m->store, &it, &group);
            gtk_tree_store_set(m->store, &it, COL_NAME, m->lib.macros[i].name.c_str(), COL_GROUP, g.c_str(), COL_INDEX, static_cast<int>(i), -1);
            if (static_cast<int>(i) == m->selected)
                pick = gtk_tree_model_get_path(GTK_TREE_MODEL(m->store), &it);
        }
    }
    gtk_tree_view_expand_all(GTK_TREE_VIEW(m->tree));
    m->filling = false;
    if (pick) {
        gtk_tree_selection_select_path(gtk_tree_view_get_selection(GTK_TREE_VIEW(m->tree)), pick);
        gtk_tree_path_free(pick);
    }
    fill_steps(m);
}

void changed(manager *m)
{
    library_save(m->lib);
}

void stop_recording(manager *m)
{
    if (m->record && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(m->record)))
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(m->record), FALSE);
}

void on_tree_selection(GtkTreeSelection *sel, gpointer data)
{
    auto *m = static_cast<manager *>(data);
    if (m->filling)
        return;
    stop_recording(m);
    GtkTreeModel *model = nullptr;
    GtkTreeIter it;
    m->selected = -1;
    m->selected_group.clear();
    if (gtk_tree_selection_get_selected(sel, &model, &it)) {
        gchar *group = nullptr;
        gtk_tree_model_get(model, &it, COL_GROUP, &group, COL_INDEX, &m->selected, -1);
        m->selected_group = group ? group : "";
        g_free(group);
    }
    fill_steps(m);
}

// a name typed into the tree: a group or a macro gets renamed, to something that is not taken
void on_name_edited(GtkCellRendererText *, gchar *path, gchar *text, gpointer data)
{
    auto *m = static_cast<manager *>(data);
    GtkTreeIter it;
    std::string want = text ? text : "";
    while (!want.empty() && want.back() == ' ')
        want.pop_back();
    if (want.empty() || !gtk_tree_model_get_iter_from_string(GTK_TREE_MODEL(m->store), &it, path))
        return;
    gchar *group = nullptr;
    int index = -1;
    gtk_tree_model_get(GTK_TREE_MODEL(m->store), &it, COL_GROUP, &group, COL_INDEX, &index, -1);
    const std::string old_group = group ? group : "";
    g_free(group);
    if (index < 0) {
        if (want == old_group)
            return;
        want = free_group(m->lib, want);
        for (std::string &g : m->lib.groups)
            if (g == old_group)
                g = want;
        for (lib_macro &one : m->lib.macros)
            if (one.group == old_group) {
                one.group = want;
                std::snprintf(one.m.set_name, sizeof one.m.set_name, "%s", want.c_str());
            }
        m->selected_group = want;
    } else {
        lib_macro &one = m->lib.macros[static_cast<size_t>(index)];
        if (want == one.name)
            return;
        one.name.clear(); // so its own old name is not in the way
        one.name = free_name(m->lib, one.group, want);
        std::snprintf(one.m.name, sizeof one.m.name, "%s", one.name.c_str());
    }
    changed(m);
    fill_tree(m);
}

void on_new_group(GtkButton *, gpointer data)
{
    auto *m = static_cast<manager *>(data);
    const std::string name = free_group(m->lib, "New group");
    m->lib.groups.push_back(name);
    m->selected = -1;
    m->selected_group = name;
    changed(m);
    fill_tree(m);
    say(m, "Double click a name to change it.");
}

void on_new_macro(GtkButton *, gpointer data)
{
    auto *m = static_cast<manager *>(data);
    if (m->selected_group.empty()) {
        if (m->lib.groups.empty())
            m->lib.groups.push_back("Macros");
        m->selected_group = m->lib.groups.front();
    }
    lib_macro one;
    one.group = m->selected_group;
    one.name = free_name(m->lib, one.group, "Macro");
    std::snprintf(one.m.name, sizeof one.m.name, "%s", one.name.c_str());
    std::snprintf(one.m.set_name, sizeof one.m.set_name, "%s", one.group.c_str());
    one.m.loop = 1;
    m->lib.macros.push_back(one);
    m->selected = static_cast<int>(m->lib.macros.size()) - 1;
    changed(m);
    fill_tree(m);
    say(m, "Press RECORD and type it. Double click the name to change it.");
}

void on_delete_picked(GtkButton *, gpointer data)
{
    auto *m = static_cast<manager *>(data);
    stop_recording(m);
    if (m->selected >= 0) {
        m->lib.macros.erase(m->lib.macros.begin() + m->selected);
        m->selected = -1;
    } else if (!m->selected_group.empty()) {
        // a group goes with everything in it, so that gets asked first
        int inside = 0;
        for (const lib_macro &one : m->lib.macros)
            inside += one.group == m->selected_group;
        if (inside) {
            GtkWidget *ask = gtk_message_dialog_new(GTK_WINDOW(m->window), GTK_DIALOG_MODAL, GTK_MESSAGE_WARNING, GTK_BUTTONS_NONE,
                                                    "Delete the group \"%s\" and the %d macro%s in it?", m->selected_group.c_str(), inside,
                                                    inside == 1 ? "" : "s");
            gtk_dialog_add_buttons(GTK_DIALOG(ask), "CANCEL", GTK_RESPONSE_CANCEL, "DELETE", GTK_RESPONSE_ACCEPT, nullptr);
            gtk_dialog_set_default_response(GTK_DIALOG(ask), GTK_RESPONSE_CANCEL);
            add_class(ask, "rockcat");
            const bool yes = gtk_dialog_run(GTK_DIALOG(ask)) == GTK_RESPONSE_ACCEPT;
            gtk_widget_destroy(ask);
            if (!yes)
                return;
        }
        const std::string gone = m->selected_group;
        m->lib.macros.erase(std::remove_if(m->lib.macros.begin(), m->lib.macros.end(), [&](const lib_macro &one) { return one.group == gone; }),
                            m->lib.macros.end());
        m->lib.groups.erase(std::remove(m->lib.groups.begin(), m->lib.groups.end(), gone), m->lib.groups.end());
        m->selected_group.clear();
    } else {
        return;
    }
    changed(m);
    fill_tree(m);
}

// MOVE TO: the picked macro goes into another group, chosen from a little menu of the groups there are
void on_move_to(GtkMenuItem *item, gpointer data)
{
    auto *m = static_cast<manager *>(data);
    if (m->selected < 0)
        return;
    lib_macro &one = m->lib.macros[static_cast<size_t>(m->selected)];
    const std::string to = gtk_menu_item_get_label(item);
    if (to == one.group)
        return;
    const std::string name = one.name;
    one.name.clear();
    one.group = to;
    one.name = free_name(m->lib, to, name);
    std::snprintf(one.m.name, sizeof one.m.name, "%s", one.name.c_str());
    std::snprintf(one.m.set_name, sizeof one.m.set_name, "%s", to.c_str());
    changed(m);
    fill_tree(m);
}

void on_move(GtkButton *b, gpointer data)
{
    auto *m = static_cast<manager *>(data);
    if (m->selected < 0) {
        say(m, "Pick a macro first.");
        return;
    }
    GtkWidget *menu = gtk_menu_new();
    for (const std::string &g : m->lib.groups) {
        GtkWidget *item = gtk_menu_item_new_with_label(g.c_str());
        g_signal_connect(item, "activate", G_CALLBACK(on_move_to), m);
        gtk_menu_shell_append(GTK_MENU_SHELL(menu), item);
    }
    gtk_widget_show_all(menu);
    gtk_menu_popup_at_widget(GTK_MENU(menu), GTK_WIDGET(b), GDK_GRAVITY_SOUTH_WEST, GDK_GRAVITY_NORTH_WEST, nullptr);
}

void on_duplicate(GtkButton *, gpointer data)
{
    auto *m = static_cast<manager *>(data);
    if (m->selected < 0)
        return;
    lib_macro copy = m->lib.macros[static_cast<size_t>(m->selected)];
    copy.name = free_name(m->lib, copy.group, copy.name);
    std::snprintf(copy.m.name, sizeof copy.m.name, "%s", copy.name.c_str());
    m->lib.macros.push_back(copy);
    m->selected = static_cast<int>(m->lib.macros.size()) - 1;
    changed(m);
    fill_tree(m);
}

rockcat_macro *picked(manager *m)
{
    return m->selected >= 0 && m->selected < static_cast<int>(m->lib.macros.size()) ? &m->lib.macros[static_cast<size_t>(m->selected)].m : nullptr;
}

void on_record(GtkToggleButton *b, gpointer data)
{
    auto *m = static_cast<manager *>(data);
    rockcat_macro *mac = picked(m);
    m->recording = gtk_toggle_button_get_active(b) && mac;
    if (m->recording) {
        // a new recording replaces what was there
        mac->count = 0;
        m->held.clear();
        m->last_event = 0;
        gtk_button_set_label(GTK_BUTTON(b), "STOP");
        say(m, "Recording: type the macro, then press STOP.");
        gtk_widget_grab_focus(m->steps);
    } else {
        gtk_button_set_label(GTK_BUTTON(b), "RECORD");
        if (mac) {
            changed(m);
            say(m, "Recorded.");
        }
    }
    fill_steps(m);
}

// every key that goes down or up while recording, with the time since the one before as the delay of that one
gboolean on_key(GtkWidget *, GdkEventKey *e, gpointer data)
{
    auto *m = static_cast<manager *>(data);
    rockcat_macro *mac = picked(m);
    if (!m->recording || !mac)
        return FALSE;
    const int usage = key_usage_of_event(e);
    if (!usage)
        return TRUE;
    const bool down = e->type == GDK_KEY_PRESS;
    const bool is_held = std::find(m->held.begin(), m->held.end(), usage) != m->held.end();
    // a held key repeats, which is the pc and not the person
    if (down == is_held)
        return TRUE;
    if (down)
        m->held.push_back(usage);
    else
        m->held.erase(std::remove(m->held.begin(), m->held.end(), usage), m->held.end());
    if (mac->count >= ROCKCAT_MACRO_KEYSTROKES) {
        stop_recording(m);
        say(m, "Thats as long as a macro gets.");
        return TRUE;
    }
    const gint64 now = g_get_monotonic_time();
    if (mac->count > 0 && m->last_event)
        mac->keys[mac->count - 1].delay_ms = static_cast<uint16_t>(std::min<gint64>(65535, (now - m->last_event) / 1000));
    m->last_event = now;
    mac->keys[mac->count++] = rockcat_keystroke{static_cast<uint8_t>(usage), static_cast<uint8_t>(down ? ROCKCAT_KEY_PRESS : ROCKCAT_KEY_RELEASE), 10};
    fill_steps(m);
    return TRUE;
}

void on_delay_edited(GtkCellRendererText *, gchar *path, gchar *text, gpointer data)
{
    auto *m = static_cast<manager *>(data);
    rockcat_macro *mac = picked(m);
    const int row = std::atoi(path);
    if (!mac || row < 0 || row >= mac->count)
        return;
    mac->keys[row].delay_ms = static_cast<uint16_t>(std::max(0L, std::min(65535L, std::strtol(text, nullptr, 10))));
    changed(m);
    fill_steps(m);
}

void on_loop(GtkSpinButton *b, gpointer data)
{
    auto *m = static_cast<manager *>(data);
    rockcat_macro *mac = picked(m);
    if (m->filling || !mac)
        return;
    mac->loop = static_cast<uint8_t>(gtk_spin_button_get_value_as_int(b));
    changed(m);
}

void on_set_all(GtkButton *, gpointer data)
{
    auto *m = static_cast<manager *>(data);
    rockcat_macro *mac = picked(m);
    if (!mac)
        return;
    for (int i = 0; i < mac->count; ++i)
        mac->keys[i].delay_ms = static_cast<uint16_t>(gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(m->fixed)));
    changed(m);
    fill_steps(m);
}

void on_remove_step(GtkButton *, gpointer data)
{
    auto *m = static_cast<manager *>(data);
    rockcat_macro *mac = picked(m);
    GtkTreeModel *model = nullptr;
    GtkTreeIter it;
    if (!mac || !gtk_tree_selection_get_selected(gtk_tree_view_get_selection(GTK_TREE_VIEW(m->steps)), &model, &it))
        return;
    int number = 0;
    gtk_tree_model_get(model, &it, 0, &number, -1);
    const int row = number - 1;
    if (row < 0 || row >= mac->count)
        return;
    for (int i = row; i + 1 < mac->count; ++i)
        mac->keys[i] = mac->keys[i + 1];
    --mac->count;
    changed(m);
    fill_steps(m);
}

void on_clear(GtkButton *, gpointer data)
{
    auto *m = static_cast<manager *>(data);
    stop_recording(m);
    if (rockcat_macro *mac = picked(m)) {
        mac->count = 0;
        changed(m);
        fill_steps(m);
    }
}

// IMPORT FROM DEVICES: every macro that sits on a button or key of anything plugged in, in a group per device. every
// device gets read on its own thread (five profiles of a keyboard take a few seconds), through a handle of its own
struct imported {
    std::vector<lib_macro> found;
    int devices = 0, failed = 0;
};

void import_from(const rockcat_device_info &info, imported *out)
{
    rockcat_device *dev = nullptr;
    if (rockcat_open(info.path, &dev) != ROCKCAT_OK || !dev)
        return;
    const rockcat_caps *caps = rockcat_get_caps(dev);
    if (!caps || !(caps->features & ROCKCAT_HAS_MACROS)) {
        rockcat_close(dev);
        return;
    }
    ++out->devices;
    const uint8_t macro_type = caps->kind == ROCKCAT_KIND_KEYBOARD ? static_cast<uint8_t>(ROCKCAT_KF_MACRO) : static_cast<uint8_t>(ROCKCAT_BT_MACRO);
    for (int p = 0; p < caps->profile_count; ++p) {
        rockcat_profile *prof = nullptr;
        if (rockcat_profile_read(dev, p, &prof) != ROCKCAT_OK || !prof) {
            ++out->failed;
            continue;
        }
        for (int layer = 0; layer < caps->layer_count; ++layer)
            for (int input = 0; input < caps->input_count; ++input) {
                rockcat_assignment a{};
                if (rockcat_profile_get_input(prof, layer, input, &a) != ROCKCAT_OK || a.type != macro_type)
                    continue;
                lib_macro one;
                if (rockcat_profile_get_macro(dev, prof, layer, input, &one.m) != ROCKCAT_OK || one.m.count == 0)
                    continue;
                one.group = info.name;
                char name[96];
                // the name it has on the device if it has one, and where it was found either way
                std::snprintf(name, sizeof name, "%s%s(profile %d, %s%s)", one.m.name, one.m.name[0] ? " " : "", p + 1,
                              layer ? (std::string(rockcat_layer_label(caps, layer)) + " + ").c_str() : "", rockcat_input_label(caps, input));
                one.name = name;
                out->found.push_back(one);
            }
        rockcat_profile_free(prof);
    }
    rockcat_close(dev);
}

void on_import(GtkButton *b, gpointer data)
{
    auto *m = static_cast<manager *>(data);
    gtk_widget_set_sensitive(GTK_WIDGET(b), FALSE);
    say(m, "Reading the macros of everything that is plugged in…");
    // (a device can show up once per interface it has, one of them is enough)
    std::vector<rockcat_device_info> from;
    std::set<std::string> seen;
    for (const rockcat_device_info &d : m->app->devices)
        if (seen.insert(std::string(d.name) + "/" + d.serial).second)
            from.push_back(d);
    // they all read at the same time, the last one to be done puts it together, in the order of the tabs
    auto parts = std::make_shared<std::vector<imported>>(std::max<size_t>(from.size(), 1));
    auto left = std::make_shared<size_t>(parts->size());
    const auto done = [parts, left] {
        if (--*left > 0)
            return;
        auto got = std::make_shared<imported>();
        for (const imported &p : *parts) {
            got->found.insert(got->found.end(), p.found.begin(), p.found.end());
            got->devices += p.devices;
            got->failed += p.failed;
        }
        manager *m = g_manager;
        // (the window may be gone by the time the devices are through)
        if (!m)
            return;
        gtk_widget_set_sensitive(m->import_button, TRUE);
        int added = 0;
        for (lib_macro one : got->found) {
            if (std::find(m->lib.groups.begin(), m->lib.groups.end(), one.group) == m->lib.groups.end())
                m->lib.groups.push_back(one.group);
            // the same macro from the same place is in there already: imported before
            bool have = false;
            for (const lib_macro &old : m->lib.macros)
                have = have || (old.group == one.group && old.name == one.name && old.m.count == one.m.count &&
                                std::memcmp(old.m.keys, one.m.keys, sizeof one.m.keys[0] * static_cast<size_t>(one.m.count)) == 0);
            if (have)
                continue;
            one.name = free_name(m->lib, one.group, one.name);
            std::snprintf(one.m.name, sizeof one.m.name, "%.31s", one.name.c_str());
            std::snprintf(one.m.set_name, sizeof one.m.set_name, "%.39s", one.group.c_str());
            m->lib.macros.push_back(one);
            ++added;
        }
        changed(m);
        fill_tree(m);
        char text[160];
        if (got->devices == 0)
            std::snprintf(text, sizeof text, "Nothing plugged in that keeps macros.");
        else
            std::snprintf(text, sizeof text, "%d new macro%s from %d device%s%s.", added, added == 1 ? "" : "s", got->devices,
                          got->devices == 1 ? "" : "s", got->failed ? " (some profiles could not be read)" : "");
        say(m, text);
    };
    if (from.empty())
        done();
    for (size_t i = 0; i < from.size(); ++i) {
        const rockcat_device_info info = from[i];
        device_job_at(m->app, info.path, [parts, i, info] { import_from(info, &(*parts)[i]); }, done, false);
    }
}

void on_manager_destroy(GtkWidget *, gpointer data)
{
    auto *m = static_cast<manager *>(data);
    library_save(m->lib);
    if (g_manager == m)
        g_manager = nullptr;
    delete m;
}

} // namespace

void macro_library_add(const std::string &group, const rockcat_macro &mac)
{
    // through the window if it is open, so it shows up there and the two do not write over each other
    library own;
    library &lib = g_manager ? g_manager->lib : (own = library_load());
    if (std::find(lib.groups.begin(), lib.groups.end(), group) == lib.groups.end())
        lib.groups.push_back(group);
    lib_macro one;
    one.group = group;
    one.m = mac;
    one.name = free_name(lib, group, mac.name);
    std::snprintf(one.m.name, sizeof one.m.name, "%.31s", one.name.c_str());
    lib.macros.push_back(one);
    library_save(lib);
    if (g_manager)
        fill_tree(g_manager);
}

// a small window with the library as a tree, to take one macro out of it
bool macro_library_pick(app_state *s, rockcat_macro *out)
{
    const library lib = g_manager ? g_manager->lib : library_load();
    if (lib.macros.empty()) {
        set_status(s, "The macro manager has no macros yet (three dots, top right)", nullptr);
        return false;
    }
    GtkWidget *d = gtk_dialog_new_with_buttons("Macro from the library", GTK_WINDOW(s->window), GTK_DIALOG_MODAL, "CANCEL", GTK_RESPONSE_CANCEL,
                                               "USE", GTK_RESPONSE_ACCEPT, nullptr);
    add_class(d, "rockcat");
    gtk_window_set_default_size(GTK_WINDOW(d), 380, 420);
    GtkTreeStore *store = gtk_tree_store_new(2, G_TYPE_STRING, G_TYPE_INT);
    for (const std::string &g : lib.groups) {
        GtkTreeIter group;
        gtk_tree_store_append(store, &group, nullptr);
        gtk_tree_store_set(store, &group, 0, g.c_str(), 1, -1, -1);
        for (size_t i = 0; i < lib.macros.size(); ++i)
            if (lib.macros[i].group == g) {
                GtkTreeIter it;
                gtk_tree_store_append(store, &it, &group);
                gtk_tree_store_set(store, &it, 0, lib.macros[i].name.c_str(), 1, static_cast<int>(i), -1);
            }
    }
    GtkWidget *tree = gtk_tree_view_new_with_model(GTK_TREE_MODEL(store));
    g_object_unref(store);
    gtk_tree_view_set_headers_visible(GTK_TREE_VIEW(tree), FALSE);
    gtk_tree_view_append_column(GTK_TREE_VIEW(tree), gtk_tree_view_column_new_with_attributes("", gtk_cell_renderer_text_new(), "text", 0, nullptr));
    gtk_tree_view_expand_all(GTK_TREE_VIEW(tree));
    GtkWidget *sw = gtk_scrolled_window_new(nullptr, nullptr);
    gtk_container_add(GTK_CONTAINER(sw), tree);
    gtk_widget_set_vexpand(sw, TRUE);
    GtkWidget *area = gtk_dialog_get_content_area(GTK_DIALOG(d));
    gtk_container_set_border_width(GTK_CONTAINER(area), 12);
    gtk_box_pack_start(GTK_BOX(area), sw, TRUE, TRUE, 0);
    gtk_widget_show_all(d);
    bool took = false;
    if (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_ACCEPT) {
        GtkTreeModel *model = nullptr;
        GtkTreeIter it;
        int index = -1;
        if (gtk_tree_selection_get_selected(gtk_tree_view_get_selection(GTK_TREE_VIEW(tree)), &model, &it))
            gtk_tree_model_get(model, &it, 1, &index, -1);
        if (index >= 0 && index < static_cast<int>(lib.macros.size())) {
            *out = lib.macros[static_cast<size_t>(index)].m;
            if (out->loop == 0)
                out->loop = 1;
            took = true;
        }
    }
    gtk_widget_destroy(d);
    return took;
}

GtkWidget *macro_manager_window()
{
    return g_manager ? g_manager->window : nullptr;
}

void open_macro_manager(app_state *s)
{
    if (g_manager) {
        gtk_window_present(GTK_WINDOW(g_manager->window));
        return;
    }
    manager *m = g_manager = new manager;
    m->app = s;
    m->lib = library_load();
    m->window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(m->window), "Macro Manager");
    gtk_window_set_transient_for(GTK_WINDOW(m->window), GTK_WINDOW(s->window));
    gtk_window_set_default_size(GTK_WINDOW(m->window), 860, 560);
    add_class(m->window, "rockcat");
    g_signal_connect(m->window, "destroy", G_CALLBACK(on_manager_destroy), m);
    g_signal_connect(m->window, "key-press-event", G_CALLBACK(on_key), m);
    g_signal_connect(m->window, "key-release-event", G_CALLBACK(on_key), m);

    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_container_set_border_width(GTK_CONTAINER(root), 14);
    GtkWidget *panes = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 14);

    // left: the groups and what is in them
    GtkWidget *left = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    m->store = gtk_tree_store_new(3, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_INT);
    m->tree = gtk_tree_view_new_with_model(GTK_TREE_MODEL(m->store));
    g_object_unref(m->store);
    gtk_tree_view_set_headers_visible(GTK_TREE_VIEW(m->tree), FALSE);
    GtkCellRenderer *name = gtk_cell_renderer_text_new();
    g_object_set(name, "editable", TRUE, nullptr);
    g_signal_connect(name, "edited", G_CALLBACK(on_name_edited), m);
    gtk_tree_view_append_column(GTK_TREE_VIEW(m->tree), gtk_tree_view_column_new_with_attributes("", name, "text", COL_NAME, nullptr));
    g_signal_connect(gtk_tree_view_get_selection(GTK_TREE_VIEW(m->tree)), "changed", G_CALLBACK(on_tree_selection), m);
    GtkWidget *tsw = gtk_scrolled_window_new(nullptr, nullptr);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(tsw), GTK_SHADOW_IN);
    gtk_widget_set_size_request(tsw, 300, -1);
    gtk_container_add(GTK_CONTAINER(tsw), m->tree);
    gtk_box_pack_start(GTK_BOX(left), tsw, TRUE, TRUE, 0);
    GtkWidget *lb = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(lb), 6);
    gtk_grid_set_row_spacing(GTK_GRID(lb), 6);
    gtk_grid_set_column_homogeneous(GTK_GRID(lb), TRUE);
    const struct {
        const char *text, *tip;
        GCallback go;
    } buttons[] = {{"NEW GROUP", "A group to keep macros together: per game, per program", G_CALLBACK(on_new_group)},
                   {"NEW MACRO", "An empty macro in the picked group", G_CALLBACK(on_new_macro)},
                   {"DUPLICATE", "A copy of the picked macro", G_CALLBACK(on_duplicate)},
                   {"MOVE TO…", "The picked macro into another group", G_CALLBACK(on_move)},
                   {"DELETE", "The picked macro, or the picked group with everything in it", G_CALLBACK(on_delete_picked)}};
    int at = 0;
    for (const auto &b : buttons) {
        GtkWidget *w = gtk_button_new_with_label(b.text);
        gtk_widget_set_tooltip_text(w, b.tip);
        g_signal_connect(w, "clicked", b.go, m);
        gtk_grid_attach(GTK_GRID(lb), w, at % 2, at / 2, 1, 1);
        ++at;
    }
    gtk_box_pack_start(GTK_BOX(left), lb, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(panes), box_panel("LIBRARY", left), FALSE, TRUE, 0);

    // right: the steps of the picked macro
    m->editor = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    GtkWidget *top = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    m->record = gtk_toggle_button_new_with_label("RECORD");
    gtk_widget_set_tooltip_text(m->record, "Type the macro while this is down, on any keyboard. Delays are recorded as typed");
    g_signal_connect(m->record, "toggled", G_CALLBACK(on_record), m);
    GtkWidget *clear = gtk_button_new_with_label("CLEAR"), *remove = gtk_button_new_with_label("REMOVE STEP");
    g_signal_connect(clear, "clicked", G_CALLBACK(on_clear), m);
    g_signal_connect(remove, "clicked", G_CALLBACK(on_remove_step), m);
    m->count = label("", "rc-hint");
    gtk_box_pack_start(GTK_BOX(top), m->record, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(top), clear, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(top), remove, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(top), m->count, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(m->editor), top, FALSE, FALSE, 0);
    m->step_store = gtk_list_store_new(4, G_TYPE_INT, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_INT);
    m->steps = gtk_tree_view_new_with_model(GTK_TREE_MODEL(m->step_store));
    g_object_unref(m->step_store);
    const char *heads[] = {"#", "KEY", "", "THEN WAIT (MS)"};
    for (int c = 0; c < 4; ++c) {
        GtkCellRenderer *r = gtk_cell_renderer_text_new();
        if (c == 3) {
            g_object_set(r, "editable", TRUE, nullptr);
            g_signal_connect(r, "edited", G_CALLBACK(on_delay_edited), m);
        }
        gtk_tree_view_append_column(GTK_TREE_VIEW(m->steps), gtk_tree_view_column_new_with_attributes(heads[c], r, "text", c, nullptr));
    }
    GtkWidget *ssw = gtk_scrolled_window_new(nullptr, nullptr);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(ssw), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(ssw), m->steps);
    gtk_box_pack_start(GTK_BOX(m->editor), ssw, TRUE, TRUE, 0);
    GtkWidget *g = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(g), 8);
    gtk_grid_set_row_spacing(GTK_GRID(g), 6);
    m->fixed = gtk_spin_button_new_with_range(0, 5000, 5);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(m->fixed), 20);
    GtkWidget *even = gtk_button_new_with_label("SET ALL");
    gtk_widget_set_tooltip_text(even, "Every delay gets this many milliseconds");
    g_signal_connect(even, "clicked", G_CALLBACK(on_set_all), m);
    GtkWidget *eb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_box_pack_start(GTK_BOX(eb), m->fixed, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(eb), even, FALSE, FALSE, 0);
    gtk_grid_attach(GTK_GRID(g), label("DELAYS"), 0, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(g), eb, 1, 0, 1, 1);
    m->loop = gtk_spin_button_new_with_range(1, 255, 1);
    g_signal_connect(m->loop, "value-changed", G_CALLBACK(on_loop), m);
    GtkWidget *pb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_box_pack_start(GTK_BOX(pb), m->loop, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(pb), label("times per press", "rc-hint"), FALSE, FALSE, 0);
    gtk_grid_attach(GTK_GRID(g), label("PLAYS"), 0, 1, 1, 1);
    gtk_grid_attach(GTK_GRID(g), pb, 1, 1, 1, 1);
    gtk_box_pack_start(GTK_BOX(m->editor), g, FALSE, FALSE, 0);
    GtkWidget *right = box_panel("MACRO", m->editor);
    gtk_widget_set_hexpand(right, TRUE);
    gtk_box_pack_start(GTK_BOX(panes), right, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(root), panes, TRUE, TRUE, 0);

    // bottom: what comes in from the devices, and what is going on
    GtkWidget *bottom = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    m->import_button = gtk_button_new_with_label("IMPORT FROM DEVICES");
    gtk_widget_set_tooltip_text(m->import_button, "Copies every macro that sits on a key or button of anything plugged in, into a group per device. "
                                                  "The devices are only read");
    g_signal_connect(m->import_button, "clicked", G_CALLBACK(on_import), m);
    m->status = label("Macros in here belong to no device. Put one on a key with FROM LIBRARY on the key assignment page.", "rc-hint");
    gtk_label_set_line_wrap(GTK_LABEL(m->status), TRUE);
    gtk_label_set_xalign(GTK_LABEL(m->status), 0);
    gtk_box_pack_start(GTK_BOX(bottom), m->import_button, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(bottom), m->status, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(root), bottom, FALSE, FALSE, 0);

    gtk_container_add(GTK_CONTAINER(m->window), root);
    fill_tree(m);
    gtk_widget_show_all(m->window);
}

} // namespace gui
