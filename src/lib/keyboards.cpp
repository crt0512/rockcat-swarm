// the generated key tables and the calls that hand them out

#include "internal.h"
#include "keyboards.h"

#include <algorithm>
#include <cstring>

#include "keyboards/ryos_mk_fx.inc"

const keyboard_layout RYOS_MK_FX_KEYBOARD = {RYOS_MK_FX_REGIONS, static_cast<int>(sizeof RYOS_MK_FX_REGIONS / sizeof RYOS_MK_FX_REGIONS[0]), 693, 368};

extern "C" {

int rockcat_keyboard_regions(const rockcat_caps *caps, int *ids, int max)
{
    const device_desc *d = device_of(caps);
    if (!d || !d->keyboard)
        return 0;
    for (int i = 0; i < d->keyboard->region_count && i < max && ids; ++i)
        ids[i] = d->keyboard->regions[i].id;
    return d->keyboard->region_count;
}

const char *rockcat_keyboard_region_name(const rockcat_caps *caps, int region)
{
    const device_desc *d = device_of(caps);
    for (int i = 0; d && d->keyboard && i < d->keyboard->region_count; ++i)
        if (d->keyboard->regions[i].id == region)
            return d->keyboard->regions[i].name;
    return "?";
}

int rockcat_keyboard_size(const rockcat_caps *caps, int *width, int *height)
{
    const device_desc *d = device_of(caps);
    if (!d || !d->keyboard)
        return ROCKCAT_ERR_UNSUPPORTED;
    if (width)
        *width = d->keyboard->picture_width;
    if (height)
        *height = d->keyboard->picture_height;
    return ROCKCAT_OK;
}

int rockcat_keyboard_keys(const rockcat_caps *caps, int region, const rockcat_key **keys)
{
    const device_desc *d = device_of(caps);
    for (int i = 0; d && d->keyboard && i < d->keyboard->region_count; ++i)
        if (d->keyboard->regions[i].id == region) {
            if (keys)
                *keys = d->keyboard->regions[i].keys;
            return d->keyboard->regions[i].count;
        }
    return 0;
}

int rockcat_keyboard_light_outline(const rockcat_caps *caps, int led, int *xy, int max_points)
{
    const device_desc *d = device_of(caps);
    if (!d || !d->keyboard || !d->keyboard->zones)
        return ROCKCAT_ERR_UNSUPPORTED;
    if (led < 0 || led >= d->keyboard->zone_count)
        return ROCKCAT_ERR_ARGUMENT;
    const light_zone &z = d->keyboard->zones[led];
    if (xy)
        std::copy_n(z.xy, 2 * std::max(0, std::min(z.points, max_points)), xy);
    return z.points;
}

int rockcat_keyboard_key_light(const rockcat_caps *caps, const rockcat_key *key)
{
    const device_desc *d = device_of(caps);
    if (!d || !d->keyboard || !key)
        return -1;
    const keyboard_layout &kb = *d->keyboard;
    if (key->led >= kb.dark_from && key->led < kb.dark_from + kb.dark_count)
        return -1;
    if (!kb.zones)
        return key->led >= 0 && key->led < caps->led_count ? key->led : -1;
    int light = 0;
    while (kb.borders && light + 1 < kb.zone_count && key->x + key->w / 2 >= kb.borders[light])
        ++light;
    return light;
}

int rockcat_keyboard_light_strips(const rockcat_caps *caps)
{
    const device_desc *d = device_of(caps);
    return d && d->keyboard && d->keyboard->borders ? 1 : 0;
}

int rockcat_keyboard_share_lights(const rockcat_caps *caps, rockcat_color *colors, int count)
{
    const device_desc *d = device_of(caps);
    if (!d || !colors || count != caps->led_count)
        return ROCKCAT_ERR_ARGUMENT;
    if (d->family->share_lights)
        d->family->share_lights(d, colors, count);
    return ROCKCAT_OK;
}

int rockcat_keyboard_tells_keys(const rockcat_caps *caps)
{
    const device_desc *d = device_of(caps);
    return d && d->keyboard && !d->no_key_events ? 1 : 0;
}

int rockcat_keyboard_key_outline(const rockcat_caps *caps, int region, const char *name, int *xy, int max_points)
{
    const device_desc *d = device_of(caps);
    const keyboard_region *r = nullptr;
    for (int i = 0; d && d->keyboard && i < d->keyboard->region_count; ++i)
        if (d->keyboard->regions[i].id == region)
            r = &d->keyboard->regions[i];
    if (!r || !name)
        return 0;
    for (int i = 0; i < r->outline_count; ++i) {
        const key_outline &o = r->outlines[i];
        if (std::strcmp(o.name, name) != 0)
            continue;
        if (xy)
            for (int p = 0; p < std::min(o.points, max_points); ++p) {
                xy[2 * p] = o.xy[2 * p];
                xy[2 * p + 1] = o.xy[2 * p + 1];
            }
        return o.points;
    }
    return 0;
}

} // extern "C"
