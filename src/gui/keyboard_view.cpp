// the keyboard on the illumination page: ROCCATs picture of the board with every key lit in the colour it has.
// click keys to pick them, then choose a colour and it goes onto the picked ones (or onto all, if none is picked)
// where the keys sit comes out of the key tables of the library, the pictures out of assets/.../keyboards/<product id>/

#include "app.h"

#include <algorithm>
#include <cstring>
#include <map>

namespace gui {

struct keyboard_art {
    // body, then per picture set (0 = iso boards, 1 = the US one) the keycaps and what is printed on them
    // (some boards have a US body of their own, without it the one body is used for both)
    cairo_surface_t *body = nullptr, *body_us = nullptr, *caps[2] = {}, *legends[2] = {};
    // a board that is lit all over and not just around the keys (Magma): the shape of that plate, and what is printed on it
    // (only the free pictures have that one by itself)
    cairo_surface_t *plate = nullptr, *plate_over = nullptr;
    bool plate_dark = false; // on the picture of the board, with the light off
    int picture_w = 0, picture_h = 0; // size of the pictures
    int space_w = 0, space_h = 0;     // the coordinates the key table uses, the pictures get stretched onto that
    int region = 0;                   // which regional layout is shown
    std::vector<int> regions;
    const rockcat_key *keys = nullptr;
    int key_count = 0;
    std::vector<key_box> cap_at;       // by key: where its cap is on the picture, see find_caps
    double x0 = 0, y0 = 0, x1 = 0, y1 = 0; // the part of the space that gets shown
    double board[4] = {0, 0, 0, 0};    // where the board sits on its picture, in key table coordinates. all zero = unknown
    std::vector<char> picked;          // by led
    // shift + drag: a box like the one for picking files, everything it touches gets picked on top of what was picked before
    bool boxing = false;
    double box[4] = {0, 0, 0, 0};      // where it started and where the pointer is, in key table coordinates
    std::vector<char> before;          // what was picked when the box started
    // the pictures already scaled to the size the widget has, by picture. scaling the big pictures down for every frame
    // (and the prints once for every key) was nearly all a redraw cost, scrolling the page stuttered from it
    struct scaled {
        cairo_surface_t *surface = nullptr;
        int w = 0, h = 0, factor = 0, from = 0; // from = how wide the picture was it got made out of
        double x0 = 0, y0 = 0, x1 = 0, y1 = 0; // the part shown when it was made (another layout shows another part)
    };
    mutable std::map<std::pair<GtkWidget *, cairo_surface_t *>, scaled> scaled_cache;
};

namespace {

// box = gets the part of the picture that isnt see through (left, top, right, bottom in pixels), for finding the board on it.
// the cable sticking out at the top doesnt count, that is not worth the room it takes: the board starts where a row is wide
cairo_surface_t *load(int pid, const char *name, int *box = nullptr)
{
    char path[128];
    std::snprintf(path, sizeof path, "/org/rockcat/swarm/assets/keyboards/%04x/%s", art_pid(pid), name);
    cairo_surface_t *surface = asset_surface(path);
    if (box && surface && cairo_image_surface_get_format(surface) == CAIRO_FORMAT_ARGB32) {
        cairo_surface_flush(surface);
        const int w = cairo_image_surface_get_width(surface), h = cairo_image_surface_get_height(surface), stride = cairo_image_surface_get_stride(surface);
        const unsigned char *px = cairo_image_surface_get_data(surface);
        box[0] = w, box[1] = h, box[2] = 0, box[3] = 0;
        for (int y = 0; y < h; ++y) {
            int filled = 0;
            for (int x = 0; x < w; ++x)
                if (reinterpret_cast<const uint32_t *>(px + y * stride)[x] >> 24 > 24) {
                    ++filled;
                    box[0] = std::min(box[0], x);
                    box[2] = std::max(box[2], x + 1);
                    box[3] = std::max(box[3], y + 1);
                }
            if (filled > w / 5)
                box[1] = std::min(box[1], y);
        }
    }
    return surface;
}

// is the plate a dark one? by the brightest tenth of it, between the keys its all shadows
bool dark_plate(cairo_surface_t *body, cairo_surface_t *plate)
{
    if (!body || !plate || cairo_image_surface_get_format(body) != CAIRO_FORMAT_ARGB32 || cairo_image_surface_get_format(plate) != CAIRO_FORMAT_ARGB32)
        return false;
    cairo_surface_flush(body);
    cairo_surface_flush(plate);
    const int w = std::min(cairo_image_surface_get_width(body), cairo_image_surface_get_width(plate));
    const int h = std::min(cairo_image_surface_get_height(body), cairo_image_surface_get_height(plate));
    std::vector<int> green;
    for (int y = 0; y < h; y += 4)
        for (int x = 0; x < w; x += 4)
            if (cairo_image_surface_get_data(plate)[y * cairo_image_surface_get_stride(plate) + 4 * x + 3] > 200)
                green.push_back(cairo_image_surface_get_data(body)[y * cairo_image_surface_get_stride(body) + 4 * x + 1]);
    if (green.empty())
        return false;
    const size_t bright = green.size() * 9 / 10;
    std::nth_element(green.begin(), green.begin() + static_cast<long>(bright), green.end());
    return green[bright] < 128;
}

// where the caps really are. the key table is a few pixels off the pictures, every key another way (with ROCCATs own ones too),
// and light drawn by the table came out thick on one side of a key and not at all on the other.
// from a bit inside of each edge of the table outwards until the cap ends, on some lines next to each other, the one in the
// middle counts. an edge that cant be found stays where the table has it
void find_caps(const rockcat_caps *device, keyboard_art *k, cairo_surface_t *caps)
{
    k->cap_at.clear();
    for (int i = 0; i < k->key_count; ++i)
        k->cap_at.push_back(key_box{double(k->keys[i].x), double(k->keys[i].y), double(k->keys[i].w), double(k->keys[i].h), {}});
    for (int i = 0; i < k->key_count; ++i) {
        int xy[24];
        const int n = std::min(rockcat_keyboard_key_outline(device, k->region, k->keys[i].name, xy, 12), 12);
        if (n >= 3)
            k->cap_at[static_cast<size_t>(i)].outline.assign(xy, xy + 2 * n);
    }
    if (!caps || cairo_image_surface_get_format(caps) != CAIRO_FORMAT_ARGB32 || k->space_w <= 0 || k->space_h <= 0)
        return;
    cairo_surface_flush(caps);
    const int w = cairo_image_surface_get_width(caps), h = cairo_image_surface_get_height(caps), stride = cairo_image_surface_get_stride(caps);
    const unsigned char *px = cairo_image_surface_get_data(caps);
    const double kx = w / static_cast<double>(k->space_w), ky = h / static_cast<double>(k->space_h);
    auto alpha = [&](int x, int y) {
        if (x < 0 || y < 0 || x >= w || y >= h)
            return 0;
        uint32_t v = 0;
        std::memcpy(&v, px + y * stride + x * 4, 4);
        return static_cast<int>(v >> 24);
    };
    // at = the edge, reach = how far it can be off, from .. to = the key along it, out = 1 or -1, which way is out of the key, upright = a left or right edge
    auto edge = [&](double at, double from, double to, int out, bool upright, int reach) {
        std::vector<double> found;
        for (int line = 1; line <= 15; ++line) {
            const int along = static_cast<int>(from + (to - from) * line / 16);
            const int start = static_cast<int>(at) - out * reach;
            auto here = [&](int p) { return upright ? alpha(p, along) : alpha(along, p); };
            const int solid = here(start);
            if (solid < 40)
                continue; // the notch of an iso enter
            for (int step = 1; step <= 2 * reach; ++step)
                if (here(start + out * step) < solid / 2) {
                    found.push_back(out > 0 ? start + step : start - step + 1);
                    break;
                }
        }
        if (found.size() < 3)
            return at;
        std::sort(found.begin(), found.end());
        return found[found.size() / 2];
    };
    for (key_box &b : k->cap_at) {
        const double l = b.x * kx, t = b.y * ky, r = (b.x + b.w) * kx, d = (b.y + b.h) * ky;
        if (r - l < 24 || d - t < 24)
            continue;
        const key_box was = b;
        const double x0 = edge(l, t, d, -1, true, 8), x1 = edge(r, t, d, 1, true, 8), y0 = edge(t, l, r, -1, false, 8), y1 = edge(d, l, r, 1, false, 8);
        b.x = x0 / kx, b.y = y0 / ky, b.w = (x1 - x0) / kx, b.h = (y1 - y0) / ky;
        // an outline: every level or upright side of it by itself, the notch of an iso enter is further off than the rest.
        // the corners of the slanted sides go along with the box
        const std::vector<double> o = b.outline;
        double area = 0;
        for (size_t p = 0; p < o.size(); p += 2) {
            const size_t q = (p + 2) % o.size();
            area += o[p] * o[q + 1] - o[q] * o[p + 1];
            b.outline[p] = b.x + (o[p] - was.x) * b.w / was.w;
            b.outline[p + 1] = b.y + (o[p + 1] - was.y) * b.h / was.h;
        }
        for (size_t p = 0; p < o.size(); p += 2) {
            const size_t q = (p + 2) % o.size();
            const bool upright = std::fabs(o[p] - o[q]) < 0.5;
            if (!upright && std::fabs(o[p + 1] - o[q + 1]) > 0.5)
                continue;
            // going round with the area positive, right is out on the way down
            const double run = upright ? o[q + 1] - o[p + 1] : o[p] - o[q];
            const int out = (run > 0) == (area > 0) ? 1 : -1;
            const size_t c = upright ? 0 : 1;
            const double scale = upright ? kx : ky, along = upright ? ky : kx, at = o[p + c] * scale;
            const double from = std::min(o[p + 1 - c], o[q + 1 - c]) * along, to = std::max(o[p + 1 - c], o[q + 1 - c]) * along;
            const double side = c ? was.y : was.x, size = c ? was.h : was.w;
            const bool notch = o[p + c] > side + 1 && o[p + c] < side + size - 1;
            b.outline[p + c] = b.outline[q + c] = edge(at, from, to, out, upright, notch ? 14 : 8) / scale;
        }
    }
}

void pick_region(app_state *s, int region)
{
    keyboard_art *k = s->kb;
    k->region = region;
    k->key_count = rockcat_keyboard_keys(s->caps, region, &k->keys);
    find_caps(s->caps, k, k->caps[region == 0 ? 1 : 0]);
    // what gets shown: the keys and a bit of board around them, the pictures are mostly empty space
    double x0 = 1e9, y0 = 1e9, x1 = 0, y1 = 0;
    for (int i = 0; i < k->key_count; ++i) {
        x0 = std::min<double>(x0, k->keys[i].x);
        y0 = std::min<double>(y0, k->keys[i].y);
        x1 = std::max<double>(x1, k->keys[i].x + k->keys[i].w);
        y1 = std::max<double>(y1, k->keys[i].y + k->keys[i].h);
    }
    // the whole board, palm rest and all, when the picture says where it is. keys can stick out over it and count too
    double pad = 26;
    if (k->board[2] > k->board[0]) {
        x0 = std::min(x0, k->board[0]);
        y0 = std::min(y0, k->board[1]);
        x1 = std::max(x1, k->board[2]);
        y1 = std::max(y1, k->board[3]);
        pad = 6;
    }
    k->x0 = std::max(0.0, x0 - pad);
    k->y0 = std::max(0.0, y0 - pad);
    k->x1 = std::min<double>(k->space_w, x1 + pad);
    k->y1 = std::min<double>(k->space_h, y1 + pad);
}

// leaves cairo in the coordinates of the key table. returns the scale, and where the shown part starts on the widget
double fit(const keyboard_art *k, GtkWidget *w, cairo_t *cr, double *left = nullptr, double *top = nullptr)
{
    double W = gtk_widget_get_allocated_width(w), H = gtk_widget_get_allocated_height(w);
    double cw = k->x1 - k->x0, ch = k->y1 - k->y0;
    double scale = std::min(W / cw, H / ch);
    // the whole picture onto whole pixels of the screen, one drawn for this size would get blurred again otherwise
    const int f = gtk_widget_get_scale_factor(w);
    scale = std::max(1.0, std::floor(k->space_w * scale * f + 0.001)) / (k->space_w * f);
    double x = std::round(((W - cw * scale) / 2 - k->x0 * scale) * f) / f + k->x0 * scale;
    double y = std::round(((H - ch * scale) / 2 - k->y0 * scale) * f) / f + k->y0 * scale;
    if (cr) {
        cairo_translate(cr, x, y);
        cairo_scale(cr, scale, scale);
        cairo_translate(cr, -k->x0, -k->y0);
    }
    if (left)
        *left = x;
    if (top)
        *top = y;
    return scale;
}

void picture(const keyboard_art *k, cairo_t *cr, cairo_surface_t *surface)
{
    if (!surface)
        return;
    cairo_save(cr);
    cairo_scale(cr, static_cast<double>(k->space_w) / k->picture_w, static_cast<double>(k->space_h) / k->picture_h);
    cairo_set_source_surface(cr, surface, 0, 0);
    cairo_paint(cr);
    cairo_restore(cr);
}

// the picture as fit() and picture() would draw it onto the widget, made once per size. drawn with the matrix the widget
// started with (base), so it lands pixel on pixel
cairo_surface_t *scaled_picture(const keyboard_art *k, GtkWidget *w, cairo_t *cr, cairo_surface_t *surface)
{
    const int W = gtk_widget_get_allocated_width(w), H = gtk_widget_get_allocated_height(w), f = gtk_widget_get_scale_factor(w);
    keyboard_art::scaled &c = k->scaled_cache[{w, surface}];
    const double scale = fit(k, w, nullptr);
    surface = sharp_surface(surface, w, scale * std::max(k->space_w / static_cast<double>(k->picture_w), k->space_h / static_cast<double>(k->picture_h)));
    const int from = cairo_image_surface_get_width(surface);
    if (c.surface && c.w == W && c.h == H && c.factor == f && c.from == from && c.x0 == k->x0 && c.y0 == k->y0 && c.x1 == k->x1 && c.y1 == k->y1)
        return c.surface;
    if (c.surface)
        cairo_surface_destroy(c.surface);
    c.surface = cairo_surface_create_similar_image(cairo_get_target(cr), CAIRO_FORMAT_ARGB32, std::max(1, W * f), std::max(1, H * f));
    cairo_surface_set_device_scale(c.surface, f, f);
    c.w = W, c.h = H, c.factor = f, c.from = from, c.x0 = k->x0, c.y0 = k->y0, c.x1 = k->x1, c.y1 = k->y1;
    cairo_t *pc = cairo_create(c.surface);
    fit(k, w, pc);
    picture(k, pc, surface);
    cairo_destroy(pc);
    return c.surface;
}

// paints a picture the way picture() does, out of the scaled one. cairo is in key table coordinates and stays there
void fast_picture(const keyboard_art *k, GtkWidget *w, cairo_t *cr, const cairo_matrix_t &base, cairo_surface_t *surface)
{
    if (!surface)
        return;
    cairo_surface_t *ready = scaled_picture(k, w, cr, surface);
    cairo_save(cr);
    cairo_set_matrix(cr, &base);
    cairo_set_source_surface(cr, ready, 0, 0);
    cairo_paint(cr);
    cairo_restore(cr);
}

// what is printed on one key, in the colour that is set as source. clipped to the key, out of the scaled prints
void fast_print(const keyboard_art *k, GtkWidget *w, cairo_t *cr, const cairo_matrix_t &base, cairo_surface_t *legends,
                const key_box &box)
{
    if (!legends)
        return;
    cairo_surface_t *ready = scaled_picture(k, w, cr, legends);
    cairo_save(cr);
    cairo_rectangle(cr, box.x, box.y, box.w, box.h);
    cairo_clip(cr);
    cairo_set_matrix(cr, &base);
    cairo_mask_surface(cr, ready, 0, 0);
    cairo_restore(cr);
}

// the light in the plate of a board that is lit all over. light = what a key shows as r g b a, false = dark. from left to right,
// at every step the average of the keys there, so the zones run into each other like behind the real plate
template <typename F> void plate_light(const keyboard_art *k, GtkWidget *w, cairo_t *cr, const cairo_matrix_t &base, double level, F light)
{
    double x0 = 1e9, x1 = 0;
    for (int i = 0; i < k->key_count; ++i) {
        x0 = std::min<double>(x0, k->keys[i].x);
        x1 = std::max<double>(x1, k->keys[i].x + k->keys[i].w);
    }
    if (x1 <= x0)
        return;
    cairo_pattern_t *across = cairo_pattern_create_linear(x0, 0, x1, 0);
    constexpr int STEPS = 48;
    for (int n = 0; n <= STEPS; ++n) {
        const double x = x0 + (x1 - x0) * n / STEPS;
        double sum[3] = {}, keys = 0;
        for (int i = 0; i < k->key_count; ++i) {
            const rockcat_key &key = k->keys[i];
            rockcat_color c{};
            if (x < key.x - 3 || x > key.x + key.w + 3)
                continue;
            ++keys;
            if (!light(key, &c))
                continue;
            sum[0] += c.r * c.a / 65025.0;
            sum[1] += c.g * c.a / 65025.0;
            sum[2] += c.b * c.a / 65025.0;
        }
        if (keys < 1)
            continue; // a gap between two blocks of keys, the steps next to it meet in there
        // the hue at full and how bright it is as how much of it, like the light under the keys
        const double top = std::max({sum[0], sum[1], sum[2]}) / keys;
        if (top > 0)
            cairo_pattern_add_color_stop_rgba(across, n / static_cast<double>(STEPS), sum[0] / keys / top, sum[1] / keys / top, sum[2] / keys / top, 0.8 * level * top);
        else
            cairo_pattern_add_color_stop_rgba(across, n / static_cast<double>(STEPS), 0, 0, 0, 0);
    }
    cairo_surface_t *ready = scaled_picture(k, w, cr, k->plate);
    cairo_save(cr);
    cairo_set_source(cr, across);
    cairo_set_matrix(cr, &base);
    // ROCCATs plates have the prints already on them. the white one gets tinted, its black prints stay black. on the dark one
    // (Magma Mini) the light comes on top
    if (!k->plate_over)
        cairo_set_operator(cr, k->plate_dark ? CAIRO_OPERATOR_SCREEN : CAIRO_OPERATOR_MULTIPLY);
    cairo_mask_surface(cr, ready, 0, 0);
    cairo_restore(cr);
    cairo_pattern_destroy(across);
    fast_picture(k, w, cr, base, k->plate_over);
}

// a spot on the widget in the coordinates of the key table
void to_keys(const keyboard_art *k, GtkWidget *w, double px, double py, double *x, double *y)
{
    double left = 0, top = 0, scale = fit(k, w, nullptr, &left, &top);
    *x = (px - left) / scale + k->x0;
    *y = (py - top) / scale + k->y0;
}

const rockcat_key *key_at(app_state *s, GtkWidget *w, double px, double py)
{
    const keyboard_art *k = s->kb;
    double x = 0, y = 0;
    to_keys(k, w, px, py, &x, &y);
    for (int i = 0; i < k->key_count; ++i) {
        const rockcat_key &key = k->keys[i];
        if (!(x >= key.x && x < key.x + key.w && y >= key.y && y < key.y + key.h))
            continue;
        // a key with an outline only counts inside it: the box of an ISO enter covers the notch the key next to it sits in
        int xy[24];
        const int n = std::min(rockcat_keyboard_key_outline(s->caps, k->region, key.name, xy, 12), 12);
        bool inside = n < 3;
        for (int a = 0, b = n - 1; a < n; b = a++)
            if ((xy[2 * a + 1] > y) != (xy[2 * b + 1] > y) &&
                x < xy[2 * a] + (y - xy[2 * a + 1]) * (xy[2 * b] - xy[2 * a]) / static_cast<double>(xy[2 * b + 1] - xy[2 * a + 1]))
                inside = !inside;
        if (inside)
            return &key;
    }
    return nullptr;
}


// which light a key has: its own, or the one it sits on where there are a few big ones. -1 = none
int light_of(const app_state *s, const rockcat_key &key)
{
    // (one light for the whole board: every key counts as one of its own on the picture)
    return s->caps->led_count == 0 ? key.led : rockcat_keyboard_key_light(s->caps, &key);
}

bool has_light(const app_state *s, const rockcat_key &key)
{
    const int led = light_of(s, key);
    return led >= 0 && led < s->caps->led_count;
}

// the outline of one of the big lights, with that much more around it. false = it has none (the keys) or is no such light
bool zone_points(const app_state *s, int led, std::vector<double> *xy)
{
    int raw[16];
    const int n = std::min(rockcat_keyboard_light_outline(s->caps, led, raw, 8), 8);
    if (n < 3)
        return false;
    xy->assign(raw, raw + 2 * n);
    return true;
}

// the big light next to the keys at that spot (key table coordinates), -1 = none. they are narrow, so close by counts too
int zone_at(const app_state *s, double x0, double y0, double x1, double y1, double reach)
{
    std::vector<double> xy;
    for (int led = 0; light_zones(s) && led < s->caps->led_count; ++led) {
        if (!zone_points(s, led, &xy))
            continue;
        double left = 1e9, top = 1e9, right = -1e9, bottom = -1e9;
        for (size_t i = 0; i < xy.size(); i += 2) {
            left = std::min(left, xy[i]);
            right = std::max(right, xy[i]);
            top = std::min(top, xy[i + 1]);
            bottom = std::max(bottom, xy[i + 1]);
        }
        if (x1 >= left - reach && x0 <= right + reach && y1 >= top - 4 && y0 <= bottom + 4)
            return led;
    }
    return -1;
}

void zone_path(cairo_t *cr, const std::vector<double> &xy)
{
    cairo_new_path(cr);
    for (size_t i = 0; i < xy.size(); i += 2)
        cairo_line_to(cr, xy[i], xy[i + 1]);
    cairo_close_path(cr);
}

// the light at a spot on the widget, by key or by big light. -1 = nothing there
int light_at(app_state *s, GtkWidget *w, double px, double py, const char **name = nullptr)
{
    const rockcat_key *key = key_at(s, w, px, py);
    int led = key && has_light(s, *key) ? light_of(s, *key) : -1;
    if (led < 0) {
        double x = 0, y = 0;
        to_keys(s->kb, w, px, py, &x, &y);
        led = zone_at(s, x, y, x, y, 16);
    }
    if (name)
        *name = light_zones(s) ? (led >= 0 ? rockcat_led_label(s->caps, led) : nullptr) : key ? key->name : nullptr;
    return led;
}

int picked_count(const keyboard_art *k)
{
    return static_cast<int>(std::count(k->picked.begin(), k->picked.end(), 1));
}

void say_picked(app_state *s)
{
    if (!s->kb_hint)
        return;
    if (s->caps && s->caps->led_count == 0) {
        gtk_label_set_text(GTK_LABEL(s->kb_hint), "One light for the whole board. The picture shows what effect and brightness do to it");
        return;
    }
    int n = picked_count(s->kb);
    char text[160];
    if (light_zones(s)) {
        std::string names;
        for (size_t i = 0; i < s->kb->picked.size(); ++i)
            if (s->kb->picked[i])
                names += (names.empty() ? "" : ", ") + std::string(rockcat_led_label(s->caps, static_cast<int>(i)));
        if (n == 0)
            std::snprintf(text, sizeof text, rockcat_keyboard_light_strips(s->caps)
                                                 ? "Nothing picked: a colour goes onto all lights. Click a key to pick the strip it sits on."
                                                 : "Nothing picked: a colour goes onto all lights. Click the keys or a light on the sides to pick it.");
        else
            std::snprintf(text, sizeof text, "Picked: %s", names.c_str());
    } else if (n == 0)
        std::snprintf(text, sizeof text, "No key picked: a colour goes onto all keys. Click keys to pick them, drag over several, or hold shift and drag a box.");
    else
        std::snprintf(text, sizeof text, "%d key%s picked: a colour goes onto %s.", n, n == 1 ? "" : "s", n == 1 ? "it" : "them");
    gtk_label_set_text(GTK_LABEL(s->kb_hint), text);
}

} // namespace

keyboard_art *keyboard_load(app_state *s)
{
    int ids[16];
    int n = rockcat_keyboard_regions(s->caps, ids, 16);
    if (n <= 0)
        return nullptr;
    auto *k = new keyboard_art;
    k->regions.assign(ids, ids + std::min(n, 16));
    rockcat_keyboard_size(s->caps, &k->space_w, &k->space_h);
    int pid = s->info.product_id;
    int box[4] = {0, 0, 0, 0};
    k->body = load(pid, "body", box);
    k->body_us = load(pid, "body-us");
    k->plate = load(pid, "plate");
    k->plate_over = load(pid, "plate-over");
    k->plate_dark = dark_plate(k->body, k->plate);
    k->caps[0] = load(pid, "keycaps-eu");
    k->legends[0] = load(pid, "legends-eu");
    k->caps[1] = load(pid, "keycaps-us");
    k->legends[1] = load(pid, "legends-us");
    cairo_surface_t *any = k->body ? k->body : k->caps[0];
    k->picture_w = any ? cairo_image_surface_get_width(any) : k->space_w;
    k->picture_h = any ? cairo_image_surface_get_height(any) : k->space_h;
    if (k->body && box[2] > box[0])
        for (int i = 0; i < 4; ++i)
            k->board[i] = box[i] * static_cast<double>(i % 2 ? k->space_h : k->space_w) / (i % 2 ? k->picture_h : k->picture_w);
    k->picked.assign(static_cast<size_t>(std::max(s->caps->led_count, 1)), 0);
    s->kb = k;
    // every keyboard on the desk this was written at is swiss, which is the german board with other prints. so DE first
    int region = k->regions[0];
    for (int id : k->regions)
        if (id == 1)
            region = id;
    pick_region(s, region);
    return k;
}

void keyboard_free(keyboard_art *k)
{
    if (!k)
        return;
    for (cairo_surface_t *surface : {k->body, k->body_us, k->plate, k->plate_over, k->caps[0], k->caps[1], k->legends[0], k->legends[1]})
        if (surface)
            cairo_surface_destroy(surface);
    for (auto &c : k->scaled_cache)
        if (c.second.surface)
            cairo_surface_destroy(c.second.surface);
    delete k;
}

gboolean on_draw_keyboard(GtkWidget *w, cairo_t *cr, gpointer data)
{
    auto *s = static_cast<app_state *>(data);
    const keyboard_art *k = s->kb;
    if (!k || !s->profile)
        return FALSE;
    cairo_matrix_t base;
    cairo_get_matrix(cr, &base);
    fit(k, w, cr);
    const int set = k->region == 0 ? 1 : 0;
    // one light for the whole board (Sova membrane, MK Glow): every key on the picture is a "led" of its own here and they
    // all show the same, so the board still looks like what it does
    const bool whole = s->caps->led_count == 0;
    int leds = s->caps->led_count;
    if (whole)
        for (int i = 0; i < k->key_count; ++i)
            leds = std::max(leds, k->keys[i].led + 1);
    // (a board with a few big lights: the keys show the one they sit on)
    const bool zones = light_zones(s);
    auto lamp = [s](const rockcat_key &key) { return light_of(s, key); };

    // what every key shows right now. the library knows how blinking, breathing and heartbeat go, anything else stands still
    std::vector<rockcat_color> frame(static_cast<size_t>(leds), rockcat_color{255, 0, 0, 0});
    std::vector<char> on(static_cast<size_t>(leds), 0);
    int effect = s->effect ? static_cast<int>(current_effect(s)) : static_cast<int>(ROCKCAT_EFFECT_FULLY_LIT);
    bool moving = effect == ROCKCAT_EFFECT_BLINKING || effect == ROCKCAT_EFFECT_BREATHING || effect == ROCKCAT_EFFECT_HEARTBEAT;
    if (whole) {
        // our own drawing of the firmware effects, the rhythm is a guess. a board without any light setting (Ryos MK, TKL)
        // has no light at all and stays dark
        const double t = s->preview_t;
        double f = has_setting(s, ROCKCAT_SET_BRIGHTNESS) || has_setting(s, ROCKCAT_SET_EFFECT) ? 1 : 0;
        switch (effect) {
        case ROCKCAT_EFFECT_OFF:       f = 0; break;
        case ROCKCAT_EFFECT_BLINKING:  f *= std::fmod(t, 1.0) < 0.5; break;
        case ROCKCAT_EFFECT_BREATHING: f *= 0.5 - 0.5 * std::cos(2 * M_PI * t / 3); break;
        case ROCKCAT_EFFECT_HEARTBEAT: {
            double p = std::fmod(t, 1.4);
            f *= std::max(std::exp(-std::pow((p - 0.15) / 0.07, 2)), 0.7 * std::exp(-std::pow((p - 0.42) / 0.07, 2)));
            break;
        }
        case ROCKCAT_EFFECT_IMPULSE:   f *= std::exp(-3 * std::fmod(t, 1.5)); break;
        default:                       break;
        }
        const rockcat_color glow{static_cast<uint8_t>(255 * f), 0x20, 0x60, 0xff};
        for (int i = 0; i < leds; ++i) {
            frame[static_cast<size_t>(i)] = glow;
            on[static_cast<size_t>(i)] = glow.a > 6;
        }
    } else if (rockcat_profile *p = preview_profile(s)) {
        rockcat_profile_set_int(p, ROCKCAT_SET_BRIGHTNESS, 255);
        rockcat_profile_render(p, effect == ROCKCAT_EFFECT_OFF ? effect : moving ? effect : static_cast<int>(ROCKCAT_EFFECT_FULLY_LIT),
                               s->preview_t, 0.0, frame.data(), leds);
        rockcat_profile_free(p);
    }
    for (int i = 0; i < leds && !whole; ++i) {
        int en = 0;
        rockcat_profile_get_led(s->profile, i, nullptr, &en);
        on[static_cast<size_t>(i)] = en && (frame[static_cast<size_t>(i)].r || frame[static_cast<size_t>(i)].g || frame[static_cast<size_t>(i)].b);
    }
    // an effect with a colour of its own (Suora FX): the board in that colour, or a rainbow where it goes through all of them.
    // how the light moves is left to the keyboard
    if (s->effect_color && !whole && effect != ROCKCAT_EFFECT_FULLY_LIT) {
        rockcat_color one{255, 255, 255, 255};
        const int which = combo_type(s->effect_color);
        rockcat_effect_color(which, &one);
        const bool rainbow = which == ROCKCAT_EFFECT_COLORS - 1 || !rockcat_effect_takes(s->caps, effect, ROCKCAT_SET_EFFECT_COLOR);
        for (int i = 0; i < k->key_count; ++i) {
            const int led = lamp(k->keys[i]);
            if (led < 0 || led >= leds)
                continue;
            if (rainbow) {
                GdkRGBA rgb{0, 0, 0, 1};
                gtk_hsv_to_rgb(std::min(1.0, k->keys[i].x / static_cast<double>(k->space_w)), 1, 1, &rgb.red, &rgb.green, &rgb.blue);
                one = rockcat_color{255, static_cast<uint8_t>(rgb.red * 255), static_cast<uint8_t>(rgb.green * 255), static_cast<uint8_t>(rgb.blue * 255)};
            }
            frame[static_cast<size_t>(led)] = one;
            on[static_cast<size_t>(led)] = 1;
        }
    }
    // the colour wave of the keyboard itself: a rainbow over the whole board, none of the stored colours in it. measured on a
    // Magma: it goes from right to left, once around in 12 s at the slowest speed and in 1.6 s at
    // the fastest. that the ones in between are even steps is a guess
    const bool wave = effect == ROCKCAT_EFFECT_COLORWAVE && !whole;
    if (wave) {
        const double slow = 1 / 12.0, fast = 1 / 1.6;
        double pace = (slow + fast) / 2; // rounds a second
        if (s->speed && s->caps->effect_speed_max > s->caps->effect_speed_min)
            pace = slow + (fast - slow) * (gtk_range_get_value(GTK_RANGE(s->speed)) - s->caps->effect_speed_min) / (s->caps->effect_speed_max - s->caps->effect_speed_min);
        for (int i = 0; i < k->key_count; ++i) {
            const int led = lamp(k->keys[i]);
            if (led < 0 || led >= leds)
                continue;
            const double h = (k->keys[i].x + k->keys[i].w / 2.0) / k->space_w + s->preview_t * pace;
            GdkRGBA rgb{0, 0, 0, 1};
            gtk_hsv_to_rgb(h - std::floor(h), 1, 1, &rgb.red, &rgb.green, &rgb.blue);
            frame[static_cast<size_t>(led)] = rockcat_color{255, static_cast<uint8_t>(rgb.red * 255), static_cast<uint8_t>(rgb.green * 255), static_cast<uint8_t>(rgb.blue * 255)};
            on[static_cast<size_t>(led)] = 1;
        }
    }
    // colour flow: the keyboard wanders through the colours in place of its own, how bright they are follows the effect.
    // the speed is a guess
    if (const int way = s->flow_way && !engine_draws(s) ? combo_type(s->flow_way) : 0; way > 0 && effect != ROCKCAT_EFFECT_OFF)
        for (int i = 0; i < leds; ++i) {
            rockcat_color &c = frame[static_cast<size_t>(i)];
            rockcat_color own{};
            rockcat_profile_get_led(s->profile, i, &own, nullptr);
            const double full = std::max({own.r, own.g, own.b}) / 255.0, now = std::max({c.r, c.g, c.b}) / 255.0;
            std::vector<double> xy;
            double x = 0.5, y = 0.5;
            if (zone_points(s, i, &xy)) {
                x = xy[0] < k->space_w / 2.0 ? 0 : 1;
                y = xy[1] < 145 ? 0 : 1;
            }
            const double shift = way == ROCKCAT_FLOW_UP ? y : way == ROCKCAT_FLOW_DOWN ? -y : way == ROCKCAT_FLOW_LEFT ? x : way == ROCKCAT_FLOW_RIGHT ? -x : 0;
            double h = s->preview_t * 0.12 + shift * 0.3;
            GdkRGBA rgb{0, 0, 0, 1};
            gtk_hsv_to_rgb(h - std::floor(h), 1, 1, &rgb.red, &rgb.green, &rgb.blue);
            const double f = full > 0 ? std::min(1.0, now / full) : 1;
            c = rockcat_color{255, static_cast<uint8_t>(rgb.red * f * 255), static_cast<uint8_t>(rgb.green * f * 255), static_cast<uint8_t>(rgb.blue * f * 255)};
            on[static_cast<size_t>(i)] = f > 0.02;
        }
    // an effect the engine draws: when the profile showing is the one thats active, the picture simply shows what the
    // engine is sending to the keyboard right now. for another profile (or before APPLY) it stays the plain colours
    if (!whole && engine_draws(s)) {
        rockcat_engine_status st{};
        rockcat_engine *engine = keyboard_engine(s);
        if (engine)
            rockcat_engine_get_status(engine, &st);
        if (engine && st.rendering && st.profile == s->edit_profile && st.effect == effect &&
            rockcat_engine_get_frame(engine, frame.data(), leds) == leds)
            for (int i = 0; i < leds; ++i)
                on[static_cast<size_t>(i)] = frame[static_cast<size_t>(i)].r || frame[static_cast<size_t>(i)].g || frame[static_cast<size_t>(i)].b;
    }
    // the Easy-Shift layer: just its colours, standing still
    if (s->kb_layer == 1 && !whole) {
        for (int i = 0; i < leds && i < static_cast<int>(s->es_colors.size()); ++i) {
            const rockcat_color &c = s->es_colors[static_cast<size_t>(i)];
            frame[static_cast<size_t>(i)] = rockcat_color{255, c.r, c.g, c.b};
            on[static_cast<size_t>(i)] = c.a != 0;
        }
    }
    // several keys on one light (Magma): the picture shows what the light does and not what every key would like to
    if (!whole) {
        for (int i = 0; i < leds; ++i)
            if (!on[static_cast<size_t>(i)])
                frame[static_cast<size_t>(i)].a = 0;
        const std::vector<rockcat_color> own = frame;
        rockcat_keyboard_share_lights(s->caps, frame.data(), leds);
        for (int i = 0; i < leds; ++i) {
            const rockcat_color &c = frame[static_cast<size_t>(i)], &o = own[static_cast<size_t>(i)];
            if (c.a != o.a || c.r != o.r || c.g != o.g || c.b != o.b)
                on[static_cast<size_t>(i)] = c.r || c.g || c.b;
        }
        // the average of a piece of rainbow is pale, a zone in a wave has one clean colour
        for (int i = 0; wave && s->kb_layer != 1 && i < leds; ++i) {
            rockcat_color &c = frame[static_cast<size_t>(i)];
            const int low = std::min({c.r, c.g, c.b}), high = std::max({c.r, c.g, c.b});
            if (high > low)
                c = rockcat_color{c.a, static_cast<uint8_t>((c.r - low) * 255 / (high - low)), static_cast<uint8_t>((c.g - low) * 255 / (high - low)),
                                  static_cast<uint8_t>((c.b - low) * 255 / (high - low))};
        }
    }
    // the brightness of the board dims everything alike. never all the way down, a black picture tells nobody anything
    double level = s->brightness ? 0.25 + 0.75 * gtk_range_get_value(GTK_RANGE(s->brightness)) / 255.0 : 1;

    // the idle preview: for a few seconds the picture does what the keyboard would do when nobody touches it.
    // our own drawing of it, how the firmware really times these nobody measured
    if (s->idle_preview_t0 >= 0 && s->idle_style && s->kb_layer == 0) {
        const double t = s->preview_t - s->idle_preview_t0;
        const int style = combo_type(s->idle_style);
        const double low = s->idle_brightness ? gtk_range_get_value(GTK_RANGE(s->idle_brightness)) / 255.0 : 0;
        for (int i = 0; i < leds; ++i) {
            // every key gets a number between 0 and 1 that is its own and looks random
            double own = std::fmod(std::sin(i * 12.9898) * 43758.5453, 1.0);
            own = own < 0 ? own + 1 : own;
            double f = 1;
            if (style == ROCKCAT_IDLE_STARLIT_SKY) {
                // dark, and now and then a key lights up and fades
                double phase = std::fmod(t * (0.25 + 0.2 * own) + own * 7, 1.0);
                f = phase < 0.25 ? std::sin(phase / 0.25 * M_PI) : 0;
                f *= std::min(1.0, t);
                f = std::max(f, 1 - std::min(1.0, t * 2));
            } else if (style == ROCKCAT_IDLE_FALL_ASLEEP) {
                // the keys go out one after the other
                f = 1 - std::min(1.0, std::max(0.0, (t - own * 3.5) * 2.5));
            } else {
                // everything goes down to the idle brightness together
                f = 1 - (1 - low) * std::min(1.0, t / 1.2);
            }
            rockcat_color &c = frame[static_cast<size_t>(i)];
            c.a = static_cast<uint8_t>(c.a * std::max(0.0, std::min(1.0, f)));
            if (c.a < 6)
                on[static_cast<size_t>(i)] = 0;
        }
    }

    fast_picture(k, w, cr, base, set == 1 && k->body_us ? k->body_us : k->body);
    if (k->plate)
        plate_light(k, w, cr, base, level, [&](const rockcat_key &key, rockcat_color *c) {
            const int led = lamp(key);
            if (led < 0 || led >= leds || !on[static_cast<size_t>(led)])
                return false;
            *c = frame[static_cast<size_t>(led)];
            return true;
        });
    // light under the keys (not on a plate, the edge around them would stop hard where a zone ends)
    for (int i = 0; i < k->key_count && !k->plate; ++i) {
        const rockcat_key &key = k->keys[i];
        if (!(lamp(key) >= 0 && lamp(key) < leds) || !on[static_cast<size_t>(lamp(key))])
            continue;
        // light adds up: the hue of the key at full, as strong as the key is bright. a key fading out fades into the
        // picture this way, a dark colour painted over it would make it darker than an unlit key and flicker at the edge
        const rockcat_color &c = frame[static_cast<size_t>(lamp(key))];
        const double top = std::max({c.r, c.g, c.b});
        if (top <= 0)
            continue;
        cairo_set_source_rgba(cr, c.r / top, c.g / top, c.b / top, 0.55 * level * top / 255.0 * c.a / 255.0);
        key_fill(cr, k->cap_at[static_cast<size_t>(i)], -1.5);
    }
    fast_picture(k, w, cr, base, k->caps[set]);
    // what is printed on the keys, each in the colour of its key. without ROCCATs pictures there is no print,
    // then the name of the key gets written on it
    for (int i = 0; i < k->key_count; ++i) {
        const rockcat_key &key = k->keys[i];
        bool lit = (lamp(key) >= 0 && lamp(key) < leds) && on[static_cast<size_t>(lamp(key))];
        double r = 0.33, g = 0.34, b = 0.36;
        if (lit) {
            // from the grey print of an unlit key to the colour of the key, by how bright the key is. without the grey
            // part a key just above off prints nearly black and the next frame grey again (the edge of a wave flickered)
            const rockcat_color &c = frame[static_cast<size_t>(lamp(key))];
            double a = level * c.a / 255.0;
            const double bright = std::max({c.r, c.g, c.b}) / 255.0 * c.a / 255.0;
            r = r * (1 - bright) + c.r / 255.0 * a;
            g = g * (1 - bright) + c.g / 255.0 * a;
            b = b * (1 - bright) + c.b / 255.0 * a;
        }
        cairo_set_source_rgb(cr, r, g, b);
        fast_print(k, w, cr, base, k->legends[set], k->cap_at[static_cast<size_t>(i)]);
    }
    // the big lights next to the keys: a bright core and a glow around it
    for (int led = 0; zones && led < leds; ++led) {
        std::vector<double> xy;
        if (!zone_points(s, led, &xy))
            continue;
        const rockcat_color &c = frame[static_cast<size_t>(led)];
        const double top = std::max({c.r, c.g, c.b});
        const double a = on[static_cast<size_t>(led)] && top > 0 ? level * top / 255.0 * c.a / 255.0 : 0;
        cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
        if (a > 0) {
            for (double wide : {26.0, 20.0, 14.0, 9.0, 5.0}) {
                zone_path(cr, xy);
                cairo_set_source_rgba(cr, c.r / top, c.g / top, c.b / top, 0.11 * a);
                cairo_set_line_width(cr, wide);
                cairo_stroke_preserve(cr);
                cairo_fill(cr);
            }
            zone_path(cr, xy);
            cairo_set_source_rgba(cr, c.r / top, c.g / top, c.b / top, 0.9 * a);
            cairo_fill(cr);
        }
        const bool picked = k->picked[static_cast<size_t>(led)];
        if (picked || s->kb_hover == led) {
            zone_path(cr, xy);
            cairo_set_line_width(cr, picked ? 1.8 : 1.2);
            cairo_set_source_rgba(cr, 1, 1, 1, picked ? 0.95 : 0.55);
            cairo_stroke(cr);
        }
    }
    // the keys that are picked, and the one under the pointer
    for (int i = 0; i < k->key_count; ++i) {
        const rockcat_key &key = k->keys[i];
        // (on a board with one light, leds runs up to the highest key number and picked has just the one entry)
        bool picked = lamp(key) >= 0 && lamp(key) < static_cast<int>(k->picked.size()) && k->picked[static_cast<size_t>(lamp(key))];
        bool hover = lamp(key) >= 0 && s->kb_hover == lamp(key);
        if (!picked && !hover)
            continue;
        key_path(cr, k->cap_at[static_cast<size_t>(i)], 0.75);
        if (picked) {
            cairo_set_source_rgba(cr, 1, 1, 1, 0.16);
            cairo_fill_preserve(cr);
        }
        cairo_set_line_width(cr, picked ? 1.6 : 1);
        cairo_set_source_rgba(cr, 1, 1, 1, picked ? 0.95 : 0.55);
        cairo_stroke(cr);
    }
    if (k->boxing) {
        cairo_rectangle(cr, std::min(k->box[0], k->box[2]), std::min(k->box[1], k->box[3]), std::fabs(k->box[2] - k->box[0]), std::fabs(k->box[3] - k->box[1]));
        cairo_set_source_rgba(cr, 0.32, 0.67, 0.87, 0.22);
        cairo_fill_preserve(cr);
        cairo_set_line_width(cr, 1);
        cairo_set_source_rgba(cr, 0.32, 0.67, 0.87, 0.95);
        cairo_stroke(cr);
    }
    return FALSE;
}

// the picture of the board is always as tall as its width says (and the page scrolls if that doesnt fit). that way the
// board has the same size on every page that shows it, whatever else sits above or next to it
static void on_board_allocate(GtkWidget *w, GdkRectangle *a, gpointer data)
{
    auto *s = static_cast<app_state *>(data);
    int want = static_cast<int>(a->width * keyboard_aspect(s) + 0.5), now = 0;
    gtk_widget_get_size_request(w, nullptr, &now);
    if (std::abs(want - now) <= 2)
        return;
    // the board getting taller can make the page grow a scrollbar, which makes the board narrower, so it gets shorter, the
    // scrollbar goes away, wider again, and round it goes (any hover or relayout kicks it off, it looked like an earthquake).
    // going straight back to the height it had a moment ago is that loop, so it stays where it is
    const int before = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(w), "rc-board-before"));
    const gint64 when = static_cast<gint64>(reinterpret_cast<intptr_t>(g_object_get_data(G_OBJECT(w), "rc-board-when")));
    const gint64 t = g_get_monotonic_time() / 1000;
    if (before && std::abs(want - before) <= 2 && t - when < 1000)
        return;
    g_object_set_data(G_OBJECT(w), "rc-board-before", GINT_TO_POINTER(now));
    g_object_set_data(G_OBJECT(w), "rc-board-when", reinterpret_cast<gpointer>(static_cast<intptr_t>(t)));
    gtk_widget_set_size_request(w, 480, want);
}

