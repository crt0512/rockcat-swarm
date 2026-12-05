// see kb_gif.h. a small gif decoder and no library: the format is small and old enough for that. a screen, a palette, then
// pictures that each cover a part of the screen, packed with lzw. written from the GIF89a specification

#include "kb_gif.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace {

// bigger than anybody needs for a keyboard, small enough that a broken header cant ask for all the memory there is
constexpr int MAX_SIDE = 4096, MAX_FRAMES = 2000;
constexpr size_t MAX_FILE = 64u << 20;

struct reader {
    const std::vector<uint8_t> &d;
    size_t at = 0;
    bool ok = true;
    int byte()
    {
        if (at >= d.size()) {
            ok = false;
            return 0;
        }
        return d[at++];
    }
    int word()
    {
        int lo = byte();
        return lo | (byte() << 8);
    }
    void skip(size_t n)
    {
        if (at + n > d.size())
            ok = false;
        at = std::min(d.size(), at + n);
    }
    // the data of a block comes in pieces of up to 255 bytes, a piece of 0 ends it
    std::vector<uint8_t> pieces()
    {
        std::vector<uint8_t> out;
        for (int n = byte(); ok && n; n = byte()) {
            if (at + static_cast<size_t>(n) > d.size()) {
                ok = false;
                break;
            }
            out.insert(out.end(), d.begin() + static_cast<long>(at), d.begin() + static_cast<long>(at) + n);
            at += static_cast<size_t>(n);
        }
        return out;
    }
};

// lzw the gif way: codes grow from min + 1 bits up to 12, a clear code starts the table over. out gets at most want
// palette numbers, whatever a broken stream has beyond that is dropped
bool unpack(const std::vector<uint8_t> &in, int min_bits, std::vector<uint8_t> &out, size_t want)
{
    if (min_bits < 2 || min_bits > 8)
        return false;
    const int clear = 1 << min_bits, end = clear + 1;
    static thread_local std::vector<uint16_t> prefix(4096);
    static thread_local std::vector<uint8_t> suffix(4096), stack(4097);
    int bits = min_bits + 1, next = end + 1, old = -1;
    unsigned hold = 0;
    int held = 0;
    size_t pos = 0;
    uint8_t first = 0;
    out.clear();
    out.reserve(want);
    while (out.size() < want) {
        while (held < bits) {
            if (pos >= in.size())
                return !out.empty();
            hold |= static_cast<unsigned>(in[pos++]) << held;
            held += 8;
        }
        int code = static_cast<int>(hold & ((1u << bits) - 1));
        hold >>= bits;
        held -= bits;
        if (code == clear) {
            bits = min_bits + 1;
            next = end + 1;
            old = -1;
            continue;
        }
        if (code == end)
            break;
        if (old < 0) {
            if (code >= clear)
                return false;
            out.push_back(static_cast<uint8_t>(code));
            first = static_cast<uint8_t>(code);
            old = code;
            continue;
        }
        int top = 0, c = code;
        if (c >= next) {
            // the one case where a code is used before it is in the table: its the old string plus its own first letter
            if (c > next)
                return false;
            stack[static_cast<size_t>(top++)] = first;
            c = old;
        }
        while (c >= clear) {
            if (c >= 4096 || top >= 4096)
                return false;
            stack[static_cast<size_t>(top++)] = suffix[static_cast<size_t>(c)];
            c = prefix[static_cast<size_t>(c)];
        }
        first = static_cast<uint8_t>(c);
        stack[static_cast<size_t>(top++)] = first;
        while (top > 0 && out.size() < want)
            out.push_back(stack[static_cast<size_t>(--top)]);
        if (next < 4096) {
            prefix[static_cast<size_t>(next)] = static_cast<uint16_t>(old);
            suffix[static_cast<size_t>(next)] = first;
            ++next;
            if (next == (1 << bits) && bits < 12)
                ++bits;
        }
        old = code;
    }
    return true;
}

