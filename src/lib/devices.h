// the device table and what a protocol family has to bring along
// adding a device that speaks a known family is one line in devices.cpp, a new family is one file in families/
#pragma once

#include "rockcat/rockcat.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

struct device_desc;
struct keyboard_layout;
struct transport;

// the thing behind the opaque rockcat_profile handle. each family keeps its raw reports in a subclass
// whatever a family doesnt override answers ROCKCAT_ERR_UNSUPPORTED, so a keyboard never has to say "no dpi here" itself
struct rockcat_profile {
    const device_desc *desc;
    int index;

    rockcat_profile(const device_desc *d, int i) : desc(d), index(i) {}
    virtual ~rockcat_profile() = default;

    virtual rockcat_profile *clone() const = 0;
    virtual int read(rockcat_device *dev) = 0;
    // only what the lighting engine needs. it rereads on every profile or dpi switch, so the less it fetches the shorter the hiccup
    virtual int read_light(rockcat_device *dev) { return read(dev); }
    // sends only what changed and then forgets that it changed
    virtual int write(rockcat_device *dev) = 0;
    virtual int set_index(int i) = 0;
    virtual void export_payload(std::vector<uint8_t> &out) const = 0;
    virtual int import_payload(const uint8_t *buf, size_t len) = 0;

    virtual int get_dpi(int, int *, int *, int *) const { return ROCKCAT_ERR_UNSUPPORTED; }
    virtual int set_dpi(int, int, int, int) { return ROCKCAT_ERR_UNSUPPORTED; }
    virtual int get_int(rockcat_setting, int *) const { return ROCKCAT_ERR_UNSUPPORTED; }
    virtual int set_int(rockcat_setting, int) { return ROCKCAT_ERR_UNSUPPORTED; }
    virtual int get_led(int, rockcat_color *, int *) const { return ROCKCAT_ERR_UNSUPPORTED; }
    virtual int set_led(int, rockcat_color, int) { return ROCKCAT_ERR_UNSUPPORTED; }
    virtual int get_input(int, int, rockcat_assignment *) const { return ROCKCAT_ERR_UNSUPPORTED; }
    virtual int set_input(int, int, const rockcat_assignment *) { return ROCKCAT_ERR_UNSUPPORTED; }
    virtual int reset_inputs() { return ROCKCAT_ERR_UNSUPPORTED; }
    // what an input can hold on a layer (ROCKCAT_ROOM_* bits). the plain answer: whatever has an assignment can take
    // all three bytes, and a macro if the device has macros at all
    virtual int input_room(int layer, int input) const; // profile.cpp
    virtual int factory_input(int, int, rockcat_assignment *) const { return ROCKCAT_ERR_UNSUPPORTED; }
    virtual int get_macro(rockcat_device *, int, int, rockcat_macro *) const { return ROCKCAT_ERR_UNSUPPORTED; }
    virtual int set_macro(int, int, const rockcat_macro *) { return ROCKCAT_ERR_UNSUPPORTED; }
};

// where a led sits, for effects that travel across the device. side: -1 left, 0 middle, 1 right. depth: 0 front, 1 back
// theme_slot is which of the three AIMO theme colours it starts on, ring its place in the order running lights go around
struct led_geo {
    double side, depth;
    int theme_slot;
    int ring;
};

// a family whose sensor calibration isnt the Kone AIMO one (kone_aimo_reports.cpp) brings its own. the public
// rockcat_calibration_* and rockcat_*_lift_off calls end up here. nullptr entries answer ROCKCAT_ERR_UNSUPPORTED
struct calibration_ops {
    int (*read)(rockcat_device *dev, rockcat_tdcu *out);
    int (*start)(rockcat_device *dev);
    int (*poll)(rockcat_device *dev, int *finished);
    int (*finish)(rockcat_device *dev, int save);
    int (*off)(rockcat_device *dev);
    int (*get_lift_off)(rockcat_device *dev, int *level);
    int (*set_lift_off)(rockcat_device *dev, int level);
    // the analog paddle (ROCKCAT_HAS_PADDLE)
    int (*paddle_start)(rockcat_device *dev) = nullptr;
    int (*paddle_poll)(rockcat_device *dev, rockcat_paddle *out) = nullptr;
    int (*paddle_finish)(rockcat_device *dev, int save) = nullptr;
    // the lift-off distances there are, bit n = rockcat_lift_off n
    unsigned lift_off_levels = 0xf;
};

struct host_key_ops;
struct lcd_ops;