void keyboard_keep_shape(app_state *s, GtkWidget *w)
{
    gtk_widget_set_vexpand(w, FALSE);
    g_signal_connect(w, "size-allocate", G_CALLBACK(on_board_allocate), s);
}

// the board for other pages (key assignment): body, keycaps, and the prints in whatever colour print() says.
// leaves cairo in key table coordinates, so the caller can draw onto the keys
void keyboard_draw_board(app_state *s, GtkWidget *w, cairo_t *cr, const std::function<void(const rockcat_key &, double *)> &print)
{
    const keyboard_art *k = s->kb;
    if (!k)
        return;
    cairo_matrix_t base;
    cairo_get_matrix(cr, &base);
    fit(k, w, cr);
    const int set = k->region == 0 ? 1 : 0;
    fast_picture(k, w, cr, base, set == 1 && k->body_us ? k->body_us : k->body);
    fast_picture(k, w, cr, base, k->caps[set]);
    for (int i = 0; i < k->key_count; ++i) {
        const rockcat_key &key = k->keys[i];
        double rgb[3] = {0.7, 0.7, 0.72};
        print(key, rgb);
        cairo_set_source_rgb(cr, rgb[0], rgb[1], rgb[2]);
        fast_print(k, w, cr, base, k->legends[set], k->cap_at[static_cast<size_t>(i)]);
    }
}

