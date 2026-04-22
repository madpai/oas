-- OAS init.lua — loaded automatically at startup.
-- Register hooks in the oas_hooks table to respond to game events.
-- All oas.* API functions are available everywhere except on_hud_draw,
-- which is the only hook allowed to call oas.draw_* functions.

oas.log("scripts/init.lua loaded")

-- Load optional extra scripts.
-- Each returns false silently if the file doesn't exist.
-- pcall wraps dofile so a broken script doesn't kill the rest.
local function try_load(path)
    local ok, err = pcall(dofile, path)
    if not ok then
        oas.log("error loading " .. path .. ": " .. tostring(err))
    end
end

-- Uncomment to activate example scripts:
-- try_load("scripts/gamemodes/horde.lua")
-- try_load("scripts/weapons/plasma.lua")
