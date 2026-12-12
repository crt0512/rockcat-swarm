// the letters of the banner effect, in two sizes. tiny has 4 rows: thats how many rows of a keyboard have a key everywhere,
// the F keys have holes between them and the bottom row is mostly space bar. tall has 5 and looks better where it fits
#pragma once

#include <string>
#include <vector>

struct kb_glyph {
    int width, height;
    const char *rows; // height times width characters, top row first, # = lit
};

// utf-8 in, one glyph per letter out. small letters come out big, accents get dropped (the german ones stay), and what
// the font does not have is a question mark. a space is a glyph with nothing lit
std::vector<kb_glyph> kb_font_text(const std::string &text, bool tall);