const rockcat_key *keyboard_key_at(app_state *s, GtkWidget *w, double x, double y)
{
    return s->kb ? key_at(s, w, x, y) : nullptr;
}

int keyboard_region_shown(const app_state *s)
{
    return s->kb ? s->kb->region : 0;
}

int keyboard_key_count(app_state *s, const rockcat_key **keys)
{
    if (!s->kb)
        return 0;
    *keys = s->kb->keys;
    return s->kb->key_count;
}

key_box keyboard_cap(const app_state *s, int i)
{
    return s->kb && i >= 0 && i < s->kb->key_count ? s->kb->cap_at[static_cast<size_t>(i)] : key_box{};
}

double keyboard_aspect(app_state *s)
{
    return s->kb ? (s->kb->y1 - s->kb->y0) / (s->kb->x1 - s->kb->x0) : 0.4;
}

// while the effect moves the picture needs a clock
void update_keyboard_preview(app_state *s)
{
    if (!s->kb || !s->kb_view)
        return;
    int effect = s->effect ? static_cast<int>(current_effect(s)) : static_cast<int>(ROCKCAT_EFFECT_FULLY_LIT);
    bool moving = effect == ROCKCAT_EFFECT_BLINKING || effect == ROCKCAT_EFFECT_BREATHING || effect == ROCKCAT_EFFECT_HEARTBEAT ||
                  effect == ROCKCAT_EFFECT_IMPULSE || effect == ROCKCAT_EFFECT_COLORWAVE;
    moving = moving || s->idle_preview_t0 >= 0 || engine_draws(s) || (s->flow_way && combo_type(s->flow_way) > 0 && effect != ROCKCAT_EFFECT_OFF);
    if (moving && !s->preview_source)
        s->preview_source = g_timeout_add(40, preview_tick, s);
    else if (!moving && s->preview_source) {
        g_source_remove(s->preview_source);
        s->preview_source = 0;
    }
    gtk_widget_queue_draw(s->kb_view);
}

