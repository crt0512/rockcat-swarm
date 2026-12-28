// device pictures out of the built in assets. the ROCCAT set is webp (tools/assets/to-webp.py), the free set is svg,
// so everything asks for a name without caring and gets whichever of the two the build has.
// webp goes through libwebp ourselves: the gdk-pixbuf webp loader is an extra package plenty of systems dont have.
// svg goes through the gdk-pixbuf loader of librsvg, the same one the logo and the icons of every gtk theme need

#include "app.h"

#include <algorithm>
#include <webp/decode.h>

namespace gui {

namespace {

GdkPixbuf *from_webp(const std::string &resource)
{
    GBytes *bytes = g_resources_lookup_data(resource.c_str(), G_RESOURCE_LOOKUP_FLAGS_NONE, nullptr);
    if (!bytes)
        return nullptr;
    gsize len = 0;
    const auto *data = static_cast<const uint8_t *>(g_bytes_get_data(bytes, &len));
    int w = 0, h = 0;
    uint8_t *rgba = WebPDecodeRGBA(data, len, &w, &h);
    g_bytes_unref(bytes);
    if (!rgba)
        return nullptr;
    // the pixbuf keeps libwebps buffer and hands it back when its done, no copy
    return gdk_pixbuf_new_from_data(rgba, GDK_COLORSPACE_RGB, TRUE, 8, w, h, w * 4,
                                    [](guchar *px, gpointer) { WebPFree(px); }, nullptr);
}

// the name may come with .png or .webp on it (view.ini says top.png, or top.svg in the free set)
std::string without_ending(const std::string &resource)
{
    std::string base = resource;
    for (const char *ext : {".png", ".webp", ".svg"})
        if (base.size() > std::strlen(ext) && base.compare(base.size() - std::strlen(ext), std::string::npos, ext) == 0)
            base.resize(base.size() - std::strlen(ext));
    return base;
}

bool there(const std::string &resource)
{
    return g_resources_get_info(resource.c_str(), G_RESOURCE_LOOKUP_FLAGS_NONE, nullptr, nullptr, nullptr);
}

// what hangs on the surface of an svg: where it came from and the sizes it was drawn at so far
struct sharp_set {
    std::string svg;
    std::vector<cairo_surface_t *> made; // the one used last is at the end
    int want = 0;                        // the width asked for that isnt drawn yet, and since when
    gint64 since = 0;
};

cairo_user_data_key_t SHARP;

void sharp_free(void *data)
{
    auto *set = static_cast<sharp_set *>(data);
    for (cairo_surface_t *m : set->made)
        cairo_surface_destroy(m);
    delete set;
}

// how long the size has to stay the same before its drawn anew. a few big svgs take longer than a frame
const int SETTLE_MS = 120;
// the buttons and the illumination page show the same picture in two sizes, one more is for going back and forth
const size_t KEEP_SIZES = 3;

gboolean draw_again(gpointer data)
{
    g_object_set_data(G_OBJECT(data), "sharp-timer", nullptr);
    gtk_widget_queue_draw(GTK_WIDGET(data));
    return G_SOURCE_REMOVE;
}

} // namespace

GdkPixbuf *asset_pixbuf(const std::string &resource, int width, int height)
{
    const std::string base = without_ending(resource);
    GdkPixbuf *pix = from_webp(base + ".webp");
    if (!pix) {
        // an svg is drawn at the size asked for right away, nothing gets scaled afterwards
        const std::string svg = base + ".svg";
        if (!there(svg))
            return nullptr;
        GError *err = nullptr;
        pix = width > 0 ? gdk_pixbuf_new_from_resource_at_scale(svg.c_str(), width, height, TRUE, &err)
                        : gdk_pixbuf_new_from_resource(svg.c_str(), &err);
        if (err) {
            // no svg loader on this system: say it once, every picture would say the same
            static bool told = false;
            if (!told)
                g_printerr("rockcat-swarm: cant draw the device pictures (%s), is the svg loader of librsvg installed?\n", err->message);
            told = true;
            g_error_free(err);
        }
        return pix;
    }
    if (width <= 0)
        return pix;
    // same as the png loader at_scale with aspect kept: fits into width x height, never stretched
    const int w = gdk_pixbuf_get_width(pix), h = gdk_pixbuf_get_height(pix);
    const double k = std::min(static_cast<double>(width) / w, static_cast<double>(height) / h);
    GdkPixbuf *scaled = gdk_pixbuf_scale_simple(pix, std::max(1, static_cast<int>(std::lround(w * k))),
                                                std::max(1, static_cast<int>(std::lround(h * k))), GDK_INTERP_HYPER);
    g_object_unref(pix);
    return scaled;
}

cairo_surface_t *asset_surface(const std::string &resource)
{
    GdkPixbuf *pix = asset_pixbuf(resource);
    if (!pix)
        return nullptr;
    cairo_surface_t *surface = gdk_cairo_surface_create_from_pixbuf(pix, 1, nullptr);
    g_object_unref(pix);
    const std::string base = without_ending(resource);
    if (surface && !there(base + ".webp"))
        cairo_surface_set_user_data(surface, &SHARP, new sharp_set{base + ".svg", {}, 0, 0}, sharp_free);
    return surface;
}

bool any_size(cairo_surface_t *surface)
{
    return surface && cairo_surface_get_user_data(surface, &SHARP);
}

cairo_surface_t *sharp_surface(cairo_surface_t *surface, GtkWidget *w, double scale)
{
    auto *set = surface ? static_cast<sharp_set *>(cairo_surface_get_user_data(surface, &SHARP)) : nullptr;
    if (!set)
        return surface;
    const int own_w = cairo_image_surface_get_width(surface), own_h = cairo_image_surface_get_height(surface);
    const int want = std::clamp(static_cast<int>(std::lround(own_w * scale * gtk_widget_get_scale_factor(w))), 1, 8192);
    if (want == own_w)
        return surface;
    cairo_surface_t *closest = surface;
    for (size_t i = 0; i < set->made.size(); ++i) {
        cairo_surface_t *m = set->made[i];
        const int mw = cairo_image_surface_get_width(m);
        if (mw == want) {
            std::rotate(set->made.begin() + static_cast<long>(i), set->made.begin() + static_cast<long>(i) + 1, set->made.end());
            return m;
        }
        if (std::abs(mw - want) < std::abs(cairo_image_surface_get_width(closest) - want))
            closest = m;
    }
    // the window is being resized: the closest one gets stretched until the size stays, then its drawn once
    const gint64 now = g_get_monotonic_time();
    if (set->want != want) {
        set->want = want;
        set->since = now;
    }
    if (!set->made.empty() && now - set->since < SETTLE_MS * 1000) {
        if (!g_object_get_data(G_OBJECT(w), "sharp-timer")) {
            g_object_set_data(G_OBJECT(w), "sharp-timer", GINT_TO_POINTER(1));
            g_timeout_add_full(G_PRIORITY_DEFAULT, SETTLE_MS + 10, draw_again, g_object_ref(w), g_object_unref);
        }
        return closest;
    }
    // both ways the same scale. rounded up the height never is what limits it, so the width comes out exact
    const double k = want / static_cast<double>(own_w);
    GdkPixbuf *pix = gdk_pixbuf_new_from_resource_at_scale(set->svg.c_str(), want, std::max(1, static_cast<int>(std::ceil(own_h * k - 0.001))),
                                                           FALSE, nullptr);
    if (!pix)
        return closest;
    cairo_surface_t *m = gdk_cairo_surface_create_from_pixbuf(pix, 1, nullptr);
    g_object_unref(pix);
    cairo_surface_set_device_scale(m, k, k);
    if (set->made.size() >= KEEP_SIZES) {
        cairo_surface_destroy(set->made.front());
        set->made.erase(set->made.begin());
    }
    set->made.push_back(m);
    return m;
}

} // namespace gui
