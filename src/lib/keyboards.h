// what a keyboard looks like: per regional layout, every key with its name, its led and where it sits on the picture
// the tables are generated out of Swarms kb_matrix.xml files (tools/assets/kbmatrix.py), one .inc per keyboard in keyboards/
#pragma once

#include "rockcat/rockcat.h"

// a key that isnt a box on the picture (ISO enter, thumb keys): its outline, out of the POLYGON in Swarms kb_matrix.xml
struct key_outline {
    const char *name;
    int points;
    int xy[2 * 12];
};

struct keyboard_region {
    int id;           // ROCCATs number for the layout: 0 US, 1 DE, 3 FR, 5 nordic, 14 CZ
    const char *name;
    const rockcat_key *keys;
    int count;
    const key_outline *outlines = nullptr;
    int outline_count = 0;
};

// a light of a board that has a few big ones and not one per key (Skeltr): its outline on the picture, in the coordinates of
// the keys. 0 points = the light under all the keys
struct light_zone {
    int points;
    int xy[2 * 8];
};

struct keyboard_layout {
    const keyboard_region *regions;
    int region_count;
    // the coordinate space the key positions live in (the size of Swarms smallest picture set, 1024x768/). any keyboard picture gets stretched onto it
    int picture_width, picture_height;
    // one per led, nullptr on every board where a led is a key (or where there is none)
    const light_zone *zones = nullptr;
    int zone_count = 0;
};

extern const keyboard_layout RYOS_MK_FX_KEYBOARD;