// what is picked while a box is being dragged: what was picked before, plus every key the box touches
static void box_pick(app_state *s)
{
    keyboard_art *k = s->kb;
    double x0 = std::min(k->box[0], k->box[2]), x1 = std::max(k->box[0], k->box[2]);
    double y0 = std::min(k->box[1], k->box[3]), y1 = std::max(k->box[1], k->box[3]);
    k->picked = k->before;
    for (int i = 0; i < k->key_count; ++i) {
        const rockcat_key &key = k->keys[i];
        if (has_light(s, key) && key.x < x1 && key.x + key.w > x0 && key.y < y1 && key.y + key.h > y0)
            k->picked[static_cast<size_t>(light_of(s, key))] = 1;
    }
    if (int led = zone_at(s, x0, y0, x1, y1, 0); led >= 0)
        k->picked[static_cast<size_t>(led)] = 1;
}

gboolean on_keyboard_press(GtkWidget *w, GdkEventButton *e, gpointer data)
{
    auto *s = static_cast<app_state *>(data);
    if (!s->kb || e->button != 1)
        return FALSE;
    if (e->state & GDK_SHIFT_MASK) {
        // shift held: a box gets dragged, and whatever it touches joins what is picked already
        keyboard_art *k = s->kb;
        k->boxing = true;
        k->before = k->picked;
        to_keys(k, w, e->x, e->y, &k->box[0], &k->box[1]);
        k->box[2] = k->box[0];
        k->box[3] = k->box[1];
        s->kb_drag = -1;
        box_pick(s);
        say_picked(s);
        gtk_widget_queue_draw(w);
        return TRUE;
    }
    const int led = light_at(s, w, e->x, e->y);
    if (led >= 0) {
        char &p = s->kb->picked[static_cast<size_t>(led)];
        p = !p;
        // dragging on from here does to the other keys what this click did to the first one
        s->kb_drag = p ? 1 : 0;
    } else {
        // a click next to the keys lets go of all of them
        std::fill(s->kb->picked.begin(), s->kb->picked.end(), 0);
        s->kb_drag = -1;
    }
    say_picked(s);
    gtk_widget_queue_draw(w);
    return TRUE;
}

