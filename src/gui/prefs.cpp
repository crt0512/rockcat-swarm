// the few things the gui remembers about itself (tray, start minimized), in the config dir
// and start on login, which is a file in the autostart folder every desktop looks at

#include "app.h"

#include <cerrno>
#include <glib/gstdio.h>

namespace gui {

std::string prefs_path()
{
    return std::string(rockcat_config_dir()) + "/gui.ini";
}

gui_prefs load_prefs()
{
    gui_prefs p;
    GKeyFile *kf = g_key_file_new();
    if (g_key_file_load_from_file(kf, prefs_path().c_str(), G_KEY_FILE_NONE, nullptr)) {
        // on unless somebody said no, a file from before this option existed has no say in it
        if (g_key_file_has_key(kf, "gui", "tray_icon", nullptr))
            p.tray_icon = g_key_file_get_boolean(kf, "gui", "tray_icon", nullptr);
        p.tray_style = std::clamp(g_key_file_get_integer(kf, "gui", "tray_style", nullptr), 0, 2);
        p.tray = g_key_file_get_boolean(kf, "gui", "tray", nullptr);
        p.start_minimized = g_key_file_get_boolean(kf, "gui", "start_minimized", nullptr);
        p.auto_apply = g_key_file_get_boolean(kf, "gui", "auto_apply", nullptr);
    }
    g_key_file_unref(kf);
    return p;
}

void save_prefs(const gui_prefs &p)
{
    GKeyFile *kf = g_key_file_new();
    g_key_file_load_from_file(kf, prefs_path().c_str(), G_KEY_FILE_KEEP_COMMENTS, nullptr);
    g_key_file_set_boolean(kf, "gui", "tray_icon", p.tray_icon);
    g_key_file_set_integer(kf, "gui", "tray_style", p.tray_style);
    g_key_file_set_boolean(kf, "gui", "tray", p.tray);
    g_key_file_set_boolean(kf, "gui", "start_minimized", p.start_minimized);
    g_key_file_remove_key(kf, "gui", "engine", nullptr); // pre-1.0.1 setting
    g_key_file_set_boolean(kf, "gui", "auto_apply", p.auto_apply);
    g_mkdir_with_parents(rockcat_config_dir(), 0755);
    g_key_file_save_to_file(kf, prefs_path().c_str(), nullptr);
    g_key_file_unref(kf);
}

static std::string autostart_path()
{
    return std::string(g_get_user_config_dir()) + "/autostart/rockcat-swarm.desktop";
}

// what goes behind Exec=. an installed one goes by its name so it survives moving from /usr/local to a package,
// a build that isnt installed anywhere only has its own path
static std::string autostart_command()
{
    std::string cmd = "rockcat-swarm";
    gchar *installed = g_find_program_in_path("rockcat-swarm");
    gchar *self = installed ? nullptr : g_file_read_link("/proc/self/exe", nullptr);
    if (self) {
        // desktop files have quoting rules of their own because of course they do
        cmd = "\"";
        for (const char *p = self; *p; ++p) {
            if (std::strchr("\"`$\\", *p))
                cmd += '\\';
            if (*p == '%')
                cmd += '%';
            cmd += *p;
        }
        cmd += '"';
    }
    g_free(installed);
    g_free(self);
#ifdef ROCKCAT_HAVE_TRAY
    cmd += " --minimized";
#endif
    return cmd;
}

bool autostart_enabled()
{
    GKeyFile *kf = g_key_file_new();
    bool on = g_key_file_load_from_file(kf, autostart_path().c_str(), G_KEY_FILE_NONE, nullptr);
    // the startup settings of the desktops dont delete the file when somebody switches it off there, they write one of these into it
    if (on && g_key_file_get_boolean(kf, "Desktop Entry", "Hidden", nullptr))
        on = false;
    if (on && g_key_file_has_key(kf, "Desktop Entry", "X-GNOME-Autostart-enabled", nullptr) &&
        !g_key_file_get_boolean(kf, "Desktop Entry", "X-GNOME-Autostart-enabled", nullptr))
        on = false;
    g_key_file_unref(kf);
    return on;
}

bool autostart_set(bool on)
{
    const std::string path = autostart_path();
    if (!on)
        return g_unlink(path.c_str()) == 0 || errno == ENOENT;
    gchar *dir = g_path_get_dirname(path.c_str());
    g_mkdir_with_parents(dir, 0755);
    g_free(dir);
    GKeyFile *kf = g_key_file_new();
    g_key_file_set_string(kf, "Desktop Entry", "Type", "Application");
    g_key_file_set_string(kf, "Desktop Entry", "Name", "Rockcat Swarm");
    g_key_file_set_string(kf, "Desktop Entry", "Comment", "Keeps the lighting engine running");
    g_key_file_set_string(kf, "Desktop Entry", "Exec", autostart_command().c_str());
    g_key_file_set_string(kf, "Desktop Entry", "Icon", "rockcat-swarm");
    g_key_file_set_boolean(kf, "Desktop Entry", "Terminal", FALSE);
    const bool ok = g_key_file_save_to_file(kf, path.c_str(), nullptr);
    g_key_file_unref(kf);
    return ok;
}

} // namespace gui
