// the effects the pc draws on a keyboard, and the settings each of them has. engine.cpp owns the thread and the device,
// this only turns "what time is it, which keys got pressed" into a colour for every key
#pragma once

#include "rockcat/rockcat.h"

#include <map>
#include <string>
#include <vector>

struct kb_board {
    int leds = 0;
    std::vector<double> x, y;        // middle of each key, 0 to 1 across and 0 (top) to 1 (bottom). below 0 = no key there
    double aspect = 0.4;             // height of the board over its width
    // where people feel the middle of a keyboard is: between G and H. the old tv of the idle animation shrinks to there
    double mid_x = 0.5, mid_y = 0.45;
    std::vector<rockcat_color> base; // the colours the profile has for the keys, black where a key is off
    double level = 1;                // brightness of the profile, 0 to 1
    // a keyboard with a few big lights (Skeltr): light 0 is under all the keys. key presses come by the number of the key,
    // this is where each key sits. empty on every board where a led is a key
    std::vector<double> key_x, key_y;
    bool mouse = false;              // a handful of lights on a mouse: some effects draw themselves another way there
    bool strips = false;             // light strips side by side under the keys (Horde AIMO), x is all they differ in
    bool sides = false;              // a light on the left and one on the right (Kone EMP), nothing further back or front
    bool silent = false;             // the device says nothing when it is used (a mouse): it never goes idle, nothing would wake it
    bool grey = false;               // one colour with levels (Sova MK): only how bright counts, so ramps go by brightness
    bool on_off = false;             // every key only lit or dark (Ryos MK Pro): anything dimmed ends up dark
};

// effects a keyboard has itself that the pc can draw the same way. the engine offers them next to its own, so the board
// looks like its own effect and still gets the idle animation of the engine (the keyboard does not go idle by itself
// while frames come in)
constexpr uint32_t KB_FX_LOOKALIKES = (1u << ROCKCAT_EFFECT_FULLY_LIT) | (1u << ROCKCAT_EFFECT_BLINKING) |
                                      (1u << ROCKCAT_EFFECT_BREATHING) | (1u << ROCKCAT_EFFECT_HEARTBEAT) |
                                      (1u << ROCKCAT_EFFECT_IMPULSE) | (1u << ROCKCAT_EFFECT_FADE) |
                                      (1u << ROCKCAT_EFFECT_RIPPLE) | (1u << ROCKCAT_EFFECT_WAVE) | (1u << ROCKCAT_EFFECT_COLOR_FLOW);

struct kb_fx;
kb_fx *kb_fx_new();
void kb_fx_free(kb_fx *fx);
// effect = which one to draw from now on. options = its settings by key (whatever is missing gets its default)
// texts = the options that are text (a file to play), by key
void kb_fx_setup(kb_fx *fx, int effect, const std::map<std::string, int> &options, const std::map<std::string, std::string> &texts = {});
void kb_fx_key(kb_fx *fx, const kb_board &board, int led, bool down, double t);
// writes board.leds colours. t in seconds since the engine started, dt since the frame before
void kb_fx_render(kb_fx *fx, const kb_board &board, double t, double dt, rockcat_color *out);
// how many ms after the last render the next one is due: 33, or less when the strobe has to flip before that
int kb_fx_frame_ms(const kb_fx *fx);
// for the tests: from now on every band of the equalizer is that loud (0 to 1), whatever is playing
void kb_fx_pretend_sound(kb_fx *fx, double level);
// for the tests too: what the equalizer makes of sound that is that loud (1 = a loud song), one level per chunk of 23 ms
struct kb_heard {
    double band, loud; // the loudest band and the whole, 0 to 1
};
std::vector<kb_heard> kb_fx_pretend_listen(const std::map<std::string, int> &options, const std::vector<double> &levels);
// every option of that effect as it is stored for this device and profile
std::map<std::string, int> kb_fx_options(uint16_t pid, uint8_t profile, int effect);
std::map<std::string, std::string> kb_fx_texts(uint16_t pid, uint8_t profile, int effect);
// what went wrong with the file of the effect that is on (a gif that is none, a script with a mistake), empty if nothing
// did. the engine writes it where rockcat_effect_text_get(.., "error") finds it
const std::string &kb_fx_error(const kb_fx *fx);
// writes that down for the gui to show, if it is not what was written down last
void kb_fx_report(kb_fx *fx, uint16_t pid, uint8_t profile);