gboolean on_keyboard_release(GtkWidget *w, GdkEventButton *, gpointer data)
{
    auto *s = static_cast<app_state *>(data);
    s->kb_drag = -1;
    if (s->kb && s->kb->boxing) {
        s->kb->boxing = false;
        gtk_widget_queue_draw(w);
    }
    return FALSE;
}

gboolean on_keyboard_motion(GtkWidget *w, GdkEventMotion *e, gpointer data)
{
    auto *s = static_cast<app_state *>(data);
    if (!s->kb)
        return FALSE;
    if (s->kb->boxing && (e->state & GDK_BUTTON1_MASK)) {
        to_keys(s->kb, w, e->x, e->y, &s->kb->box[2], &s->kb->box[3]);
        box_pick(s);
        say_picked(s);
        gtk_widget_queue_draw(w);
        return FALSE;
    }
    const char *name = nullptr;
    int hover = light_at(s, w, e->x, e->y, &name);
    bool changed = hover != s->kb_hover;
    s->kb_hover = hover;
    if (hover >= 0 && s->kb_drag >= 0 && (e->state & GDK_BUTTON1_MASK) && s->kb->picked[static_cast<size_t>(hover)] != s->kb_drag) {
        s->kb->picked[static_cast<size_t>(hover)] = static_cast<char>(s->kb_drag);
        changed = true;
        say_picked(s);
    }
    if (changed) {
        gtk_widget_set_tooltip_text(w, name);
        gtk_widget_queue_draw(w);
    }
    return FALSE;
}

