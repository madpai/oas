-- Plasma rifle — rapid-fire hitscan with moderate damage.
-- Registers as weapon slot 5 (first custom slot after the five built-ins).
-- To activate: call plasma.register() from init.lua.

local plasma = {}

function plasma.register()
    local slot = oas.register_weapon({
        name         = "Plasma Rifle",
        damage       = 18,
        rof          = 0.08,          -- 12.5 shots/sec
        fire_mode    = "hitscan",
        spread       = 0.025,
        pellets      = 1,
        ammo_per_shot= 1,
        color        = { r = 60, g = 120, b = 255 },
    })
    oas.log(string.format("Plasma Rifle registered at slot %d", slot))
    plasma.slot = slot
    return slot
end

return plasma
