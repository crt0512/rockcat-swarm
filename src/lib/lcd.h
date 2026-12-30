// the text on a keyboard with an LCD (Valo). the keyboard forgets it without power and knows neither the time nor how busy the pc is, so whoever runs
// the engine keeps sending it
#pragma once

#include "internal.h"

#include <array>
#include <functional>
#include <memory>

using lcd_rows = std::array<std::string, ROCKCAT_LCD_ROWS>; // ROCKCAT_LCD_WIDTH characters each, always

// what a family has to bring for that (family_ops::lcd)
struct lcd_ops {
    // both rows, there at once. path = the hidraw node. ROCKCAT_ERR_BUSY = not now, ask again
    int (*show)(const std::string &path, const lcd_rows &rows);
    // could show() work, a rockcat_lcd_driver
    int (*state)(const std::string &path);
    // how many ms the keyboard wants to be left alone after saying that, 0 = no need
    int (*quiet)(const uint8_t *in, int n);
    // whats on it when nobody sent anything
    lcd_rows idle;
};

// runs on a thread of its own: sending takes a fifth of a second and the macro keys shouldnt have to wait for it
class lcd_show {
public:
    lcd_show(const device_desc *desc, const std::string &path);
    // puts the idle text back when there was something on it that would stand still from now on, like the time
    ~lcd_show();
    void at(int profile, int layer);
    void heard(const uint8_t *in, int n);

    // the tests look here, for a pretend keyboard
    static std::function<void(const lcd_rows &)> listen;

private:
    struct inside;
    std::unique_ptr<inside> in;
};
