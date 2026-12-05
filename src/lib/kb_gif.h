// a gif as the keyboard effects want it: every frame shrunk to a small picture, with how long it stays
#pragma once

#include <cstdint>
#include <string>
#include <vector>

struct kb_gif {
    // every frame is W x H pixels of r g b, small on purpose: a keyboard has about 22 x 6 keys to show it on
    static constexpr int W = 66, H = 24;
    struct frame {
        std::vector<uint8_t> rgb; // W * H * 3
        double seconds;           // how long it shows
    };
    std::vector<frame> frames;
    double length = 0; // all frames together, seconds
    int width = 0, height = 0; // what the file had
    std::string error;         // why there are no frames, empty if there are

    // the colour at x, y (0 to 1 each) at that time into the animation, 0 to 1 per channel
    void at(double seconds, double x, double y, double *r, double *g, double *b) const;
};

// reads the whole file. never throws: a file that is no gif (or too big, or broken) comes back without frames and
// says why in error
kb_gif kb_gif_load(const std::string &path);