struct family_ops {
    // firmware version as text, the way the vendor writes it ("1.05")
    int (*firmware)(rockcat_device *dev, char *buf, size_t len);
    int (*get_active)(rockcat_device *dev, uint8_t *profile, uint8_t *count);
    int (*set_active)(rockcat_device *dev, uint8_t profile);
    rockcat_profile *(*new_profile)(const device_desc *desc, int index);
    int (*direct_begin)(rockcat_device *dev);
    int (*direct_frame)(rockcat_device *dev, const rockcat_color *colors, int count);
    int (*direct_end)(rockcat_device *dev);
    // same switch without waiting for the device to confirm, Easy-Shift feedback cant afford the wait
    int (*direct_switch_fast)(rockcat_device *dev, bool host);
    // 0 when the firmware took the leds back behind our back (it does that after every profile write), 1 otherwise
    int (*direct_active)(rockcat_device *dev);
    // turns one input report into an event. false = not for us
    bool (*decode_event)(const uint8_t *in, int n, rockcat_event *ev);
    const char *(*input_label)(int input);
    const char *(*led_label)(int led);
    const char *(*layer_label)(int layer);
    // what the type byte of an assignment means. nullptr = the mouse table (rockcat_button_type_name)
    const char *(*type_label)(uint8_t type) = nullptr;
    // true when the type byte is a function of the device and not a key (keyboards). nullptr = everything is a function
    bool (*type_is_function)(uint8_t type) = nullptr;
    // its own sensor calibration. nullptr = the Kone AIMO one, if the caps say there is calibration at all
    const calibration_ops *calibration = nullptr;
    // ROCKCAT_HAS_BLUETOOTH
    int (*bluetooth_get)(rockcat_device *dev, int *state) = nullptr;
    int (*bluetooth_pair)(rockcat_device *dev, bool on) = nullptr;
    // rockcat_effect_takes. nullptr = every setting counts for every effect
    int (*effect_takes)(int effect, rockcat_setting which) = nullptr;
    // rockcat_get_weight, for the one mouse that knows what was put into it
    int (*weight)(rockcat_device *dev, int *grams) = nullptr;
    // false for a type a button of this device cant be set to, while it may still read back as one. nullptr = all of them can
    bool (*type_settable)(uint8_t type) = nullptr;
    // rockcat_get_laser_power, read only
    int (*laser_power)(rockcat_device *dev, int *stored, int *in_use) = nullptr;
    // rockcat_get_battery, for the wireless ones
    int (*battery)(rockcat_device *dev, int *percent, int *charging) = nullptr;
    // rockcat_get_energy_saving
    int (*energy_saving_get)(rockcat_device *dev, int *on) = nullptr;
    int (*energy_saving_set)(rockcat_device *dev, bool on) = nullptr;
    // rockcat_device_get_int
    int (*device_get)(rockcat_device *dev, rockcat_device_setting which, int *value) = nullptr;
    int (*device_set)(rockcat_device *dev, rockcat_device_setting which, int value) = nullptr;
    // rockcat_get_signal and rockcat_pair, for a mouse behind a dongle
    int (*signal)(rockcat_device *dev, int *percent) = nullptr;
    int (*pair)(rockcat_device *dev) = nullptr;
    // ROCKCAT_TUNING_PROFILE_CHECK: while the engine draws it asks this often which profile is active, for a switch nobody told it about
    int ask_every_s = 2;
    // ROCKCAT_TUNING_FPS: from, to, and what it starts with
    int fps_min = 30, fps_max = 60, fps = 30;
    // only for the preview, so it looks like the device: how fast it does its own effects compared to a Kone AIMO (nullptr = the same),
    // and if its heartbeat is one beat and a rest instead of two
    double (*tempo)(int effect) = nullptr;
    bool one_beat = false;
    // ROCKCAT_HAS_HOST_KEYS (host_keys.h)
    const host_key_ops *host_keys = nullptr;
    // ROCKCAT_HAS_LCD (lcd.h)
    const lcd_ops *lcd = nullptr;
    // several keys on one light (the zones of a Magma): gives each of them what that light shows. nullptr = every key has its own
    void (*share_lights)(const device_desc *desc, rockcat_color *colors, int count) = nullptr;
};

