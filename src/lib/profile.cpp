// the C side of the profile api. checks the arguments once here so the families dont each have to, then hands over

#include "internal.h"
#include "keyboards.h"

#include <cstring>

namespace {

// backup blob: "RCPF", format version, product id (little endian), profile index, then whatever the family stores
const uint8_t BLOB_MAGIC[5] = {'R', 'C', 'P', 'F', 1};
const size_t BLOB_HEADER = sizeof BLOB_MAGIC + 3;

} // namespace

extern "C" {

const rockcat_caps *rockcat_get_caps(rockcat_device *dev)
{
    return dev && dev->desc ? &dev->desc->caps : nullptr;
}

int rockcat_model_at(int i, uint16_t *product_id, const char **name, const rockcat_caps **caps)
{
    const device_desc *d = device_at(i);
    if (!d)
        return ROCKCAT_ERR_ARGUMENT;
    if (product_id)
        *product_id = d->pid;
    if (name)
        *name = d->name;
    if (caps)
        *caps = &d->caps;
    return ROCKCAT_OK;
}

uint16_t rockcat_model_vendor(int i)
{
    const device_desc *d = device_at(i);
    return d ? d->vid : 0;
}

// on a keyboard an input and a led are both simply a key, and the key table knows what its called. the US table gets asked
// because thats the one whose names match what the key sends (Z is Z there), the picture in the gui has its own legends anyway
static const char *key_name(const device_desc *d, int number)
{
    if (!d || !d->keyboard || d->keyboard->region_count == 0)
        return nullptr;
    // US first, then the others: an ISO board has a key next to the left shift that the US table has never heard of
    for (int pass = 0; pass < 2; ++pass)
        for (int r = 0; r < d->keyboard->region_count; ++r) {
            const keyboard_region &region = d->keyboard->regions[r];
            if ((region.id == 0) != (pass == 0))
                continue;
            for (int i = 0; i < region.count; ++i)
                if (region.keys[i].led == number)
                    return region.keys[i].name;
        }
    return nullptr;
}

const char *rockcat_input_label(const rockcat_caps *caps, int input)
{
    const device_desc *d = device_of(caps);
    if (const char *key = key_name(d, input))
        return key;
    return d ? d->family->input_label(input) : "?";
}

const char *rockcat_led_label(const rockcat_caps *caps, int led)
{
    const device_desc *d = device_of(caps);
    if (const char *key = d && keys_are_leds(d->caps) ? key_name(d, led) : nullptr)
        return key;
    return d ? d->family->led_label(led) : "?";
}

const char *rockcat_layer_label(const rockcat_caps *caps, int layer)
{
    const device_desc *d = device_of(caps);
    return d ? d->family->layer_label(layer) : "?";
}

const char *rockcat_assignment_name(const rockcat_caps *caps, uint8_t type)
{
    const device_desc *d = device_of(caps);
    if (d && d->family->type_label)
        return d->family->type_label(type);
    const char *name = rockcat_button_type_name(type);
    return name ? name : "?";
}

int rockcat_assignment_is_function(const rockcat_caps *caps, uint8_t type)
{
    const device_desc *d = device_of(caps);
    return d && d->family->type_is_function ? d->family->type_is_function(type) : 1;
}

int rockcat_assignment_settable(const rockcat_caps *caps, uint8_t type)
{
    const device_desc *d = device_of(caps);
    return d && d->family->type_settable ? d->family->type_settable(type) : 1;
}

int rockcat_get_firmware_version(rockcat_device *dev, char *buf, size_t len)
{
    if (!dev || !buf || len == 0)
        return ROCKCAT_ERR_ARGUMENT;
    std::lock_guard<std::mutex> talking(device_mutex(dev));
    return dev->desc ? dev->desc->family->firmware(dev, buf, len) : ROCKCAT_ERR_UNSUPPORTED;
}

int rockcat_get_laser_power(rockcat_device *dev, int *stored, int *in_use)
{
    if (!dev || !stored || !in_use)
        return ROCKCAT_ERR_ARGUMENT;
    std::lock_guard<std::mutex> talking(device_mutex(dev));
    return dev->desc && dev->desc->family->laser_power ? dev->desc->family->laser_power(dev, stored, in_use) : ROCKCAT_ERR_UNSUPPORTED;
}

int rockcat_get_weight(rockcat_device *dev, int *grams)
{
    if (!dev || !grams)
        return ROCKCAT_ERR_ARGUMENT;
    std::lock_guard<std::mutex> talking(device_mutex(dev));
    return dev->desc && dev->desc->family->weight ? dev->desc->family->weight(dev, grams) : ROCKCAT_ERR_UNSUPPORTED;
}

int rockcat_get_battery(rockcat_device *dev, int *percent, int *charging)
{
    if (!dev || !percent)
        return ROCKCAT_ERR_ARGUMENT;
    if (!dev->desc || !dev->desc->family->battery)
        return ROCKCAT_ERR_UNSUPPORTED;
    std::lock_guard<std::mutex> talking(device_mutex(dev));
    int plugged = 0;
    const int r = dev->desc->family->battery(dev, percent, &plugged);
    if (charging)
        *charging = plugged;
    return r;
}

int rockcat_get_energy_saving(rockcat_device *dev, int *on)
{
    if (!dev || !on)
        return ROCKCAT_ERR_ARGUMENT;
    if (!dev->desc || !dev->desc->family->energy_saving_get)
        return ROCKCAT_ERR_UNSUPPORTED;
    std::lock_guard<std::mutex> talking(device_mutex(dev));
    return dev->desc->family->energy_saving_get(dev, on);
}

int rockcat_set_energy_saving(rockcat_device *dev, int on)
{
    if (!dev)
        return ROCKCAT_ERR_ARGUMENT;
    if (!dev->desc || !dev->desc->family->energy_saving_set)
        return ROCKCAT_ERR_UNSUPPORTED;
    std::lock_guard<std::mutex> talking(device_mutex(dev));
    return dev->desc->family->energy_saving_set(dev, on != 0);
}

int rockcat_device_get_int(rockcat_device *dev, rockcat_device_setting which, int *value)
{
    if (!dev || !value)
        return ROCKCAT_ERR_ARGUMENT;
    if (!dev->desc || !dev->desc->family->device_get)
        return ROCKCAT_ERR_UNSUPPORTED;
    std::lock_guard<std::mutex> talking(device_mutex(dev));
    return dev->desc->family->device_get(dev, which, value);
}

int rockcat_device_set_int(rockcat_device *dev, rockcat_device_setting which, int value)
{
    if (!dev)
        return ROCKCAT_ERR_ARGUMENT;
    if (!dev->desc || !dev->desc->family->device_set)
        return ROCKCAT_ERR_UNSUPPORTED;
    std::lock_guard<std::mutex> talking(device_mutex(dev));
    return dev->desc->family->device_set(dev, which, value);
}

int rockcat_get_signal(rockcat_device *dev, int *percent)
{
    if (!dev || !percent)
        return ROCKCAT_ERR_ARGUMENT;
    if (!dev->desc || !dev->desc->family->signal)
        return ROCKCAT_ERR_UNSUPPORTED;
    std::lock_guard<std::mutex> talking(device_mutex(dev));
    return dev->desc->family->signal(dev, percent);
}

int rockcat_pair(rockcat_device *dev)
{
    if (!dev)
        return ROCKCAT_ERR_ARGUMENT;
    if (!dev->desc || !dev->desc->family->pair)
        return ROCKCAT_ERR_UNSUPPORTED;
    std::lock_guard<std::mutex> talking(device_mutex(dev));
    return dev->desc->family->pair(dev);
}

int rockcat_get_active_profile(rockcat_device *dev, uint8_t *profile, uint8_t *count)
{
    if (!dev)
        return ROCKCAT_ERR_ARGUMENT;
    std::lock_guard<std::mutex> talking(device_mutex(dev));
    return dev->desc ? dev->desc->family->get_active(dev, profile, count) : ROCKCAT_ERR_UNSUPPORTED;
}

int rockcat_set_active_profile(rockcat_device *dev, uint8_t profile)
{
    if (!dev)
        return ROCKCAT_ERR_ARGUMENT;
    std::lock_guard<std::mutex> talking(device_mutex(dev));
    return dev->desc ? dev->desc->family->set_active(dev, profile) : ROCKCAT_ERR_UNSUPPORTED;
}

int rockcat_profile_read(rockcat_device *dev, int index, rockcat_profile **out)
{
    if (!dev || !out)
        return ROCKCAT_ERR_ARGUMENT;
    *out = nullptr;
    if (!dev->desc)
        return ROCKCAT_ERR_UNSUPPORTED;
    if (index < 0 || index >= dev->desc->caps.profile_count)
        return ROCKCAT_ERR_ARGUMENT;
    std::lock_guard<std::mutex> talking(device_mutex(dev));
    rockcat_profile *p = dev->desc->family->new_profile(dev->desc, index);
    int r = p->read(dev);
    if (r != ROCKCAT_OK) {
        delete p;
        return r;
    }
    *out = p;
    return ROCKCAT_OK;
}

int rockcat_profile_write(rockcat_device *dev, rockcat_profile *p)
{
    // a profile read from one model must not end up on another, the reports dont even have the same size
    if (!dev || !p || dev->desc != p->desc)
        return ROCKCAT_ERR_ARGUMENT;
    std::lock_guard<std::mutex> talking(device_mutex(dev));
    return p->write(dev);
}

void rockcat_profile_free(rockcat_profile *p)
{
    delete p;
}

rockcat_profile *rockcat_profile_clone(const rockcat_profile *p)
{
    return p ? p->clone() : nullptr;
}

int rockcat_profile_index(const rockcat_profile *p)
{
    return p ? p->index : ROCKCAT_ERR_ARGUMENT;
}

int rockcat_profile_set_index(rockcat_profile *p, int index)
{
    return p ? p->set_index(index) : ROCKCAT_ERR_ARGUMENT;
}

int rockcat_profile_get_dpi(const rockcat_profile *p, int level, int *x, int *y, int *enabled)
{
    return p ? p->get_dpi(level, x, y, enabled) : ROCKCAT_ERR_ARGUMENT;
}

int rockcat_profile_set_dpi(rockcat_profile *p, int level, int x, int y, int enabled)
{
    return p ? p->set_dpi(level, x, y, enabled) : ROCKCAT_ERR_ARGUMENT;
}

int rockcat_profile_get_int(const rockcat_profile *p, rockcat_setting which, int *value)
{
    return p ? p->get_int(which, value) : ROCKCAT_ERR_ARGUMENT;
}

int rockcat_profile_set_int(rockcat_profile *p, rockcat_setting which, int value)
{
    return p ? p->set_int(which, value) : ROCKCAT_ERR_ARGUMENT;
}

int rockcat_profile_get_led(const rockcat_profile *p, int led, rockcat_color *c, int *enabled)
{
    return p ? p->get_led(led, c, enabled) : ROCKCAT_ERR_ARGUMENT;
}

int rockcat_profile_set_led(rockcat_profile *p, int led, rockcat_color c, int enabled)
{
    return p ? p->set_led(led, c, enabled) : ROCKCAT_ERR_ARGUMENT;
}

int rockcat_profile_get_input(const rockcat_profile *p, int layer, int input, rockcat_assignment *a)
{
    return p ? p->get_input(layer, input, a) : ROCKCAT_ERR_ARGUMENT;
}

int rockcat_profile_set_input(rockcat_profile *p, int layer, int input, const rockcat_assignment *a)
{
    return p ? p->set_input(layer, input, a) : ROCKCAT_ERR_ARGUMENT;
}

int rockcat_profile::input_room(int layer, int input) const
{
    rockcat_assignment a;
    int r = get_input(layer, input, &a);
    if (r == ROCKCAT_ERR_UNSUPPORTED)
        return 0;
    if (r != ROCKCAT_OK)
        return r;
    return ROCKCAT_ROOM_KEY | ROCKCAT_ROOM_PARAMS | ((desc->caps.features & ROCKCAT_HAS_MACROS) ? ROCKCAT_ROOM_MACRO : 0);
}

int rockcat_profile_input_room(const rockcat_profile *p, int layer, int input)
{
    return p ? p->input_room(layer, input) : ROCKCAT_ERR_ARGUMENT;
}

int rockcat_profile_factory_input(const rockcat_profile *p, int layer, int input, rockcat_assignment *a)
{
    return p && a ? p->factory_input(layer, input, a) : ROCKCAT_ERR_ARGUMENT;
}

int rockcat_profile_reset_inputs(rockcat_profile *p)
{
    return p ? p->reset_inputs() : ROCKCAT_ERR_ARGUMENT;
}

int rockcat_profile_get_macro(rockcat_device *dev, const rockcat_profile *p, int layer, int input, rockcat_macro *m)
{
    if (!dev || !p || dev->desc != p->desc)
        return ROCKCAT_ERR_ARGUMENT;
    std::lock_guard<std::mutex> talking(device_mutex(dev));
    return p->get_macro(dev, layer, input, m);
}

int rockcat_profile_set_macro(rockcat_profile *p, int layer, int input, const rockcat_macro *m)
{
    return p ? p->set_macro(layer, input, m) : ROCKCAT_ERR_ARGUMENT;
}

namespace {

// the devices where "hardware effect" and "engine" are two choices, see the header
bool two_choices(const rockcat_profile *p)
{
    return p->desc->caps.software_effects != 0;
}

uint64_t hardware_effects(const rockcat_profile *p)
{
    return p->desc->caps.effects & ~p->desc->caps.software_effects;
}

bool in_mask(uint64_t mask, int effect)
{
    return effect >= 0 && effect < ROCKCAT_EFFECT_COUNT && ((mask >> effect) & 1);
}

int kept_number(const rockcat_profile *p, const char *key)
{
    const std::string v = config_get(p->desc->pid, static_cast<uint8_t>(p->index), key);
    char *end = nullptr;
    const long n = std::strtol(v.c_str(), &end, 10);
    return v.empty() || !end || *end ? -1 : static_cast<int>(n);
}

// what the device itself has, and whether thats something it does by itself
int stored_effect(const rockcat_profile *p)
{
    int e = -1;
    return p->get_int(ROCKCAT_SET_EFFECT, &e) == ROCKCAT_OK ? e : -1;
}

// the old way of telling: the device has the number of an effect the pc draws, or the carrier with one remembered
void legacy_effect(const rockcat_profile *p, int *effect, int *engine)
{
    const rockcat_caps &caps = p->desc->caps;
    int e = stored_effect(p);
    *engine = in_mask(caps.software_effects, e);
    if (caps.carrier_effect >= 0 && e == caps.carrier_effect) {
        uint8_t picked = static_cast<uint8_t>(e);
        rockcat_engine_effect_load(p->desc->pid, static_cast<uint8_t>(p->index), &picked);
        // nothing remembered (the default that comes back is the Kone's) or something this device cant do: then its just the
        // carrier. a device that has AIMO among its effects (Kain) would otherwise read "fully lit, nothing remembered" as AIMO
        const bool remembered = kept_number(p, "engine_effect") >= 0 || caps.carrier_effect == ROCKCAT_EFFECT_AIMO;
        if (remembered && in_mask(caps.effects, picked))
            e = picked;
        // on a Kone AIMO the carrier always means "the pc draws". elsewhere the carrier can be a plain effect of the
        // device too (fully lit on a Kova), then it depends on what was remembered
        *engine = caps.carrier_effect == ROCKCAT_EFFECT_AIMO || in_mask(caps.software_effects, e);
    }
    *effect = e;
}

int engine_effect_of(const rockcat_profile *p)
{
    const uint64_t software = p->desc->caps.software_effects;
    uint8_t picked = 0xff;
    rockcat_engine_effect_load(p->desc->pid, static_cast<uint8_t>(p->index), &picked);
    if (in_mask(rockcat_engine_effects(&p->desc->caps), picked))
        return picked;
    int e = 0, engine = 0;
    legacy_effect(p, &e, &engine);
    if (in_mask(software, e))
        return e;
    for (int i = 0; i < ROCKCAT_EFFECT_COUNT; ++i)
        if ((software >> i) & 1)
            return i;
    return -1;
}

bool engine_on(const rockcat_profile *p)
{
    const int kept = kept_number(p, "engine_on");
    if (kept >= 0)
        return kept != 0;
    int e = 0, engine = 0;
    legacy_effect(p, &e, &engine);
    return engine != 0;
}

int hardware_effect_of(const rockcat_profile *p)
{
    const uint64_t mask = hardware_effects(p);
    const int kept = kept_number(p, "hw_effect"), stored = stored_effect(p);
    // what the device has counts first where it keeps the hardware effect whatever the engine does, and whenever the
    // engine is off. only a device that has the carrier in it right now has to be asked what it had before
    const bool carrier_in = !p->desc->engine_over_any && engine_on(p);
    if (!carrier_in && in_mask(mask, stored))
        return stored;
    if (in_mask(mask, kept))
        return kept;
    if (in_mask(mask, stored))
        return stored;
    if (in_mask(mask, ROCKCAT_EFFECT_FULLY_LIT))
        return ROCKCAT_EFFECT_FULLY_LIT;
    for (int i = 0; i < ROCKCAT_EFFECT_COUNT; ++i)
        if ((mask >> i) & 1)
            return i;
    return -1;
}

bool keep(const rockcat_profile *p, const char *key, int value)
{
    return config_set(p->desc->pid, static_cast<uint8_t>(p->index), key, std::to_string(value));
}

} // namespace

// which effect a profile shows is two things on most devices: what the device has stored, and whether the pc draws
// something else over it, which is kept in the config file
int rockcat_profile_get_effect(const rockcat_profile *p, int *effect, int *by_engine)
{
    int e = 0;
    int r = p ? p->get_int(ROCKCAT_SET_EFFECT, &e) : ROCKCAT_ERR_ARGUMENT;
    if (r != ROCKCAT_OK)
        return r;
    int engine = 0;
    if (two_choices(p) && kept_number(p, "engine_on") >= 0) {
        engine = engine_on(p) && engine_effect_of(p) >= 0;
        e = engine ? engine_effect_of(p) : hardware_effect_of(p);
    } else {
        legacy_effect(p, &e, &engine);
    }
    if (effect)
        *effect = e;
    if (by_engine)
        *by_engine = engine;
    return ROCKCAT_OK;
}

int rockcat_profile_get_engine(const rockcat_profile *p, int *enabled, int *effect)
{
    if (!p)
        return ROCKCAT_ERR_ARGUMENT;
    if (!two_choices(p))
        return ROCKCAT_ERR_UNSUPPORTED;
    if (enabled)
        *enabled = engine_on(p);
    if (effect)
        *effect = engine_effect_of(p);
    return ROCKCAT_OK;
}

int rockcat_profile_get_hardware_effect(const rockcat_profile *p, int *effect)
{
    if (!p || !effect)
        return ROCKCAT_ERR_ARGUMENT;
    if (!two_choices(p) || hardware_effect_of(p) < 0)
        return ROCKCAT_ERR_UNSUPPORTED;
    *effect = hardware_effect_of(p);
    return ROCKCAT_OK;
}

int rockcat_profile_set_engine(rockcat_profile *p, int enabled, int effect)
{
    if (!p)
        return ROCKCAT_ERR_ARGUMENT;
    if (!two_choices(p))
        return ROCKCAT_ERR_UNSUPPORTED;
    const rockcat_caps &caps = p->desc->caps;
    if (effect < 0)
        effect = engine_effect_of(p);
    if (!in_mask(rockcat_engine_effects(&caps), effect))
        return ROCKCAT_ERR_ARGUMENT;
    // before anything changes: what the device should fall back to
    const int hardware = hardware_effect_of(p);
    int r = ROCKCAT_OK;
    if (p->desc->engine_over_any || !enabled) {
        // the device has (or gets back) its own effect
        if (hardware >= 0 && stored_effect(p) != hardware)
            r = p->set_int(ROCKCAT_SET_EFFECT, hardware);
    } else {
        // the way it always was: the effects own number if the device has one, the carrier if not. one of the devices
        // own effects drawn by the pc goes under the carrier too: stored as itself the device would draw it as well
        // (a Kone AIMO always gets the carrier: its worker draws whatever was picked once it sees AIMO)
        const bool own_number = in_mask(caps.software_effects, effect) && caps.carrier_effect != ROCKCAT_EFFECT_AIMO;
        r = own_number ? p->set_int(ROCKCAT_SET_EFFECT, effect) : ROCKCAT_ERR_UNSUPPORTED;
        if (r == ROCKCAT_ERR_UNSUPPORTED && caps.carrier_effect >= 0)
            r = p->set_int(ROCKCAT_SET_EFFECT, caps.carrier_effect);
    }
    if (r != ROCKCAT_OK)
        return r;
    if (hardware >= 0)
        keep(p, "hw_effect", hardware);
    if (rockcat_engine_effect_save(p->desc->pid, static_cast<uint8_t>(p->index), static_cast<uint8_t>(effect)) != ROCKCAT_OK)
        return ROCKCAT_ERR_IO;
    return keep(p, "engine_on", enabled ? 1 : 0) ? ROCKCAT_OK : ROCKCAT_ERR_IO;
}

int rockcat_profile_set_hardware_effect(rockcat_profile *p, int effect)
{
    if (!p)
        return ROCKCAT_ERR_ARGUMENT;
    if (!two_choices(p))
        return ROCKCAT_ERR_UNSUPPORTED;
    if (!in_mask(hardware_effects(p), effect))
        return ROCKCAT_ERR_ARGUMENT;
    // into the device unless the carrier sits there for the engine right now
    if (p->desc->engine_over_any || !engine_on(p)) {
        int r = p->set_int(ROCKCAT_SET_EFFECT, effect);
        if (r != ROCKCAT_OK)
            return r;
    }
    return keep(p, "hw_effect", effect) ? ROCKCAT_OK : ROCKCAT_ERR_IO;
}

int rockcat_profile_select_effect(rockcat_profile *p, int effect, int by_engine)
{
    if (!p || !in_mask(p->desc->caps.effects, effect))
        return ROCKCAT_ERR_ARGUMENT;
    const rockcat_caps &caps = p->desc->caps;
    uint64_t software = caps.software_effects;
    if ((software >> effect) & 1)
        by_engine = 1;
    // "show this one": an effect the pc draws switches the engine on with it, one of the device switches it off
    if (two_choices(p)) {
        if (by_engine)
            return rockcat_profile_set_engine(p, 1, effect);
        int r = rockcat_profile_set_engine(p, 0, -1);
        return r != ROCKCAT_OK ? r : rockcat_profile_set_hardware_effect(p, effect);
    }
    // on a Kone AIMO "by the engine" always goes through the carrier, also for effects the mouse could draw itself.
    // everywhere else an effect goes under its own number if the device has one, and under the carrier if not
    bool kone_way = caps.carrier_effect == ROCKCAT_EFFECT_AIMO;
    int r = (by_engine && kone_way) ? ROCKCAT_ERR_UNSUPPORTED : p->set_int(ROCKCAT_SET_EFFECT, effect);
    if (r == ROCKCAT_ERR_UNSUPPORTED && by_engine && caps.carrier_effect >= 0)
        r = p->set_int(ROCKCAT_SET_EFFECT, caps.carrier_effect);
    if (r != ROCKCAT_OK)
        return r;
    // remembered on the pc whenever the carrier is what the device now has (also when the carrier itself got picked, as
    // the plain effect it is on some devices), so that a stale "draw fire" doesnt wake up later
    int stored = effect;
    p->get_int(ROCKCAT_SET_EFFECT, &stored);
    if (caps.carrier_effect >= 0 && (by_engine || stored == caps.carrier_effect))
        return rockcat_engine_effect_save(p->desc->pid, static_cast<uint8_t>(p->index), static_cast<uint8_t>(effect));
    return ROCKCAT_OK;
}

int rockcat_profile_export(const rockcat_profile *p, uint8_t *buf, size_t len)
{
    if (!p)
        return ROCKCAT_ERR_ARGUMENT;
    std::vector<uint8_t> out(BLOB_MAGIC, BLOB_MAGIC + sizeof BLOB_MAGIC);
    out.push_back(static_cast<uint8_t>(p->desc->pid & 0xff));
    out.push_back(static_cast<uint8_t>(p->desc->pid >> 8));
    out.push_back(static_cast<uint8_t>(p->index));
    p->export_payload(out);
    if (buf && len >= out.size())
        std::memcpy(buf, out.data(), out.size());
    return static_cast<int>(out.size());
}

int rockcat_profile_import(rockcat_device *dev, const uint8_t *buf, size_t len, rockcat_profile **out)
{
    if (!dev || !buf || !out)
        return ROCKCAT_ERR_ARGUMENT;
    *out = nullptr;
    if (!dev->desc)
        return ROCKCAT_ERR_UNSUPPORTED;
    if (len < BLOB_HEADER || std::memcmp(buf, BLOB_MAGIC, sizeof BLOB_MAGIC) != 0)
        return ROCKCAT_ERR_ARGUMENT;
    uint16_t pid = static_cast<uint16_t>(buf[5] | (buf[6] << 8));
    int index = buf[7];
    if (pid != dev->desc->pid || index >= dev->desc->caps.profile_count)
        return ROCKCAT_ERR_ARGUMENT;
    rockcat_profile *p = dev->desc->family->new_profile(dev->desc, index);
    int r = p->import_payload(buf + BLOB_HEADER, len - BLOB_HEADER);
    if (r != ROCKCAT_OK) {
        delete p;
        return r;
    }
    *out = p;
    return ROCKCAT_OK;
}

int rockcat_poll_event(rockcat_device *dev, rockcat_event *ev, int timeout_ms)
{
    if (!dev || !dev->io || !ev)
        return ROCKCAT_ERR_ARGUMENT;
    *ev = rockcat_event{ROCKCAT_EVENT_NONE, 0, 0};
    transport *from = dev->io.get();
    // a real node whose events come out of a sibling. a recording or a pretend device has one door for everything
    if (dev->desc && dev->desc->event_interface >= 0 && std::strncmp(dev->info.path, "/dev/", 5) == 0) {
        if (!dev->events) {
            const std::string path = hid_sibling(dev->info.path, dev->desc->event_interface);
            if (!path.empty())
                dev->events = transport_open_hid(path);
        }
        if (dev->events)
            from = dev->events.get();
    }
    uint8_t in[64];
    int n = from->read(in, sizeof in, timeout_ms);
    if (n <= 0)
        return n;
    if (dev->desc)
        dev->desc->family->decode_event(in, n, ev);
    return 1;
}

static bool has_bluetooth(const rockcat_device *dev)
{
    return dev && dev->desc && (dev->desc->caps.features & ROCKCAT_HAS_BLUETOOTH) && dev->desc->family->bluetooth_get;
}

int rockcat_bluetooth_get(rockcat_device *dev, int *state)
{
    if (!dev || !state)
        return ROCKCAT_ERR_ARGUMENT;
    return has_bluetooth(dev) ? dev->desc->family->bluetooth_get(dev, state) : ROCKCAT_ERR_UNSUPPORTED;
}

int rockcat_bluetooth_pair(rockcat_device *dev, int on)
{
    if (!dev)
        return ROCKCAT_ERR_ARGUMENT;
    return has_bluetooth(dev) ? dev->desc->family->bluetooth_pair(dev, on != 0) : ROCKCAT_ERR_UNSUPPORTED;
}

int rockcat_direct_begin(rockcat_device *dev)
{
    if (!dev)
        return ROCKCAT_ERR_ARGUMENT;
    std::lock_guard<std::mutex> talking(device_mutex(dev));
    return dev->desc ? dev->desc->family->direct_begin(dev) : ROCKCAT_ERR_UNSUPPORTED;
}

int rockcat_direct_frame(rockcat_device *dev, const rockcat_color *colors, int count)
{
    if (!dev || !colors)
        return ROCKCAT_ERR_ARGUMENT;
    std::lock_guard<std::mutex> talking(device_mutex(dev));
    return dev->desc ? dev->desc->family->direct_frame(dev, colors, count) : ROCKCAT_ERR_UNSUPPORTED;
}

int rockcat_direct_end(rockcat_device *dev)
{
    if (!dev)
        return ROCKCAT_ERR_ARGUMENT;
    std::lock_guard<std::mutex> talking(device_mutex(dev));
    return dev->desc ? dev->desc->family->direct_end(dev) : ROCKCAT_ERR_UNSUPPORTED;
}

} // extern "C"
