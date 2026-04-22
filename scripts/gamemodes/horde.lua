-- Horde mode: waves of bots with increasing difficulty.
-- Activate by calling horde.start() from init.lua after loading this script,
-- or by setting oas_hooks directly.

local horde = {}

local wave         = 0
local bots_alive   = 0
local wave_timer   = 0
local WAVE_PAUSE   = 5.0   -- seconds between waves
local between_wave = false

local function count_live_bots(g_unused)
    local n = 0
    for slot = 0, 15 do
        local p = oas.get_player(slot)
        if p and p.is_bot and not p.dead then
            n = n + 1
        end
    end
    return n
end

local function spawn_wave()
    wave = wave + 1
    local count = 2 + wave * 2   -- 4, 6, 8, 10 ... bots per wave
    if count > 16 then count = 16 end
    oas.log(string.format("Horde: wave %d — %d bots", wave, count))
    oas.send_chat("HORDE", string.format("Wave %d incoming! (%d enemies)", wave, count))

    -- Raise bot frag limit so they don't end the match
    oas.set_frag_limit(9999)

    for i = 1, count do
        local slot = oas.add_bot()
        if slot >= 0 then
            -- Scale bot health with wave number
            local hp = 100 + (wave - 1) * 25
            if hp > 400 then hp = 400 end
            oas.set_player_health(slot, hp)
        end
    end
    bots_alive = count
    between_wave = false
end

oas_hooks.on_match_start = function()
    wave = 0
    bots_alive = 0
    wave_timer = 3.0
    between_wave = true
    oas.set_frag_limit(9999)
    oas.send_chat("HORDE", "Survive the waves! Good luck.")
end

oas_hooks.on_tick = function(dt)
    if between_wave then
        wave_timer = wave_timer - dt
        if wave_timer <= 0 then
            spawn_wave()
        end
    else
        -- Check if all bots are dead
        local alive = count_live_bots()
        if alive == 0 and bots_alive > 0 then
            bots_alive = 0
            between_wave = true
            wave_timer = WAVE_PAUSE
            oas.send_chat("HORDE", string.format("Wave %d cleared! Next wave in %ds", wave, math.floor(WAVE_PAUSE)))
        end
    end
end

oas_hooks.on_player_death = function(victim, attacker, weapon)
    local p = oas.get_player(victim)
    if p and p.is_bot then
        bots_alive = bots_alive - 1
        if bots_alive < 0 then bots_alive = 0 end
    else
        -- Human died — check if all humans are dead (game over)
        local humans_alive = 0
        for slot = 0, 15 do
            local pl = oas.get_player(slot)
            if pl and not pl.is_bot and not pl.dead then
                humans_alive = humans_alive + 1
            end
        end
        if humans_alive == 0 then
            oas.send_chat("HORDE", string.format("Game over! You survived %d waves.", wave))
            oas.end_match(-1, 0)
        end
    end
end

oas_hooks.on_hud_draw = function(sw, sh, local_slot)
    local label = between_wave
        and string.format("Next wave in %.0fs", math.max(0, wave_timer))
        or  string.format("Wave %d  |  %d bots remaining", wave, math.max(0, bots_alive))
    local w = oas.measure_text(label, 22)
    local rx = math.floor(sw/2 - w/2 - 8)
    oas.draw_rect(rx, 14, w + 16, 30, 0, 0, 0, 160)
    oas.draw_text(label, math.floor(sw/2 - w/2), 18, 22, 255, 200, 60, 255)
end

horde.start = function()
    oas.log("Horde mode activated")
end

return horde