// the screen (w x h, r g b a) shrunk to the small picture: every small pixel is the average of what lies under it.
// see-through counts as black, a keyboard has nothing behind its lights
std::vector<uint8_t> shrink(const std::vector<uint8_t> &screen, int w, int h)
{
    std::vector<uint8_t> out(static_cast<size_t>(kb_gif::W * kb_gif::H * 3));
    for (int y = 0; y < kb_gif::H; ++y) {
        const int y0 = y * h / kb_gif::H, y1 = std::max(y0 + 1, (y + 1) * h / kb_gif::H);
        for (int x = 0; x < kb_gif::W; ++x) {
            const int x0 = x * w / kb_gif::W, x1 = std::max(x0 + 1, (x + 1) * w / kb_gif::W);
            unsigned long sum[3] = {0, 0, 0}, n = 0;
            for (int sy = y0; sy < y1 && sy < h; ++sy)
                for (int sx = x0; sx < x1 && sx < w; ++sx) {
                    const uint8_t *p = &screen[static_cast<size_t>((sy * w + sx) * 4)];
                    for (int c = 0; c < 3; ++c)
                        sum[c] += static_cast<unsigned long>(p[c]) * p[3] / 255;
                    ++n;
                }
            for (int c = 0; c < 3; ++c)
                out[static_cast<size_t>((y * kb_gif::W + x) * 3 + c)] = static_cast<uint8_t>(n ? sum[c] / n : 0);
        }
    }
    return out;
}

} // namespace

void kb_gif::at(double seconds, double x, double y, double *r, double *g, double *b) const
{
    *r = *g = *b = 0;
    if (frames.empty())
        return;
    double into = length > 0 ? std::fmod(seconds, length) : 0;
    if (into < 0)
        into += length;
    size_t f = 0;
    while (f + 1 < frames.size() && into >= frames[f].seconds) {
        into -= frames[f].seconds;
        ++f;
    }
    const int px = std::min(W - 1, std::max(0, static_cast<int>(x * W))), py = std::min(H - 1, std::max(0, static_cast<int>(y * H)));
    const uint8_t *p = &frames[f].rgb[static_cast<size_t>((py * W + px) * 3)];
    *r = p[0] / 255.0;
    *g = p[1] / 255.0;
    *b = p[2] / 255.0;
}

