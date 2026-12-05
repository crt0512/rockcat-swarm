-- Every key press leaves a spark that fades, on top of the profile's colours dimmed down.
-- Pick this file under ILLUMINATION > Enable Effects Engine > Lua script.

local glow = {}

function key(i, down, t)
    if down then glow[i] = 1 end
end

function render(t, dt)
    for i = 1, leds do
        if keys[i] then
            local r, g, b = get(i)
            local v = glow[i] or 0
            -- a slow wash of colour across the board, so it is not dead when nobody types
            local wr, wg, wb = hsv(keys[i].x * 0.3 + t * 0.05, 1, 0.25)
            set(i, r * 0.2 + wr + v, g * 0.2 + wg + v, b * 0.2 + wb + v)
            glow[i] = v > 0.01 and v * math.exp(-dt * 4) or nil
        end
    end
end