gboolean on_keyboard_leave(GtkWidget *w, GdkEventCrossing *, gpointer data)
{
    auto *s = static_cast<app_state *>(data);
    if (s->kb_hover != -1) {
        s->kb_hover = -1;
        gtk_widget_queue_draw(w);
    }
    return FALSE;
}

// the picked keys, or all of them when none is picked
static std::vector<int> targets(app_state *s)
{
    std::vector<int> leds;
    bool any = picked_count(s->kb) > 0;
    for (int i = 0; i < s->caps->led_count; ++i)
        if (!any || s->kb->picked[static_cast<size_t>(i)])
            leds.push_back(i);
    return leds;
}

// a keyboard whose other effects bring their own colour (Suora FX) only shows the painted ones when fully lit
static void show_painted(app_state *s)
{
    if (s->effect_color && s->effect && current_effect(s) != ROCKCAT_EFFECT_FULLY_LIT)
        gtk_combo_box_set_active_id(GTK_COMBO_BOX(s->effect), std::to_string(ROCKCAT_EFFECT_FULLY_LIT).c_str());
}

// a colour goes into the profile right away (onto the picked keys), APPLY sends it to the keyboard
static void paint_picked(app_state *s, rockcat_color c)
{
    if (!s->kb || !s->profile || s->updating)
        return;
    if (s->kb_layer == 1) {
        for (int led : targets(s))
            if (led < static_cast<int>(s->es_colors.size()))
                s->es_colors[static_cast<size_t>(led)] = c;
        shift_layer_save(s);
        gtk_widget_queue_draw(s->kb_view);
        return;
    }
    for (int led : targets(s))
        rockcat_profile_set_led(s->profile, led, c, 1);
    show_painted(s);
    gtk_widget_queue_draw(s->kb_view);
    schedule_auto_apply(s);
}