struct device_desc {
    uint16_t pid;
    const char *name;
    const family_ops *family;
    // caps.led_count entries, nullptr if nobody measured the device yet (effects then treat every led the same)
    const led_geo *leds;
    // a device shows up as several hidraw nodes, the one that declares this report id is the one to talk to
    uint8_t probe_report;
    rockcat_caps caps;
    // key tables per regional layout. last on purpose: mice just leave it off and get the nullptr
    const keyboard_layout *keyboard = nullptr;
    // how long to leave the device alone after a select before asking if its ready. 150 is what Swarm does and what nobody
    // has seen fail. only gets lowered for a device that was measured
    int select_delay_ms = 150;
    // the hidraw node to talk to by interface number, for a device whose control interface declares no report ids to find it
    // by (the Suora: interface 2, the Suora FX: interface 3). -1 = go by probe_report
    int interface_number = -1;
    // the device dims frames from the pc by its own brightness setting (Vulcan AIMO: its wheel in FX mode dims what the
    // engine sends). then the engine leaves the brightness to it, or it would count twice
    bool dims_frames = false;
    // the device takes frames from the pc (and reports key presses) whatever effect it has stored, so the effect of its
    // own that a profile has can stay in it while the engine draws, and shows when the engine is not there. seen on a
    // real Ryos MK FX. false = while the engine draws the device has the effects own number or the carrier stored, as
    // it always had
    bool engine_over_any = false;
    // a keyboard that keeps its key presses to itself, so nothing here can react to keys or tell that nobody is typing
    bool no_key_events = false;
    // a device hidraw alone cant talk to (the first Kone) brings its own door: it gets the opened hidraw node and its path
    // and hands back what the library should talk to instead. nullptr from it = cant be opened
    std::unique_ptr<transport> (*door)(std::unique_ptr<transport> hid, const char *path) = nullptr;
    // the device says what happens (profile, dpi, Easy-Shift) on another interface than the one with the feature reports
    // (the Kain: report 03 on interface 2). rockcat_poll_event reads that node then. -1 = the node we talk to
    int event_interface = -1;
    // Turtle Beach sells a few of the boards under its own usb vendor id (ROCKCAT_VID_TURTLE_BEACH). everything on the pc
    // side goes by product id alone, so those must not collide with a ROCCAT one
    uint16_t vid = ROCKCAT_VID;
    // what its called when it comes in over bluetooth (interface_number -1) under the same id
    const char *bluetooth_name = nullptr;
};

// a family in a file of its own adds its devices from there, at file scope:
//     static const device_registration reg(MY_DEVICES, sizeof MY_DEVICES / sizeof MY_DEVICES[0]);
// they then count like the ones in the table in devices.cpp (lookup, rockcat_model_at, udev rules)
struct device_registration {
    device_registration(const device_desc *table, int count);
};

const device_desc *device_find(uint16_t vid, uint16_t pid);
// nullptr once i is past the end
const device_desc *device_at(int i);
// the table entry a caps pointer belongs to, nullptr for a pointer that didnt come from us
const device_desc *device_of(const rockcat_caps *caps);

// what a lit led of a device without HAS_RGB reports (Ryos MK Pro, TKL Pro, Sova MK: blue and nothing else). the engine
// sends this or black to those (the Sova MK: this, dimmed), so whoever shows its frames shows what the device does
constexpr rockcat_color ONE_COLOUR_ON = {255, 0x20, 0x60, 0xff};
// the effects every keyboard gets that the engine can draw on, on top of the six the first ones had. and the ones that
// make sense on a mouse with a couple of lights in one colour: the pulse to the music, a flickering flame, the strobe
constexpr uint32_t KB_MORE_EFFECTS = (1u << ROCKCAT_EFFECT_LASER) | (1u << ROCKCAT_EFFECT_FERROFLUID) | (1u << ROCKCAT_EFFECT_WATER) |
                                     (1u << ROCKCAT_EFFECT_RAIN) | (1u << ROCKCAT_EFFECT_CRT) | (1u << ROCKCAT_EFFECT_GIF) |
                                     (1u << ROCKCAT_EFFECT_LUA) | (1u << ROCKCAT_EFFECT_SPOTLIGHT) | (1u << ROCKCAT_EFFECT_STROBE) |
                                     (1u << ROCKCAT_EFFECT_BANNER);
// the Kone AIMO: what kb_effects.cpp draws, on its 11 lights. the mouse is told AIMO (the carrier) meanwhile
constexpr uint32_t KONE_MORE_EFFECTS = (1u << ROCKCAT_EFFECT_WAVE) | (1u << ROCKCAT_EFFECT_COLOR_FLOW) | (1u << ROCKCAT_EFFECT_EQUALIZER) |
                                       (1u << ROCKCAT_EFFECT_FIRE) | (1u << ROCKCAT_EFFECT_LUA) | (1u << ROCKCAT_EFFECT_STROBE);
constexpr uint32_t MOUSE_MORE_EFFECTS = (1u << ROCKCAT_EFFECT_EQUALIZER) | (1u << ROCKCAT_EFFECT_FIRE) | (1u << ROCKCAT_EFFECT_LUA) |
                                        (1u << ROCKCAT_EFFECT_STROBE);

inline bool one_colour(const rockcat_caps &c)
{
    return c.led_count > 0 && !(c.features & ROCKCAT_HAS_RGB);
}
// a one colour board that dims every led on its own (Sova MK): no hue, but levels and not just on and off
inline bool grey_levels(const rockcat_caps &c)
{
    return one_colour(c) && (c.features & ROCKCAT_HAS_LED_BRIGHTNESS);
}

// a keyboard whose led numbers are its keys (Ryos, Vulcan) and not a handful of zones (Skeltr: keys and four corners).
// only then a key table says what a led is called and where it sits
inline bool keys_are_leds(const rockcat_caps &c)
{
    return c.kind == ROCKCAT_KIND_KEYBOARD && c.led_count >= 64;
}

extern const family_ops KONE_AIMO_FAMILY;
extern const family_ops KOVA_FAMILY;
extern const family_ops RYOS_FAMILY;
extern const led_geo KONE_AIMO_LEDS[];
