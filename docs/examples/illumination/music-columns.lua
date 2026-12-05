-- The board as a spectrum: every column of keys follows one band of what the computer plays.

use_audio = true

function render(t, dt)
    for i = 1, leds do
        local k = keys[i]
        if k then
            local band = 1 + math.floor(k.x * 23.999)
            local height = audio(band) * 1.6
            -- lit from the bottom up as far as the band is loud, green at the bottom and red at the top
            if 1 - k.y <= height then
                set(i, hsv(0.33 - 0.33 * (1 - k.y), 1, 1))
            else
                set(i, 0, 0, 0.03 + audio() * 0.1)
            end
        end
    end
end