kb_gif kb_gif_load(const std::string &path)
{
    kb_gif gif;
    std::vector<uint8_t> data;
    FILE *f = path.empty() ? nullptr : std::fopen(path.c_str(), "rb");
    if (!f) {
        gif.error = path.empty() ? "no file picked" : "cannot open the file";
        return gif;
    }
    uint8_t chunk[65536];
    size_t n = 0;
    while ((n = std::fread(chunk, 1, sizeof chunk, f)) > 0 && data.size() <= MAX_FILE)
        data.insert(data.end(), chunk, chunk + n);
    std::fclose(f);
    if (data.size() > MAX_FILE) {
        gif.error = "the file is bigger than 64 MB";
        return gif;
    }
    if (data.size() < 13 || (std::memcmp(data.data(), "GIF89a", 6) != 0 && std::memcmp(data.data(), "GIF87a", 6) != 0)) {
        gif.error = "not a gif";
        return gif;
    }
    reader in{data};
    in.at = 6;
    const int w = in.word(), h = in.word(), flags = in.byte();
    in.skip(2); // background colour and pixel shape, neither matters here
    if (w < 1 || h < 1 || w > MAX_SIDE || h > MAX_SIDE) {
        gif.error = "the picture is bigger than 4096 pixels a side";
        return gif;
    }
    gif.width = w;
    gif.height = h;
    uint8_t global[256 * 3] = {};
    bool has_global = flags & 0x80;
    if (has_global) {
        const size_t count = static_cast<size_t>(3 << ((flags & 7) + 1));
        if (in.at + count > data.size()) {
            gif.error = "the file ends in the middle";
            return gif;
        }
        std::memcpy(global, &data[in.at], count);
        in.skip(count);
    }
    std::vector<uint8_t> screen(static_cast<size_t>(w) * static_cast<size_t>(h) * 4, 0), before, numbers;
    // what the control block in front of a picture says about it
    int delay = 10, see_through = -1, dispose = 0;
    while (in.ok && static_cast<int>(gif.frames.size()) < MAX_FRAMES) {
        const int kind = in.byte();
        if (!in.ok || kind == 0x3b)
            break;
        if (kind == 0x21) {
            const int label = in.byte();
            if (label == 0xf9) {
                const std::vector<uint8_t> c = in.pieces();
                if (c.size() >= 4) {
                    dispose = (c[0] >> 2) & 7;
                    delay = c[1] | (c[2] << 8);
                    see_through = (c[0] & 1) ? c[3] : -1;
                }
            } else {
                in.pieces();
            }
            continue;
        }
        if (kind != 0x2c)
            break;
        const int left = in.word(), top = in.word(), fw = in.word(), fh = in.word(), fflags = in.byte();
        uint8_t local[256 * 3];
        const uint8_t *palette = global;
        if (fflags & 0x80) {
            const size_t count = static_cast<size_t>(3 << ((fflags & 7) + 1));
            if (in.at + count > data.size())
                break;
            std::memset(local, 0, sizeof local);
            std::memcpy(local, &data[in.at], count);
            in.skip(count);
            palette = local;
        }
        const int min_bits = in.byte();
        const std::vector<uint8_t> packed = in.pieces();
        if (!in.ok || fw < 1 || fh < 1 || fw > MAX_SIDE || fh > MAX_SIDE)
            break;
        if (!unpack(packed, min_bits, numbers, static_cast<size_t>(fw) * static_cast<size_t>(fh)))
            break;
        if (dispose == 3)
            before = screen;
        // interlaced pictures come as every 8th line, then the ones in between, in four rounds
        const bool laced = fflags & 0x40;
        static const int start[4] = {0, 4, 2, 1}, step[4] = {8, 8, 4, 2};
        size_t i = 0;
        for (int pass = 0; pass < (laced ? 4 : 1); ++pass)
            for (int y = laced ? start[pass] : 0; y < fh; y += laced ? step[pass] : 1)
                for (int x = 0; x < fw; ++x, ++i) {
                    if (i >= numbers.size())
                        break;
                    const int sx = left + x, sy = top + y, c = numbers[i];
                    if (sx < 0 || sy < 0 || sx >= w || sy >= h || c == see_through)
                        continue;
                    uint8_t *p = &screen[static_cast<size_t>((sy * w + sx) * 4)];
                    p[0] = palette[c * 3];
                    p[1] = palette[c * 3 + 1];
                    p[2] = palette[c * 3 + 2];
                    p[3] = 255;
                }
        // browsers show a delay of 0 or 1 hundredth as a tenth of a second, so thats what people expect
        const double seconds = delay < 2 ? 0.1 : delay / 100.0;
        gif.frames.push_back({shrink(screen, w, h), seconds});
        gif.length += seconds;
        // what happens to this picture before the next one: 2 = its part of the screen goes empty, 3 = back to before
        if (dispose == 2) {
            for (int y = std::max(0, top); y < std::min(h, top + fh); ++y)
                for (int x = std::max(0, left); x < std::min(w, left + fw); ++x)
                    std::memset(&screen[static_cast<size_t>((y * w + x) * 4)], 0, 4);
        } else if (dispose == 3 && before.size() == screen.size()) {
            screen = before;
        }
        delay = 10;
        see_through = -1;
        dispose = 0;
    }
    if (gif.frames.empty())
        gif.error = "no picture in the file";
    return gif;
}