void on_keyboard_colour(GtkColorButton *button, gpointer data)
{
    GdkRGBA rgba;
    gtk_color_chooser_get_rgba(GTK_COLOR_CHOOSER(button), &rgba);
    rockcat_color c = from_rgba(rgba);
    c.a = 255;
    paint_picked(static_cast<app_state *>(data), c);
}

// the LIGHT ON button of a one colour board. its blue, the only thing it can do. a board that dims every key on its
// own (Sova MK) takes how bright from the slider next to it: thats the alpha, the family makes its level of it
static void on_keyboard_light_on(GtkButton *button, gpointer data)
{
    GtkWidget *level = button ? static_cast<GtkWidget *>(g_object_get_data(G_OBJECT(button), "rc-level")) : nullptr;
    const int a = level ? static_cast<int>(gtk_range_get_value(GTK_RANGE(level)) * 255 / 100 + 0.5) : 255;
    paint_picked(static_cast<app_state *>(data), rockcat_color{static_cast<uint8_t>(std::max(1, a)), 0x20, 0x60, 0xff});
}

void on_keyboard_dark(GtkButton *, gpointer data)
{
    auto *s = static_cast<app_state *>(data);
    if (!s->kb || !s->profile)
        return;
    if (s->kb_layer == 1) {
        for (int led : targets(s))
            if (led < static_cast<int>(s->es_colors.size()))
                s->es_colors[static_cast<size_t>(led)].a = 0;
        shift_layer_save(s);
        gtk_widget_queue_draw(s->kb_view);
        return;
    }
    for (int led : targets(s)) {
        rockcat_color c{};
        rockcat_profile_get_led(s->profile, led, &c, nullptr);
        rockcat_profile_set_led(s->profile, led, c, 0);
    }
    show_painted(s);
    gtk_widget_queue_draw(s->kb_view);
    schedule_auto_apply(s);
}

void on_keyboard_pick_all(GtkButton *, gpointer data)
{
    auto *s = static_cast<app_state *>(data);
    if (!s->kb)
        return;
    // slots of the key matrix without a key cant be seen and dont count
    std::vector<char> every(s->kb->picked.size(), light_zones(s) ? 1 : 0);
    for (int i = 0; i < s->kb->key_count; ++i)
        if (has_light(s, s->kb->keys[i]))
            every[static_cast<size_t>(light_of(s, s->kb->keys[i]))] = 1;
    // all, or none if all are picked already
    bool all = true;
    for (size_t i = 0; i < every.size(); ++i)
        all = all && (!every[i] || s->kb->picked[i]);
    for (size_t i = 0; i < every.size(); ++i)
        s->kb->picked[i] = all ? 0 : every[i];
    say_picked(s);
    gtk_widget_queue_draw(s->kb_view);
}

// the button in the idle box: play what the keyboard does when nobody touches it, on the picture, for a few seconds
void on_idle_preview(GtkButton *, gpointer data)
{
    auto *s = static_cast<app_state *>(data);
    if (!s->kb_view)
        return;
    s->idle_preview_t0 = s->preview_t;
    update_keyboard_preview(s);
}

void on_keyboard_region(GtkComboBox *combo, gpointer data)
{
    auto *s = static_cast<app_state *>(data);
    const char *id = gtk_combo_box_get_active_id(combo);
    if (!s->kb || !id || s->updating)
        return;
    pick_region(s, std::atoi(id));
    // both pages that show the board have one of these, they say the same thing
    s->updating = true;
    for (GtkWidget *other : s->kb_regions)
        if (other != GTK_WIDGET(combo))
            gtk_combo_box_set_active_id(GTK_COMBO_BOX(other), id);
    s->updating = false;
    if (s->kb_view)
        gtk_widget_queue_draw(s->kb_view);
    keys_refresh(s);
}

// which shape of board: ISO with the tall enter key, ANSI with the wide one. thats the only difference that shows,
// which country is printed on the caps is the same picture for all ISO boards. the keyboard itself doesnt know or care
GtkWidget *keyboard_region_box(app_state *s)
{
    keyboard_art *k = s->kb;
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *region = gtk_combo_box_text_new();
    bool iso = false;
    for (int id : k->regions) {
        if (id != 0 && iso)
            continue;
        char text[8];
        std::snprintf(text, sizeof text, "%d", id);
        gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(region), text, id == 0 ? "ANSI" : "ISO");
        iso = iso || id != 0;
    }
    char now[8];
    std::snprintf(now, sizeof now, "%d", k->region);
    gtk_combo_box_set_active_id(GTK_COMBO_BOX(region), now);
    g_object_set_data(G_OBJECT(region), "rc-no-autoapply", GINT_TO_POINTER(1));
    g_signal_connect(region, "changed", G_CALLBACK(on_keyboard_region), s);
    s->kb_regions.push_back(region);
    gtk_box_pack_end(GTK_BOX(box), region, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(box), label("LAYOUT", "rc-hint"), FALSE, FALSE, 0);
    return box;
}

// the Easy-Shift layer of the profile being edited, out of the config (keys never set are dark)
void shift_layer_load(app_state *s)
{
    if (!s->caps || !is_keyboard(s))
        return;
    s->es_colors.assign(static_cast<size_t>(s->caps->led_count), rockcat_color{0, 0, 0, 0});
    s->es_on = 0;
    rockcat_shift_layer_get(s->info.product_id, static_cast<uint8_t>(s->edit_profile), &s->es_on, s->es_colors.data(), s->caps->led_count);
    if (s->es_enable) {
        bool busy = s->updating;
        s->updating = true;
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(s->es_enable), s->es_on != 0);
        s->updating = busy;
    }
    if (s->kb_view)
        gtk_widget_queue_draw(s->kb_view);
}

void shift_layer_save(app_state *s)
{
    rockcat_shift_layer_set(s->info.product_id, static_cast<uint8_t>(s->edit_profile), s->es_on, s->es_colors.data(),
                            static_cast<int>(s->es_colors.size()));
}

static void on_es_enable(GtkToggleButton *b, gpointer data)
{
    auto *s = static_cast<app_state *>(data);
    if (s->updating)
        return;
    s->es_on = gtk_toggle_button_get_active(b);
    shift_layer_save(s);
}

static void on_kb_layer(GtkToggleButton *b, gpointer data)
{
    auto *s = static_cast<app_state *>(data);
    if (s->updating)
        return;
    int layer = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(b), "layer"));
    GtkWidget *other = static_cast<GtkWidget *>(g_object_get_data(G_OBJECT(b), "other"));
    if (!gtk_toggle_button_get_active(b)) {
        // one of the two is always down
        if (layer == s->kb_layer) {
            s->updating = true;
            gtk_toggle_button_set_active(b, TRUE);
            s->updating = false;
        }
        return;
    }
    s->kb_layer = layer;
    s->updating = true;
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(other), FALSE);
    s->updating = false;
    // a layer nobody painted yet starts as a copy of the profile colours, nicer than a black board to start from
    if (layer == 1 && std::none_of(s->es_colors.begin(), s->es_colors.end(), [](const rockcat_color &c) { return c.a != 0; }))
        for (int i = 0; i < static_cast<int>(s->es_colors.size()); ++i) {
            rockcat_color c{};
            int en = 0;
            rockcat_profile_get_led(s->profile, i, &c, &en);
            s->es_colors[static_cast<size_t>(i)] = en ? rockcat_color{255, c.r, c.g, c.b} : rockcat_color{0, 0, 0, 0};
        }
    gtk_widget_set_visible(s->es_row, layer == 1);
    if (s->kb_paint && !s->kb_paintable)
        gtk_widget_set_visible(s->kb_paint, layer == 1);
    show_es_options(s);
    update_keyboard_preview(s);
}

// the picture with what belongs to it: which layout, pick all, the colour, lights off
GtkWidget *build_keyboard_view(app_state *s)
{
    keyboard_art *k = s->kb;
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    s->kb_view = gtk_drawing_area_new();
    double aspect = (k->y1 - k->y0) / (k->x1 - k->x0);
    gtk_widget_set_size_request(s->kb_view, 480, static_cast<int>(480 * aspect));
    gtk_widget_add_events(s->kb_view, GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK | GDK_POINTER_MOTION_MASK | GDK_LEAVE_NOTIFY_MASK);
    g_signal_connect(s->kb_view, "draw", G_CALLBACK(on_draw_keyboard), s);
    g_signal_connect(s->kb_view, "button-press-event", G_CALLBACK(on_keyboard_press), s);
    g_signal_connect(s->kb_view, "button-release-event", G_CALLBACK(on_keyboard_release), s);
    g_signal_connect(s->kb_view, "motion-notify-event", G_CALLBACK(on_keyboard_motion), s);
    g_signal_connect(s->kb_view, "leave-notify-event", G_CALLBACK(on_keyboard_leave), s);
    // second row: the hint on the left and the layout on the right, the way the key assignment page has its row
    GtkWidget *bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    // the paint buttons sit up in the first row, right aligned next to the layer switch (same place as nothing on the
    // key page, so both pages keep the board at the same spot)
    GtkWidget *paint = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    s->kb_paint = paint;
    // can the profile keep a light per key? asked on a copy, so nothing in the real one changes
    s->kb_paintable = true;
    if (s->caps->led_count > 0 && s->profile)
        if (rockcat_profile *probe = rockcat_profile_clone(s->profile)) {
            rockcat_color c{};
            int en = 0;
            rockcat_profile_get_led(probe, 0, &c, &en);
            s->kb_paintable = rockcat_profile_set_led(probe, 0, c, en) != ROCKCAT_ERR_UNSUPPORTED;
            rockcat_profile_free(probe);
        }
    // a board with one light for everything has no keys to paint, it just gets the picture (and the layout to show it in)
    if (s->caps->led_count > 0) {
        if (one_colour(s)) {
            // blue or nothing, so a picker would only lie. one button to light keys and the one next to it to put them out
            GtkWidget *on = gtk_button_new_with_label("LIGHT ON");
            gtk_widget_set_tooltip_text(on, "Switch the light of the picked keys on (all keys if none is picked). This board only does blue");
            g_signal_connect(on, "clicked", G_CALLBACK(on_keyboard_light_on), s);
            gtk_box_pack_start(GTK_BOX(paint), on, FALSE, FALSE, 0);
            // every key its own brightness (Sova MK): how bright LIGHT ON makes them, moving it sets the picked keys
            if (s->caps->features & ROCKCAT_HAS_LED_BRIGHTNESS) {
                GtkWidget *level = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, 1, 100, 1);
                gtk_range_set_value(GTK_RANGE(level), 100);
                gtk_scale_set_value_pos(GTK_SCALE(level), GTK_POS_RIGHT);
                gtk_widget_set_size_request(level, 140, -1);
                gtk_widget_set_tooltip_text(level, "How bright the picked keys are (all keys if none is picked). This board has no colours, "
                                                   "only a brightness for every key");
                g_object_set_data(G_OBJECT(on), "rc-level", level);
                // (paint_picked asks for the write itself)
                g_object_set_data(G_OBJECT(level), "rc-no-autoapply", GINT_TO_POINTER(1));
                g_signal_connect(level, "value-changed", G_CALLBACK(+[](GtkRange *, gpointer b) {
                                     on_keyboard_light_on(GTK_BUTTON(b), g_object_get_data(G_OBJECT(b), "rc-app"));
                                 }), on);
                g_object_set_data(G_OBJECT(on), "rc-app", s);
                gtk_box_pack_start(GTK_BOX(paint), label("BRIGHTNESS"), FALSE, FALSE, 0);
                gtk_box_pack_start(GTK_BOX(paint), level, FALSE, FALSE, 0);
            }
        } else {
            s->all_color = gtk_color_button_new();
            add_class(s->all_color, "rc-swatch");
            gtk_widget_set_tooltip_text(s->all_color, light_zones(s) ? "Colour for the picked lights (all of them if none is picked)" : "Colour for the picked keys (all keys if none is picked)");
            g_signal_connect(s->all_color, "color-set", G_CALLBACK(on_keyboard_colour), s);
            gtk_box_pack_start(GTK_BOX(paint), label("COLOUR"), FALSE, FALSE, 0);
            gtk_box_pack_start(GTK_BOX(paint), s->all_color, FALSE, FALSE, 0);
        }
        GtkWidget *dark = gtk_button_new_with_label("LIGHT OFF");
        gtk_widget_set_tooltip_text(dark, light_zones(s) ? "Switch the picked lights off (all of them if none is picked)" : "Switch the light of the picked keys off (all keys if none is picked)");
        g_signal_connect(dark, "clicked", G_CALLBACK(on_keyboard_dark), s);
        gtk_box_pack_start(GTK_BOX(paint), dark, FALSE, FALSE, 0);
        GtkWidget *all = gtk_button_new_with_label("PICK ALL / NONE");
        g_signal_connect(all, "clicked", G_CALLBACK(on_keyboard_pick_all), s);
        gtk_box_pack_start(GTK_BOX(paint), all, FALSE, FALSE, 0);
    }
    s->kb_hint = label("", "rc-hint");
    // always one line, cut short in a narrow window. a wrapping hint changed its height whenever the text did (picking keys
    // with shift held flips it between the long and the short one), the page got and lost its scrollbar, the board got
    // narrower and wider with it and the whole thing shook
    gtk_label_set_ellipsize(GTK_LABEL(s->kb_hint), PANGO_ELLIPSIZE_END);
    gtk_label_set_max_width_chars(GTK_LABEL(s->kb_hint), 90);
    gtk_box_pack_start(GTK_BOX(bar), s->kb_hint, TRUE, TRUE, 0);
    gtk_box_pack_end(GTK_BOX(bar), keyboard_region_box(s), FALSE, FALSE, 0);
    // which colours are being painted: the profile ones, or the ones that show while Easy-Shift is held
    GtkWidget *layers = nullptr;
    // (a board with one backlight, the Sova membrane, takes frames too but has no keys to paint for Easy-Shift)
    // (and one that doesnt tell about its keys cant say when Easy-Shift goes down)
    if ((s->caps->features & ROCKCAT_HAS_DIRECT_LIGHT) && s->caps->led_count > 0 && rockcat_keyboard_tells_keys(s->caps)) {
        layers = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
        add_class(layers, "linked");
        GtkWidget *a = gtk_toggle_button_new_with_label("NORMAL"), *b = gtk_toggle_button_new_with_label("WITH EASY-SHIFT HELD");
        g_object_set_data(G_OBJECT(a), "layer", GINT_TO_POINTER(0));
        g_object_set_data(G_OBJECT(b), "layer", GINT_TO_POINTER(1));
        g_object_set_data(G_OBJECT(a), "other", b);
        g_object_set_data(G_OBJECT(b), "other", a);
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a), TRUE);
        for (GtkWidget *w : {a, b}) {
            g_object_set_data(G_OBJECT(w), "rc-no-autoapply", GINT_TO_POINTER(1));
            g_signal_connect(w, "toggled", G_CALLBACK(on_kb_layer), s);
            gtk_box_pack_start(GTK_BOX(layers), w, FALSE, FALSE, 0);
        }
        // (in the same row as the switch, a row of its own would push the board down whenever it shows)
        s->es_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        gtk_widget_set_margin_start(s->es_row, 12);
        s->es_enable = gtk_check_button_new_with_label("Light the keys up like this while Easy-Shift is held");
        gtk_widget_set_tooltip_text(s->es_enable, "Drawn by rockcat while it runs. Saved at once, the keyboard itself never hears of it");
        g_object_set_data(G_OBJECT(s->es_enable), "rc-no-autoapply", GINT_TO_POINTER(1));
        g_signal_connect(s->es_enable, "toggled", G_CALLBACK(on_es_enable), s);
        gtk_box_pack_start(GTK_BOX(s->es_row), s->es_enable, FALSE, FALSE, 0);
        gtk_widget_set_no_show_all(s->es_row, TRUE);
        gtk_widget_show(s->es_enable);
    }
    // the buttons first and the picture under them, so they stay in sight in a small window
    GtkWidget *top = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    if (layers) {
        gtk_box_pack_start(GTK_BOX(top), layers, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(top), s->es_row, FALSE, FALSE, 0);
    }
    gtk_box_pack_end(GTK_BOX(top), paint, FALSE, FALSE, 0);
    center_children(paint);
    // nothing to paint on the normal layer of a board whose profile keeps no light per key: the buttons only show with the
    // Easy-Shift layer (their children shown now, show_all keeps its hands off the box itself)
    if (!s->kb_paintable) {
        gtk_widget_show_all(paint);
        gtk_widget_set_no_show_all(paint, TRUE);
        gtk_widget_set_visible(paint, s->kb_layer == 1);
        gtk_widget_set_tooltip_text(top, "This keyboard keeps no light per key in its profiles, its own effects light every key the "
                                         "same. A light per key comes from the pc: the effects drawn by rockcat, and the Easy-Shift layer");
    }
    gtk_box_pack_start(GTK_BOX(box), top, FALSE, FALSE, 0);
    // the second row has the same height as the one on the key assignment page, so the board sits at the same spot
    gtk_size_group_add_widget(s->kb_rows, bar);
    // the row can end up taller than its buttons (it shares its height with the one on the key page), they stay their size
    center_children(bar);
    gtk_box_pack_start(GTK_BOX(box), bar, FALSE, FALSE, 0);
    keyboard_keep_shape(s, s->kb_view);
    gtk_box_pack_start(GTK_BOX(box), s->kb_view, FALSE, FALSE, 0);
    say_picked(s);
    return box;
}

} // namespace gui
