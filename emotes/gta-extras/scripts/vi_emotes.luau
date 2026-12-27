-- VI Emotes for VISE (GTA VI 1.0.2.1)
--
-- A port of the RDR2 "Emote Wheel" mod: a Fortnite-style wheel of 8 emotes per page, the
-- RDR2 mod's own 115 emotes (their real body animations, played by the vi-emotes-pose.asi
-- plugin), their intro + loop music, walking emotes, and NPC sync: the people around you
-- dance your emote with you, in time, and keep dancing when you walk away.
--
--   B (hold)            open the wheel, release B to play the highlighted emote
--   B (tap)             stop the emote, or play the last one again
--   In the wheel        1-8 pick a slot, 0 clears it (release = nothing happens),
--                       MOUSE WHEEL, COMMA / PERIOD or PAGE UP / PAGE DOWN change page,
--                       the mouse (with vise-mnk mouse look) or the right stick aims
--   Controller          hold D-pad LEFT to open the wheel, right stick aims,
--                       LB / RB (L1 / R1) change page, B (Circle) cancels, Y (Triangle) toggles NPC sync,
--                       release D-pad LEFT to play; tap D-pad LEFT stops / repeats last emote
--   Y                   NPC sync: people nearby dance your emote with you; Y again stops them
--   W during a walking emote (marked "W" in the wheel) walks while you dance;
--   any other move (A, S, D, SPACE) ends the emote.
--
-- Keys avoid VODKA's own keyboard bindings and vise-mnk (I/J/K/L turn the camera there).
-- VISE menu: Insert > Extensions & Custom Menus > VI Emotes.
-- Emotes: scripts/lib/vi_emotes_rdr.luau (made by rdr_to_vian.py). Media: scripts/vi_emotes/rdr/.
-- Body animations: scripts/vi_emotes/poses/*.vian + plugins/vi-emotes-pose.asi. Without the
-- plugin (or if it cannot pose a ped) each emote falls back to a GTA dance.

local RDR = require("vi_emotes_rdr")
local has_icons, ICON_ATLAS = pcall(require, "vi_emotes_icons")
local has_list, OLD_LIST = pcall(require, "vi_emotes_list")
local has_fn, FN_LIST = false, nil

local has_bridge, MenuBridge = pcall(require, "menu_bridge")
if not has_bridge then
    MenuBridge = nil
end

local TAG = "[VI Emotes] "
local SLOTS = 8
local HOLD_OPEN_S = 0.18
local UI_DIR = "vi_emotes/ui/"
local DEFAULT_DANCE = 0xAF92DD46 -- stand_dance_techno_high: stand-in when there is no body animation
local RDR_DIR = "vi_emotes/rdr/"
local FN_DIR = "vi_emotes/fortnite/"
local MUSIC_DIR = "vi_emotes/music/"
local SETTINGS_VERSION = 15
local MUSIC_GAIN = 0.55       -- overall music level (the menu volume multiplies this)
local WALK_SPEED = 1.4        -- metres a second of GTA's walk (move rate 1)
local RESCAN_INTERVAL = 1.0   -- seconds between full-area NPC rescans while sync is active

-- ---------------------------------------------------------------------------
-- Settings (saved in scripts/.data/vi_emotes.json)
-- ---------------------------------------------------------------------------

local DEFAULTS = {
    version = SETTINGS_VERSION,
    wheel_key = "B",
    wheel_key_mod = "",      -- optional 2nd KB/Mouse key for combo (e.g. "LALT", "LCTRL", "" = single key)
    sync_key = "Y",
    pad_button = "RS",
    pad_mod = "DPAD_LEFT",   -- conflict-free default combo (D-Pad Left + RS/R3): never clashes with GTA VI, Kerosene, Menyoo, or VISE Menu
    pad_page_mode = "BUMPERS", -- "BUMPERS" (L1/R1, default) or "TRIGGERS" (L2/R2)
    use_pose = true,         -- the RDR2 body animations (vi-emotes-pose plugin)
    party_auto = false,      -- people nearby join in by themselves when you dance
    conga_key = "C",         -- Conga Line in the wheel (KB/Mouse)
    conga_pad = "DPAD_UP",   -- Conga Line in the wheel (pad)
    conga_key_mod = "",      -- optional 1st key of a Conga Line combo (KB/Mouse)
    conga_pad_mod = "RS",    -- 1st button of the Conga Line combo (pad): RS/R3 + D-Pad Up
    conga_anywhere = true,   -- the Conga Line key / combo also works with the wheel closed
    quick_party = false,     -- Y (pad) / the Party key (KB/Mouse) toggles Party Mode during an emote without the wheel (off by default)
    sync_radius = 500,       -- metres (full streaming radius)
    sync_max = 500,          -- people at most (full rendered crowd)
    cancel_on_move = true,
    lock_rotation = true,    -- the character keeps facing where the emote started when you turn the camera
    music = true,            -- play the emote's music
    music_volume = 1.0,      -- 0.25 .. 2
    music_walls = false,     -- walls between you and the dancers muffle the party music
    hide_guest_weapons = true, -- people dancing with you put their weapon out of sight
    party_music_follow = true,-- in Party Mode, music keeps following the player after detaching (OFF = anchored where you danced)
    ui_sounds = true,        -- wheel tick / open / play sounds
    slow_wheel = false,      -- slow motion while the wheel is open (off by default)
    show_hud = false,        -- bottom status banner showing active emote and dancing NPC count
    hide_wheel_cursor = true,-- hide the radial mouse cursor dot on the emote wheel (ON = hidden by default)
    group_wait_toast = false,-- popup when waiting for a group emote partner (off by default)
    party_group_toast = false,-- popup when Party Mode turns off for a group emote (off by default)
    wheel_in_vehicle = false,-- allow opening the emote wheel inside vehicles (off by default to keep car radio clean)
    block_scripted_cam = true,-- block the emote wheel during cutscenes and scripted/focus cameras (on by default)
    quick_tap = false,       -- tap the wheel button to stop or replay the last emote (off by default: hold-only wheel)
    extra_pages = false,     -- also the GTA dances and the Fortnite-track pages of the first versions
    wheel_style = "FORTNITE",-- "FORTNITE" (modern radial wheel extracted from FN) or "CLASSIC" (legacy RDR2 wheel)
}

local settings = {}
-- v1.2.1 additions live in one table: the main chunk is at Luau's 200-local limit
local vx: any = {}
for k, v in pairs(DEFAULTS) do
    settings[k] = v
end

local function load_settings()
    local ok, saved = pcall(vise.storage.get, "settings")
    if ok and type(saved) == "table" then
        local version = tonumber(saved.version) or 1
        for k, v in pairs(saved) do
            if DEFAULTS[k] ~= nil and type(v) == type(DEFAULTS[k]) and k ~= "version" then
                settings[k] = v
            end
        end
        if version < 2 then
            -- version 1 used J / P, which VODKA and vise-mnk already use
            settings.wheel_key = DEFAULTS.wheel_key
        end
        if version < 3 then
            -- version 3 is the RDR2 port: sync key and NPC sync numbers of the RDR2 mod
            if type(saved.party_key) == "string" and saved.party_key ~= "P" and saved.party_key ~= "J" then
                settings.sync_key = saved.party_key
            end
        end
        if version < 5 then
            -- version 5 raises NPC sync radius and crowd limit to full CPed pool
            settings.sync_radius = DEFAULTS.sync_radius
            settings.sync_max = DEFAULTS.sync_max
        end
        if version < 6 then
            -- version 6 disables wheel slow-motion by default
            settings.slow_wheel = false
        end
        if version < 7 then
            -- version 7 hides the bottom active-emote / NPC-count status banner by default
            settings.show_hud = false
        end
        if version < 8 then
            -- version 8 disables the emote wheel inside vehicles by default (avoids car radio conflicts)
            settings.wheel_in_vehicle = false
        end
        if version < 10 then
            -- version 10 keeps original LB/RB (L1/R1) wheel page buttons as default
            settings.pad_page_mode = "BUMPERS"
        end
        if version < 13 then
            -- version 13 sets a conflict-free default pad combo (D-Pad Left + RS/R3) that never
            -- clashes with GTA VI gameplay, Kerosene (R1+Left), Menyoo (R1+Left), or VISE Menu (L1+Left)
            settings.pad_mod = DEFAULTS.pad_mod
            settings.pad_button = DEFAULTS.pad_button
        end
        if version < 15 and settings.conga_pad == "DPAD_UP" and (settings.conga_pad_mod or "") == "" then
            -- version 15: the stock Conga Line pad combo is RS/R3 + D-Pad Up (a custom binding is kept)
            settings.conga_pad_mod = DEFAULTS.conga_pad_mod
        end
    end
    settings.slow_wheel = false -- no longer in the menu (VISE's 1024-value menu cap), so never left on
    if settings.pad_page_mode ~= "TRIGGERS" and settings.pad_page_mode ~= "BUMPERS" then
        settings.pad_page_mode = "BUMPERS"
    end
    if settings.wheel_key_mod == settings.wheel_key then
        settings.wheel_key_mod = ""
    end
    if settings.pad_mod == settings.pad_button then
        settings.pad_mod = ""
    end
    settings.sync_radius = math.clamp(math.floor(settings.sync_radius), 10, 500)
    settings.sync_max = math.clamp(math.floor(settings.sync_max), 1, 500)
    settings.music_volume = math.clamp(settings.music_volume, 0.25, 2.0)
end

local function save_settings()
    settings.version = SETTINGS_VERSION
    pcall(vise.storage.set, "settings", settings)
end

load_settings()
save_settings()

-- ---------------------------------------------------------------------------
-- Catalog
-- ---------------------------------------------------------------------------

local function hash_of(value): number?
    if type(value) == "number" then
        return value
    end
    if type(value) ~= "string" or value == "" then
        return nil
    end
    if string.sub(value, 1, 2) == "0x" or string.sub(value, 1, 2) == "0X" then
        return tonumber(string.sub(value, 3), 16)
    end
    return vise.joaat(value)
end

local function slug(text: string): string
    local s = string.lower(text)
    s = string.gsub(s, "[^%w]+", "_")
    s = string.gsub(s, "^_+", "")
    s = string.gsub(s, "_+$", "")
    return s
end

-- GTA dances: the stand-in for an RDR2 emote with the same name on the Fortnite page,
-- or one of the dances by turns
local fallback_by_name = {}
local fallback_dances = {}
local function collect_dances(list)
    for _, cat in ipairs(list) do
        for _, e in ipairs(cat.emotes or {}) do
            local h = hash_of(e.hash or e.scenario)
            if h then
                local key = slug(tostring(e.label or ""))
                if fallback_by_name[key] == nil then
                    fallback_by_name[key] = h
                end
                if cat.party == true and #fallback_dances < 24 then
                    table.insert(fallback_dances, h)
                end
            end
        end
    end
end
if has_fn and type(FN_LIST) == "table" then
    collect_dances(FN_LIST)
end
if has_list and type(OLD_LIST) == "table" then
    collect_dances(OLD_LIST)
end

local rdr_emotes = {}
for i, e in ipairs(RDR) do
    local label = tostring(e.label or e.id)
    local id = tostring(e.id)
    table.insert(rdr_emotes, {
        label = label,
        id = id,
        kind = "rdr",
        pose = id,
        party = true,
        loop = e.loops ~= false,
        intro_s = tonumber(e.intro_s) or 0,
        loop_s = tonumber(e.loop_s) or 0,
        walk = e.move == true,
        walk_speed = tonumber(e.move_speed) or 0,
        move_pose = e.move_pose or (id .. "_move"),
        forward_only = e.forward_only ~= false,
        intro_wav = if e.intro_wav then RDR_DIR .. id .. "/intro.wav" else nil,
        loop_wav = if e.loop_wav then RDR_DIR .. id .. "/loop.wav" else nil,
        icon = RDR_DIR .. id .. "/icon.png",
        is_new = e.is_new == true,
        is_experimental = e.is_experimental == true,
        group = if type(e.group) == "table" and #e.group > 0 then e.group else nil,
        solo = if type(e.solo) == "string" and e.solo ~= "" then e.solo else nil, -- group emote: pose while nobody is close
        jl_clips = if type(e.jl_clips) == "table" then e.jl_clips else nil, -- character-keyed Jason/Lucia clip overrides
        -- Imported source clips (fn_) never substitute an unrelated native scenario.
        hash = if string.sub(id, 1, 3) == "fn_" then nil else fallback_by_name[slug(label)]
            or (if #fallback_dances > 0 then fallback_dances[(i - 1) % #fallback_dances + 1] else DEFAULT_DANCE),
    })
end

local function scenario_emotes(list)
    local out = {}
    for _, cat in ipairs(list) do
        local cat_emotes = {}
        for _, e in ipairs(cat.emotes or {}) do
            local label = tostring(e.label or e.scenario or "?")
            local h = hash_of(e.hash or e.scenario)
            if h then
                table.insert(cat_emotes, {
                    label = label,
                    id = tostring(e.id or e.scenario or slug(label)),
                    kind = "scenario",
                    hash = h,
                    party = if e.party ~= nil then e.party == true else cat.party == true,
                    loop = e.loop ~= false,
                    music = e.music,
                })
            end
        end
        table.insert(out, { title = string.upper(tostring(cat.label)), emotes = cat_emotes })
    end
    return out
end

local all_emotes = {}
local pages = {}        -- { title, emotes }

local function add_pages(title: string, list)
    local count = math.max(1, math.ceil(#list / SLOTS))
    for p = 1, count do
        local slice = {}
        for i = (p - 1) * SLOTS + 1, math.min(p * SLOTS, #list) do
            table.insert(slice, list[i])
            table.insert(all_emotes, list[i])
        end
        if #slice > 0 then
            table.insert(pages, { title = title, emotes = slice })
        end
    end
end

local function build_pages()
    all_emotes = {}
    pages = {}
    add_pages("EMOTES", rdr_emotes)
    if settings.extra_pages then
        for _, list in ipairs({ if has_fn then FN_LIST else nil, if has_list then OLD_LIST else nil }) do
            if type(list) == "table" then
                for _, cat in ipairs(scenario_emotes(list)) do
                    add_pages(cat.title, cat.emotes)
                end
            end
        end
    end
end

build_pages()
vise.log(TAG .. `{#all_emotes} emotes in {#pages} wheel pages`)

-- ---------------------------------------------------------------------------
-- Shared state (tick handlers write, the HUD reads)
-- ---------------------------------------------------------------------------

local ui = {
    wheel_open = false,
    page = 1,
    slot = nil :: number?,
    toast = "",
    toast_t = 0.0,
    playing = nil :: string?,
    walking = false,
    sync_count = 0,
    music_on = false,
}

local jobs = {}             -- queued work for the worker tick
local current = nil         -- emote the player is doing
local current_posed = false -- ... with its RDR2 body animation (false: a GTA dance)
local current_t = 0.0       -- seconds since it started
local last_emote = nil
local walking = false       -- walking emote: the walking version plays

type GuestState = {
    posed: boolean,
    clip: string?,
    move_clip: string?,
    retry_pose: boolean?,
    retry_at: number?,
    frozen: boolean?,
    freeze_at: number?,
    hp: number?,
    d2: number?,
    at: { number }?,        -- where they dance (the party music comes from there)
}
local guests: { [string]: GuestState } = {}
local guest_list = {}       -- same handles, in order
local injured_until: { [string]: number } = {} -- cooldown for hit/run-over NPCs so they ragdoll/die naturally
local sync_emote = nil      -- what the guests dance
local sync_on = false       -- NPC sync (Y): guests keep dancing after you stop
vx.guest_diag_t = 0      -- Party Mode diagnostics: guest summary every 5 s
vx.fallback_counts = {}
vx.stale_pending = {}  -- guests the plugin says the game stopped animating
vx.stale_stats = { forced = 0, on_screen = 0, near = 0, mid = 0, far = 0 }

local function toast(text: string)
    ui.toast = text
    ui.toast_t = 2.5
end

local function enqueue(job)
    if #jobs < 512 then
        table.insert(jobs, job)
    end
end

local ui_sound_cache: { [string]: string } = {}

local function ui_sound(name: string)
    if not settings.ui_sounds then
        return
    end
    local style = if settings.wheel_style == "CLASSIC" then "C" else "F"
    local key = style .. ":" .. name
    local cached = ui_sound_cache[key]
    if cached then
        pcall(vise.audio.play, cached)
        return
    end
    local candidates = if style == "F"
        then { UI_DIR .. "fn/sfx/" .. name .. ".wav", FN_DIR .. name .. ".wav", UI_DIR .. name .. ".wav" }
        else { FN_DIR .. name .. ".wav", UI_DIR .. name .. ".wav" }
    for _, path in ipairs(candidates) do
        local ok, played = pcall(vise.audio.play, path)
        if ok and played ~= false then
            ui_sound_cache[key] = path
            return
        end
    end
end

-- ---------------------------------------------------------------------------
-- Natives (script tick only)
-- ---------------------------------------------------------------------------

local function call(name: string, sig: string, ...)
    return pcall(vise.native.call, name, sig, ...)
end

local function player_ped(): string?
    local ok, ped = call("PLAYER::PLAYER_PED_ID", "->h")
    if ok and vise.native.handle_valid(ped) then
        return ped
    end
    return nil
end

local function exists(h: string): boolean
    local ok, r = call("ENTITY::DOES_ENTITY_EXIST", "h->b", h)
    return ok and r == true
end

local function coords(h: string): (number?, number?, number?)
    local ok, x, y, z = call("ENTITY::GET_ENTITY_COORDS", "h,b->v3", h, true)
    if ok then
        return x, y, z
    end
    return nil, nil, nil
end

local function heading(h: string): number
    local ok, r = call("ENTITY::GET_ENTITY_HEADING", "h->f32", h)
    if ok and type(r) == "number" and r == r then
        return r
    end
    return 0.0
end

local function flag(name: string, h: string): boolean
    local ok, r = call(name, "h->b", h)
    return ok and r == true
end

local function health(h: string): number?
    local ok, r = call("ENTITY::GET_ENTITY_HEALTH", "h->i32", h)
    if ok and type(r) == "number" then
        return r
    end
    return nil
end

local function in_vehicle(h: string, at_get_in: boolean?): boolean
    local ok, r = call("PED::IS_PED_IN_ANY_VEHICLE", "h,b,b,b->b", h, at_get_in == true, false, false)
    return ok and r == true
end

local function can_emote(h: string): boolean
    return exists(h)
        and not flag("ENTITY::IS_ENTITY_DEAD", h)
        and not in_vehicle(h)
        and not flag("PED::IS_PED_RAGDOLL", h)
        and not flag("PED::IS_PED_FALLING", h)
        and not flag("PED::IS_PED_SWIMMING", h)
        and not flag("ENTITY::IS_ENTITY_IN_AIR", h)
        and not flag("PED::IS_PED_CLIMBING", h)
        and not flag("PED::_IS_PED_CLIMBING_LADDER", h)
end

-- Levels out any residual pitch/roll tilt (e.g. from lying on a beach towel/lounger or leaning)
local function level_upright(h: string): boolean
    local ok, rx, ry = call("ENTITY::GET_ENTITY_ROTATION", "h,i32->v3", h, 2)
    if ok and type(rx) == "number" and type(ry) == "number" and (math.abs(rx) > 0.08 or math.abs(ry) > 0.08) then
        call("ENTITY::SET_ENTITY_HEADING", "h,f32->", h, heading(h))
        return true
    end
    return false
end

local function is_attached_blocking(h: string): boolean
    return flag("ENTITY::IS_ENTITY_ATTACHED_TO_ANY_VEHICLE", h)
        or flag("ENTITY::IS_ENTITY_ATTACHED_TO_ANY_PED", h)
end

local function is_in_scenario(h: string): boolean
    return flag("PED::IS_PED_USING_ANY_SCENARIO", h)
        or flag("TASK::IS_PED_ACTIVE_IN_SCENARIO", h)
end

local function can_recruit_guest(h: string): boolean
    if not exists(h)
        or flag("ENTITY::IS_ENTITY_DEAD", h)
        or in_vehicle(h)
        or is_attached_blocking(h)
        or flag("PED::IS_PED_RAGDOLL", h)
        or flag("PED::IS_PED_FALLING", h)
        or flag("PED::IS_PED_SWIMMING", h)
        or flag("PED::IS_PED_CLIMBING", h)
        or flag("PED::_IS_PED_CLIMBING_LADDER", h)
    then
        return false
    end
    -- Allow NPCs sitting/lying on chairs, benches, loungers, or scenario props even if flagged in-air.
    if flag("ENTITY::IS_ENTITY_ATTACHED_TO_ANY_OBJECT", h) or is_in_scenario(h) then
        return true
    end
    return not flag("ENTITY::IS_ENTITY_IN_AIR", h)
end

-- Disables post-pose Arm IK and Head/Camera Look-At IK while a posed emote is playing
-- so rotating the camera cannot hijack or twist the character's arms and head.
local function set_ik_enabled(h: string, on: boolean)
    call("PED::SET_PED_CAN_ARM_IK", "h,b->", h, on)
    call("PED::SET_PED_CAN_HEAD_IK", "h,b->", h, on)
    call("PED::SET_PED_CAN_USE_AUTO_CONVERSATION_LOOKAT", "h,b->", h, on)
    if not on then
        call("TASK::TASK_CLEAR_LOOK_AT", "h->", h)
    end
end

-- Re-asserted EVERY frame while a posed emote plays: GTA VI stores "no ambient / base idle /
-- gesture anims" as per-frame ped reset bits (component +0xE58, bits 16 and 35), so setting them only
-- every 0.15 s left ~8 of 9 frames open and the standing idle stances (crossed arms, hands on hips...)
-- still kicked in under the emote and twisted the arm helpers on the next switch.
function vx.hold_idle_block(h: string)
    call("PED::SET_PED_CAN_PLAY_AMBIENT_ANIMS", "h,b->", h, false)
    call("PED::SET_PED_CAN_PLAY_AMBIENT_BASE_ANIMS", "h,b->", h, false)
    call("PED::SET_PED_CAN_PLAY_GESTURE_ANIMS", "h,b->", h, false)
end

-- The standing idle stances are not "ambient anims": GTA VI drives them from two persistent ped
-- config flags (ePedScriptConfigFlags, names read from the game's own enum table):
-- 739 PCF_BlockFidgets and 903 PCF_IgnorePlayWaitStancesInPlace. Held on while a posed emote
-- plays, and put back to what they were when it ends.
vx.IDLE_CFG = { 739, 903 }
vx.idle_cfg_ped = nil
vx.idle_cfg_prev = {}

function vx.idle_cfg_restore()
    local h = vx.idle_cfg_ped
    vx.idle_cfg_ped = nil
    if h and exists(h) then
        for _, id in ipairs(vx.IDLE_CFG) do
            call("PED::SET_PED_CONFIG_FLAG", "h,i32,b->", h, id, vx.idle_cfg_prev[id] == true)
        end
    end
end

function vx.idle_cfg_hold(h: string)
    if vx.idle_cfg_ped ~= h then
        vx.idle_cfg_restore()
        vx.idle_cfg_ped = h
        for _, id in ipairs(vx.IDLE_CFG) do
            local ok, v = call("PED::GET_PED_CONFIG_FLAG", "h,i32->b", h, id)
            vx.idle_cfg_prev[id] = ok and v == true
        end
    end
    for _, id in ipairs(vx.IDLE_CFG) do
        call("PED::SET_PED_CONFIG_FLAG", "h,i32,b->", h, id, true)
    end
end

-- Disables GTA VI ambient/fidget/gesture idle overlays on the player during posed emotes
-- so standing idle fidgets (after ~10-15s) never distort shoulder/forearm helper channels.
local function set_player_anim_lock(h: string, locked: boolean)
    call("PED::SET_PED_CAN_PLAY_AMBIENT_ANIMS", "h,b->", h, not locked)
    call("PED::SET_PED_CAN_PLAY_AMBIENT_BASE_ANIMS", "h,b->", h, not locked)
    call("PED::SET_PED_CAN_PLAY_GESTURE_ANIMS", "h,b->", h, not locked)
    if locked then
        call("PED::_RESET_PED_GESTURE_ANIMS", "h->", h)
        call("TASK::CLEAR_PED_SECONDARY_TASK", "h->", h)
    end
end

-- what ends the player's emote besides can_emote: fighting, shooting, jumping, climbing
local function busy(h: string): boolean
    return flag("PED::IS_PED_IN_MELEE_COMBAT", h)
        or flag("PED::IS_PED_SHOOTING", h)
        or flag("PED::IS_PED_JUMPING", h)
        or flag("PED::IS_PED_CLIMBING", h)
end

local function start_scenario(ped: string, hash: number): boolean
    local ok = call(
        "TASK::TASK_START_SCENARIO_IN_PLACE_HASH",
        "h,u32,i32,b,u32,f32,b->",
        ped, hash, -1, true, 0, heading(ped), false
    )
    return ok
end

local function clear_tasks(ped: string, immediate: boolean)
    if immediate then
        call("TASK::CLEAR_PED_TASKS_IMMEDIATELY", "h,b,b->", ped, false, false)
    else
        call("TASK::CLEAR_PED_TASKS", "h,b->", ped, false)
    end
end

local walk_mbr: number? = nil
local walk_rate_ov = 1.0

local function move_blend_for_speed(ped: string, speed: number): number
    local target = if speed > 0.05 then speed else WALK_SPEED
    local ok, mbr = call("PED::_PED_GET_MOVE_BLEND_RATIO_FOR_SPEED", "h,f32->f32", ped, target)
    if ok and type(mbr) == "number" and mbr == mbr and mbr > 0.05 and mbr <= 3.0 then
        return math.clamp(mbr, 1.0, 2.65)
    end
    return math.clamp(target / WALK_SPEED, 1.0, 2.60)
end

local function clear_walk(ped: string)
    call("PED::_CLEAR_PED_MAX_MOVE_BLEND_RATIO", "h->", ped)
    call("PED::_CLEAR_PED_MOVE_RATE_OVERRIDE", "h->", ped)
    call("PED::SET_PED_MOVE_RATE_OVERRIDE", "h,f32->", ped, 1.0)
    walk_mbr = nil
    walk_rate_ov = 1.0
end

local function prime_walk(ped: string, target_speed: number)
    local spd = if target_speed > 0.05 then target_speed else WALK_SPEED
    if spd <= WALK_SPEED then
        -- Keep full walk gait (1.0) so RAGE's step-up and slope locomotion stays smooth on
        -- uneven surfaces, and scale ground pace once via a constant move rate override.
        walk_mbr = 1.0
        walk_rate_ov = math.clamp(spd / WALK_SPEED, 0.15, 1.0)
    else
        -- Above walk speed: let RAGE's exact blend ratio set the jog pace with neutral 1.0 rate
        -- so ground speed matches the emote without double-scaling or speeding up the dance.
        walk_mbr = move_blend_for_speed(ped, spd)
        walk_rate_ov = 1.0
    end
    call("PED::SET_PED_MAX_MOVE_BLEND_RATIO", "h,f32->", ped, walk_mbr :: number)
    call("PED::SET_PED_MOVE_RATE_OVERRIDE", "h,f32->", ped, walk_rate_ov)
end

local function time_scale(v: number)
    call("MISC::SET_TIME_SCALE", "f32->", v)
end

-- GET_PED_NEARBY_PEDS writes a pointer to a managed script array:
-- +0x10 element count, +0x28 the 16-byte entity handles.
local function nearby_peds(ped: string): { string }
    local out = {}
    local cell = buffer.create(64)
    local ok = call("PED::GET_PED_NEARBY_PEDS", "h,buf,i32->", ped, cell, -1)
    if not ok then
        return out
    end
    local lo = buffer.readu32(cell, 0)
    local hi = buffer.readu32(cell, 4)
    local addr = hi * 4294967296 + lo
    if addr < 0x10000 then
        return out
    end
    local header = vise.memory.read(addr, 0x30)
    if not header then
        return out
    end
    local count = buffer.readu32(header, 0x10)
    if buffer.readu32(header, 0x14) ~= 0 or count == 0 or count > 512 then
        return out
    end
    local items = vise.memory.read(addr + 0x28, count * 16)
    if not items then
        return out
    end
    for i = 0, count - 1 do
        local h = buffer.readstring(items, i * 16, 16)
        if vise.native.handle_valid(h) then
            table.insert(out, h)
        end
    end
    return out
end

-- ---------------------------------------------------------------------------
-- Body animations: the vi-emotes-pose.asi plugin
-- ---------------------------------------------------------------------------

local pose = {
    ready = false,          -- the plugin answered
    music_ready = false,    -- v1.0.3+: built-in XAudio2 pausable music player
    hello_t = 0.0,
    hellos = 0,
}

local game_paused = false
local plugin_paused = false
local resume_grace_t = 0.0

local function is_game_paused(): boolean
    return game_paused or plugin_paused
end

local function set_pause_state(p: boolean)
    if game_paused == p then
        return
    end
    game_paused = p
    pcall(vise.events.emit, "vi_emotes:pose", { cmd = "pause", paused = if p then "1" else "0" })
end

-- Precomputed byte<->hex lookup tables (zero closure allocations in Party Mode scan/pose hot paths)
vx.BYTE_HEX = {}
vx.HEX_BYTE = {}
for bi = 0, 255 do
    local hx = string.format("%02x", bi)
    local ch = string.char(bi)
    vx.BYTE_HEX[bi] = hx
    vx.HEX_BYTE[hx] = ch
    vx.HEX_BYTE[string.upper(hx)] = ch
end

function vx.decode_hex16(hex: string): string?
    if #hex ~= 32 then
        return nil
    end
    local hb = vx.HEX_BYTE
    local b1 = hb[string.sub(hex, 1, 2)]
    local b2 = hb[string.sub(hex, 3, 4)]
    local b3 = hb[string.sub(hex, 5, 6)]
    local b4 = hb[string.sub(hex, 7, 8)]
    local b5 = hb[string.sub(hex, 9, 10)]
    local b6 = hb[string.sub(hex, 11, 12)]
    local b7 = hb[string.sub(hex, 13, 14)]
    local b8 = hb[string.sub(hex, 15, 16)]
    local b9 = hb[string.sub(hex, 17, 18)]
    local b10 = hb[string.sub(hex, 19, 20)]
    local b11 = hb[string.sub(hex, 21, 22)]
    local b12 = hb[string.sub(hex, 23, 24)]
    local b13 = hb[string.sub(hex, 25, 26)]
    local b14 = hb[string.sub(hex, 27, 28)]
    local b15 = hb[string.sub(hex, 29, 30)]
    local b16 = hb[string.sub(hex, 31, 32)]
    if not (b1 and b2 and b3 and b4 and b5 and b6 and b7 and b8 and b9 and b10 and b11 and b12 and b13 and b14 and b15 and b16) then
        return nil
    end
    return b1 .. b2 .. b3 .. b4 .. b5 .. b6 .. b7 .. b8 .. b9 .. b10 .. b11 .. b12 .. b13 .. b14 .. b15 .. b16
end

local function hex_handle(h: string): string
    local bh = vx.BYTE_HEX
    if #h == 16 then
        local a1, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11, a12, a13, a14, a15, a16 = string.byte(h, 1, 16)
        return bh[a1] .. bh[a2] .. bh[a3] .. bh[a4] .. bh[a5] .. bh[a6] .. bh[a7] .. bh[a8]
            .. bh[a9] .. bh[a10] .. bh[a11] .. bh[a12] .. bh[a13] .. bh[a14] .. bh[a15] .. bh[a16]
    end
    local out = table.create(#h)
    for i = 1, #h do
        out[i] = bh[string.byte(h, i)]
    end
    return table.concat(out)
end

local function pose_usable(emote): boolean
    return emote ~= nil and emote.pose ~= nil and settings.use_pose and pose.ready
end

local function pose_play(ped: string, clip: string, opts: { [string]: string }?)
    if #ped ~= 16 then
        return
    end
    local msg = { cmd = "play", clip = clip, ped = hex_handle(ped) }
    if opts then
        for k, v in pairs(opts) do
            msg[k] = v
        end
    end
    pcall(vise.events.emit, "vi_emotes:pose", msg)
end

local function pose_stop(ped: string?)
    if ped and #ped == 16 then
        pcall(vise.events.emit, "vi_emotes:pose", { cmd = "stop", ped = hex_handle(ped) })
    elseif not ped then
        pcall(vise.events.emit, "vi_emotes:pose", { cmd = "stop" })
    end
end

local function tick_walk(ped: string, emote, is_walking: boolean)
    local spd = if emote.walk_speed and emote.walk_speed > 0.05 then emote.walk_speed else WALK_SPEED
    if not walk_mbr then
        prime_walk(ped, spd)
    end
    call("PED::SET_PED_MAX_MOVE_BLEND_RATIO", "h,f32->", ped, walk_mbr :: number)
    if is_walking then
        -- Constant move rate keeps slopes/stairs/sand smooth; clip playback stays 1.0x (on beat).
        call("PED::SET_PED_MOVE_RATE_OVERRIDE", "h,f32->", ped, walk_rate_ov)
    end
end

-- ---------------------------------------------------------------------------
-- Music: intro once, then the loop, heard from where the player (or the party) is
-- ---------------------------------------------------------------------------

local music = {
    id = nil :: number?,
    plugin = false,         -- true when played via vi-emotes-pose.asi XAudio2 (supports pause/resume)
    last_vol = -1.0,
    path = nil :: string?,  -- playing now
    next = nil :: string?,  -- after it ends (the loop)
    emote = nil,
}
local missing_music = {}    -- [path] = true when play_at refused the file

local function music_paths(emote): { string }
    if emote.kind == "rdr" then
        local out = {}
        if emote.intro_wav then
            table.insert(out, emote.intro_wav)
        end
        if emote.loop_wav then
            table.insert(out, emote.loop_wav)
        end
        return out
    end
    if type(emote.music) == "string" and emote.music ~= "" then
        return { emote.music }
    end
    local paths = { MUSIC_DIR .. emote.id .. ".opus", MUSIC_DIR .. emote.id .. ".wav" }
    if emote.party then
        table.insert(paths, MUSIC_DIR .. "_ballo.opus")
        table.insert(paths, MUSIC_DIR .. "_ballo.wav")
    end
    return paths
end

local function music_stop()
    if music.plugin then
        pcall(vise.events.emit, "vi_emotes:pose", { cmd = "music_stop" })
        music.plugin = false
        music.last_vol = -1.0
    end
    if music.id then
        pcall(vise.audio.stop, music.id)
    end
    music.id = nil
    music.path = nil
    music.next = nil
    music.emote = nil
    vx.mix.sources = {}
    vx.mix.fresh = true
    vx.mix.sent = nil
    ui.music_on = false
end

local function music_play(path: string, x: number, y: number, z: number): boolean
    if missing_music[path] then
        return false
    end
    local ok, id = pcall(vise.audio.play_at, path, x, y, z + 0.8,
        { near = 4, far = 45, volume = settings.music_volume * MUSIC_GAIN })
    if ok and id then
        music.id = id
        music.path = path
        ui.music_on = true
        vise.log(TAG .. "music: " .. path)
        return true
    end
    missing_music[path] = true
    return false
end

local function music_start(emote, x: number, y: number, z: number)
    music_stop()
    if not settings.music then
        return
    end
    music.emote = emote
    if emote.kind == "rdr" and pose.music_ready and (emote.intro_wav or emote.loop_wav) then
        local vol = settings.music_volume * MUSIC_GAIN
        music.plugin = true
        music.last_vol = vol
        music.path = emote.intro_wav or emote.loop_wav
        ui.music_on = true
        local imported = string.sub(emote.id or "", 1, 3) == "fn_"
        pcall(vise.events.emit, "vi_emotes:pose", {
            cmd = "music_play",
            intro = emote.intro_wav or "",
            loop = emote.loop_wav or "",
            loop_flag = if emote.loop and (emote.loop_wav ~= nil or not emote.intro_wav) then "1" else "0",
            gapless = if imported then "1" else "0",
            vol = string.format("%.3f", vol),
        })
        vise.log(TAG .. "music: " .. tostring(music.path))
        return
    end
    local paths = music_paths(emote)
    if emote.kind == "rdr" then
        -- intro, then the loop over and over (the loop alone when there is no intro)
        if emote.intro_wav and emote.loop_wav then
            if music_play(emote.intro_wav, x, y, z) then
                music.next = emote.loop_wav
                return
            end
        end
        local loop = emote.loop_wav or emote.intro_wav
        if loop and music_play(loop, x, y, z) then
            music.next = if emote.loop and emote.loop_wav then loop else nil
        end
        return
    end
    for _, path in ipairs(paths) do
        if music_play(path, x, y, z) then
            music.next = path
            return
        end
    end
end

-- The party mix: the music comes from everyone who is dancing, not from the spot where the emote
-- started. Each source (you, and the MIX_NEAREST guests closest to the camera) fades in and out over
-- half a second; the loudest one sets the volume and all of them together set the direction.
-- A guest who is hurt, dead or gone is no longer in `guests` and fades out. With nobody left in
-- range the music goes on silently, in time, until someone dances near you again.
vx.MIX_NEAREST = 16
vx.MIX_NEAR = 4.0       -- metres: full volume up to here ...
vx.MIX_FAR = 45.0       -- ... and silent from here
vx.mix = {
    sources = {},       -- [handle, or "player"] = { x, y, z, w = fade 0..1, clear = 0..1 }
    fresh = true,       -- the music just started: no fade-in
    pick_t = 0.0,
    wall_at = 0,
    wall_works = false, -- the line of sight test has said "clear" at least once
}

-- the guests nearest to the camera, every quarter of a second
function vx.mix_pick(cx: number, cy: number, cz: number)
    local near = {}
    for h, g in pairs(guests) do
        local at = g.at
        if at then
            local dx, dy, dz = at[1] - cx, at[2] - cy, at[3] - cz
            local d2 = dx * dx + dy * dy + dz * dz
            if d2 < vx.MIX_FAR * vx.MIX_FAR then
                table.insert(near, { h = h, d2 = d2 })
            end
        end
    end
    table.sort(near, function(a, b)
        return a.d2 < b.d2
    end)
    local picked = {}
    for i = 1, math.min(#near, vx.MIX_NEAREST) do
        picked[near[i].h] = true
    end
    vx.mix.picked = picked
end

-- one line of sight test per tick, taking turns
function vx.mix_walls(ped: string?)
    local mix = vx.mix
    if not settings.music_walls or not ped then
        for _, src in pairs(mix.sources) do
            src.clear = 1.0
        end
        return
    end
    local turn = {}
    for h in pairs(mix.sources) do
        if h ~= "player" then
            table.insert(turn, h)
        end
    end
    if #turn == 0 then
        return
    end
    table.sort(turn)
    mix.wall_at = mix.wall_at % #turn + 1
    local h = turn[mix.wall_at]
    local ok, clear = call("ENTITY::HAS_ENTITY_CLEAR_LOS_TO_ENTITY", "h,h,b,b->b", ped, h, false, false)
    if ok and clear == true then
        mix.wall_works = true
    end
    -- until it has answered "clear" once, a "blocked" may only mean the test does not work here
    if ok and mix.wall_works then
        local src = mix.sources[h]
        src.clear += ((if clear == true then 1.0 else 0.0) - src.clear) * 0.3
    end
end

-- volume (0..1), left and right balance, stereo spread (1 = the file's own stereo, 0 = mono),
-- low-pass cutoff in Hz
function vx.mix_tick(dt: number, ped: string?, px: number?, py: number?, pz: number?, cx: number, cy: number, cz: number, ch: number): (number, number, number, number, number)
    local mix = vx.mix
    mix.pick_t -= dt
    if mix.pick_t <= 0 or mix.fresh or not mix.picked then
        mix.pick_t = 0.25
        vx.mix_pick(cx, cy, cz)
    end
    for h in pairs(mix.picked) do
        local g = guests[h]
        if g and g.at then
            local src = mix.sources[h] or { w = 0.0, clear = 1.0 }
            src[1], src[2], src[3] = g.at[1], g.at[2], g.at[3] + 0.8
            mix.sources[h] = src
        end
    end
    if current and px then
        local src = mix.sources.player or { w = 0.0, clear = 1.0 }
        src[1], src[2], src[3] = px, py, (pz :: number) + 0.8
        mix.sources.player = src
    end
    vx.mix_walls(ped)

    local step = dt * 2 -- half a second from silent to full
    local loud, total, left2, right2, spread, cut = 0.0, 0.0, 0.0, 0.0, 0.0, 0.0
    for h, src in pairs(mix.sources) do
        local alive = if h == "player" then current ~= nil else (guests[h] ~= nil and mix.picked[h] == true)
        if mix.fresh and alive then
            src.w = 1.0
        else
            src.w = math.clamp(src.w + (if alive then step else -step), 0.0, 1.0)
        end
        if src.w <= 0 and not alive then
            mix.sources[h] = nil
        else
            local dx, dy, dz = src[1] - cx, src[2] - cy, src[3] - cz
            local flat = math.sqrt(dx * dx + dy * dy)
            local dist = math.sqrt(flat * flat + dz * dz)
            local far = math.clamp((dist - vx.MIX_NEAR) / (vx.MIX_FAR - vx.MIX_NEAR), 0.0, 1.0)
            local gain = (1.0 - far) * (1.0 - far) * src.w * (0.35 + 0.65 * src.clear)
            loud = math.max(loud, gain)
            local p = gain * gain
            if p > 0 then
                -- heading in radians: 0 looks along +Y, right is (cos, sin)
                local side, ahead = 0.0, 1.0
                if flat > 0.1 then
                    side = (dx * math.cos(ch) + dy * math.sin(ch)) / flat
                    ahead = (dy * math.cos(ch) - dx * math.sin(ch)) / flat
                end
                -- your own emote keeps the file's full stereo, as without a party; a guest is all
                -- around you within a metre and narrows with distance, never to one ear only
                local wide = if h == "player" then 1.0 else math.clamp(1.0 - (dist - 1.0) / 3.0, 0.25, 1.0)
                local angle = (side * (1.0 - wide) + 1.0) * math.pi / 4
                total += p
                left2 += p * math.cos(angle) ^ 2
                right2 += p * math.sin(angle) ^ 2
                spread += p * wide
                local open = if h == "player"
                    then 1.0
                    else (1.0 - 0.5 * far) * (0.1 + 0.9 * src.clear) * (if ahead < 0 then 1.0 + 0.4 * ahead else 1.0)
                cut += p * open
            end
        end
    end
    mix.fresh = false
    if total <= 0 then
        return 0.0, 1.0, 1.0, 1.0, 20000
    end
    -- 1 and 1 straight ahead; to one side that side stays at 1 and the other goes down
    local l, r = math.sqrt(left2 / total), math.sqrt(right2 / total)
    local top = math.max(l, r)
    return loud, l / top, r / top, spread / total, 20000 * cut / total
end

local function music_tick(ped: string?, dt: number)
    local okc, cx, cy, cz = call("CAMERA::GET_FINAL_RENDERED_CAM_COORD", "->v3")
    local okr, _, _, ch = call("CAMERA::GET_FINAL_RENDERED_CAM_ROT", "i32->v3", 2)
    if okc and okr then
        pcall(vise.audio.listener, cx, cy, cz, ch)
    end
    if not music.emote then
        return
    end
    local x, y, z
    if music.anchor and not settings.party_music_follow then
        x, y, z = music.anchor[1], music.anchor[2], music.anchor[3]
    elseif ped then
        x, y, z = coords(ped)
    end
    if music.plugin then
        local loud, l, r, spread, cut = 1.0, 1.0, 1.0, 1.0, 20000
        if okc and okr and cx then
            loud, l, r, spread, cut = vx.mix_tick(dt, ped, x, y, z, cx, cy :: number, cz :: number, ch :: number)
        end
        local vol = settings.music_volume * MUSIC_GAIN * loud
        local sent = vx.mix.sent or { 1, 1, 1, 20000 }
        if
            math.abs(vol - music.last_vol) > 0.01
            or (vol == 0 and music.last_vol ~= 0)
            or math.abs(l - sent[1]) > 0.01
            or math.abs(r - sent[2]) > 0.01
            or math.abs(spread - sent[3]) > 0.02
            or math.abs(cut - sent[4]) > 400
        then
            music.last_vol = vol
            vx.mix.sent = { l, r, spread, cut }
            -- an older vi-emotes-pose.asi only reads `vol`
            pcall(vise.events.emit, "vi_emotes:pose", {
                cmd = "music_vol",
                vol = string.format("%.3f", vol),
                left = string.format("%.3f", l),
                right = string.format("%.3f", r),
                spread = string.format("%.3f", spread),
                cut = string.format("%.0f", cut),
            })
        end
        return
    end
    -- VISE's own player has one place per sound: the dancer nearest to the camera
    if okc and cx then
        local best = math.huge
        if current and x then
            best = (x - cx) ^ 2 + ((y :: number) - (cy :: number)) ^ 2 + ((z :: number) - (cz :: number)) ^ 2
        end
        for _, g in pairs(guests) do
            local at = g.at
            if at then
                local d2 = (at[1] - cx) ^ 2 + (at[2] - (cy :: number)) ^ 2 + (at[3] - (cz :: number)) ^ 2
                if d2 < best then
                    best = d2
                    x, y, z = at[1], at[2], at[3]
                end
            end
        end
    end
    if not x then
        return
    end
    local ok, still = false, false
    if music.id then
        ok, still = pcall(vise.audio.playing, music.id)
    end
    if ok and still then
        pcall(vise.audio.move, music.id, x, y :: number, (z :: number) + 0.8)
    elseif music.next then
        -- the intro (or the loop) ended: the loop again
        local nxt = music.next :: string
        music.id = nil
        if not music_play(nxt, x, y :: number, z :: number) then
            music.next = nil
            ui.music_on = false
        end
    end
end

-- ---------------------------------------------------------------------------
-- Emote Props (spawns, ground-aligns, attaches & animates GTA VI world props)
-- ---------------------------------------------------------------------------

local PropTracks = require("vi_emotes_prop_tracks")
PropTracks.native = require("vi_emotes_prop_native")
PropTracks.catalog = require("vi_emotes_prop_catalog")
type PropDef = {
    models: { string },
    bone: string?,          -- nil = ped root (-1, flat on ground); or bone tag e.g. "SKEL_R_Hand"
    ox: number,
    oy: number,
    oz: number,
    ground_align: boolean?, -- measure exact wheel/bottom Z via PLACE_OBJECT_ON_GROUND_PROPERLY once
    seat_fwd: number?,      -- extra shift along chair's own facing direction (metres, + presses backrest into back)
    rx: number,
    ry: number,
    rz: number,             -- base rotation in degrees (converted to radians for GTA VI)
    track_hips: boolean?,   -- follow live SKEL_L_Thigh / SKEL_R_Thigh midpoint & yaw (zero timer drift!)
    seat_z_max: number?,    -- ped-local hip Z below which ped is seated (above = hold idle_yaw during jump-in)
    idle_yaw: number?,      -- waiting yaw (deg relative to ped forward) before ped lands on seat
    max_guests: number?,
    motion: string?,        -- module with the source socket's canonical-space track
    root_space: boolean?,
    scale: number?,
    native_anim: any?,
    move_clip: string?, clock_offset: number?,
    grip: any?,
}

local PROP_DEFS: { [string]: PropDef | { PropDef } } = {
    officechariot = {
        models = {
            "prop_am_chair_office_01a",
            "prop_am_chair_office_01b",
            "prop_am_chair_office_04a",
            "prop_am_chair_office_03a",
            "prop_am_chair_office_07a",
        },
        bone = nil,
        ox = 0.0,
        oy = 0.0,
        oz = 0.0, -- anchored flat on the ground via ground_align (wheels touch ground)
        ground_align = true,
        seat_fwd = 0.0, -- centered under live thighs so backrest sits cleanly behind Jason's back without clipping
        rx = 0.0,
        ry = 0.0,
        rz = 180.0,
        track_hips = true,
        seat_z_max = -0.22,
        idle_yaw = -180.0,
        max_guests = 12,
    },
}

-- Imported Office Chariot already exists in the expanded catalog. Reuse the
-- upstream chair definition instead of adding another copy of the dance.
PROP_DEFS["fn_office_chariot_32e8126a"] = PROP_DEFS.officechariot
PROP_DEFS["fn_baller_3ed2cdbd"] = {
    models = { "vi_emote_basketball" },
    bone = "SKEL_R_Hand",
    ox = 0, oy = 0, oz = 0,
    rx = 0, ry = 0, rz = 0,
    motion = "vi_emotes_prop_baller",
    max_guests = 6,
}

if PropTracks.catalog then
    for id, defs in pairs(PropTracks.catalog.defs) do
        if PROP_DEFS[id]==nil then PROP_DEFS[id]=defs end
    end
end

type PedPropState = {
    ped: string,
    slot: number,
    emote_id: string,
    def: PropDef,
    is_player: boolean,
    model_i: number,
    model_name: string?,
    model_hash: string?,
    stage: string,          -- "waiting_model" | "spawning" | "attached" | "failed"
    obj: string?,
    spawn_at: { number }?,
    spawn_t: number,
    spawn_before: { [string]: boolean }?,
    tries: number,
    bone_idx: number,
    l_thigh_bone: number,
    r_thigh_bone: number,
    oz: number,
    last_dx: number,
    last_dy: number,
    last_yaw: number,
    clip: string?,
    motion: any?,
    reference: any?,
    reference_at: number?,
    reference_requested: number?,
    model_checked_at: number?,
    root_z: number?,
    motion_key: string?,
    grip_bones: any?,
    grip_model: any?,
    attach_pose: any?, attach_obj: string?, attach_checked: number?, contact_sent: number?,
    anim_dict: number?, anim_clip: number?, anim_started: number?, anim_rate: number?,
    anim_verified: boolean?, anim_failed: boolean?, anim_checked: number?, anim_retries: number?,
    anim_banks: any?, anim_section: number?, anim_time: number?,
}

local prop_clock = 0.0
local prop_motion_clock = 0.0
local prop_tracks_ready = false
local prop_request_reference
local prop_sweep_t = 0.0
local ped_props: { [string]: PedPropState } = {}
local prop_held: { [string]: string } = {}
local prop_dying: { [string]: boolean } = {}
local prop_orphans: { { at: { number }, model: string, t: number, before: { [string]: boolean }? } } = {}
local prop_leftover: { { h: string, tries: number } } = {}
local prop_oz_cache: { [string]: number } = {}

local function prop_idle_pose(def: PropDef): (number, number, number)
    local yaw = def.idle_yaw or 0.0
    local dx, dy = 0.0, 0.0
    if def.seat_fwd and def.seat_fwd ~= 0.0 then
        local rad = math.rad(yaw)
        dx = -math.sin(rad) * def.seat_fwd
        dy = math.cos(rad) * def.seat_fwd
    end
    return dx, dy, yaw
end

local function prop_resolve_hip_bones(ped: string, st: PedPropState)
    if st.l_thigh_bone < 0 then
        local ok, b = call("PED::GET_PED_BONE_INDEX", "h,u32->i32", ped, vise.joaat("SKEL_L_Thigh"))
        if ok and type(b) == "number" and b >= 0 then
            st.l_thigh_bone = b
        end
    end
    if st.r_thigh_bone < 0 then
        local ok, b = call("PED::GET_PED_BONE_INDEX", "h,u32->i32", ped, vise.joaat("SKEL_R_Thigh"))
        if ok and type(b) == "number" and b >= 0 then
            st.r_thigh_bone = b
        end
    end
end

local function prop_live_pose(ped: string, st: PedPropState): (number, number, number)
    local def = st.def
    if not def.track_hips then
        return prop_idle_pose(def)
    end
    if st.l_thigh_bone < 0 or st.r_thigh_bone < 0 then
        prop_resolve_hip_bones(ped, st)
    end
    if st.l_thigh_bone < 0 or st.r_thigh_bone < 0 then
        return prop_idle_pose(def)
    end
    local okl, lwx, lwy, lwz = call("ENTITY::GET_WORLD_POSITION_OF_ENTITY_BONE", "h,i32->v3", ped, st.l_thigh_bone)
    local okr, rwx, rwy, rwz = call("ENTITY::GET_WORLD_POSITION_OF_ENTITY_BONE", "h,i32->v3", ped, st.r_thigh_bone)
    if not okl or not okr or type(lwx) ~= "number" or type(rwx) ~= "number" then
        return prop_idle_pose(def)
    end
    if (lwx == 0.0 and lwy == 0.0 and lwz == 0.0) or (rwx == 0.0 and rwy == 0.0 and rwz == 0.0) then
        return prop_idle_pose(def)
    end
    local oklo, lx, ly, lz = call("ENTITY::GET_OFFSET_FROM_ENTITY_GIVEN_WORLD_COORDS", "h,v3->v3", ped, lwx, lwy, lwz)
    local okro, rx, ry, rz = call("ENTITY::GET_OFFSET_FROM_ENTITY_GIVEN_WORLD_COORDS", "h,v3->v3", ped, rwx, rwy, rwz)
    if not oklo or not okro or type(lx) ~= "number" or type(rx) ~= "number" then
        return prop_idle_pose(def)
    end
    local vx = (rx :: number) - (lx :: number)
    local vy = (ry :: number) - (ly :: number)
    if vx * vx + vy * vy < 0.0025 then
        return prop_idle_pose(def)
    end
    local mz = ((lz :: number) + (rz :: number)) * 0.5
    if mz > (def.seat_z_max or -0.22) then
        -- Still standing / jumping onto the seat (or blending from another standing emote): hold chair calmly
        return prop_idle_pose(def)
    end
    local mx = math.clamp(((lx :: number) + (rx :: number)) * 0.5, -0.28, 0.28)
    local my = math.clamp(((ly :: number) + (ry :: number)) * 0.5, -0.28, 0.28)
    local yaw_rad = math.atan2(vy, vx)
    local dx, dy = mx, my
    if def.seat_fwd and def.seat_fwd ~= 0.0 then
        -- Facing unit vector in ped frame (+Y forward at yaw=0, +yaw CCW left): (-sin(yaw), cos(yaw))
        dx += -math.sin(yaw_rad) * def.seat_fwd
        dy += math.cos(yaw_rad) * def.seat_fwd
    end
    return dx, dy, math.deg(yaw_rad)
end

local function prop_delete_obj(h: string)
    if prop_held[h] then
        prop_held[h] = nil
    end
    if not exists(h) then
        prop_dying[h] = nil
        return
    end
    call("ENTITY::DETACH_ENTITY", "h,b,b->", h, false, false)
    call("OBJECT::DELETE_OBJECT", "buf->", buffer.fromstring(h))
    if exists(h) then
        prop_dying[h] = true
        table.insert(prop_leftover, { h = h, tries = 1 })
    else
        prop_dying[h] = nil
    end
end

local function prop_find_at(at: { number }, radius: number, model_hash: string, excluded: { [string]: boolean }?): string?
    for _, mission in ipairs({ true, false }) do
        local ok, h = call("OBJECT::GET_CLOSEST_OBJECT_OF_TYPE", "v3,f32,u64,u64,b->h",
            at[1], at[2], at[3], radius, model_hash, 0, mission)
        if ok and type(h) == "string" and vise.native.handle_valid(h) and exists(h) and prop_held[h] == nil and not prop_dying[h] and not (excluded and excluded[h]) then
            local got, is_m = call("ENTITY::GET_ENTITY_MODEL", "h->u64", h)
            if got and type(is_m) == "string" and string.upper(is_m) == string.upper(model_hash) then
                return h
            end
        end
    end
    return nil
end

local function prop_pick_model(def: PropDef, start_i: number): (number?, string?, string?)
    for i = start_i, #def.models do
        local m = def.models[i]
        local h64 = vise.mm3_64(m)
        local ok, valid = call("STREAMING::IS_MODEL_VALID", "u64->b", h64)
        if ok and valid == true then
            call("STREAMING::REQUEST_MODEL", "u64->", h64)
            return i, m, h64
        end
    end
    return nil, nil, nil
end

local function prop_request_spawn(ped: string, st: PedPropState): boolean
    if st.def.native_anim and not PropTracks.native.ready(st,call,vise.joaat) then return false end
    if st.motion and not st.reference then
        prop_request_reference(st)
        st.spawn_t=prop_clock
        return true
    end
    if not st.model_hash then
        return false
    end
    local px, py, pz = coords(ped)
    if not px then
        return false
    end
    local sx, sy, sz = (px :: number) + (st.slot - 1) * 0.1, py :: number, (pz :: number) + 0.25
    -- Never adopt or later delete an ambient object that preceded our request.
    local before = {}
    local existing = prop_find_at({sx, sy, sz}, 0.45, st.model_hash :: string)
    if existing then before[existing] = true end
    local ok, queued = call("VISE::_CREATE_OBJECT", "u64,v3,b->i32", st.model_hash :: string, sx, sy, sz, st.def.native_anim~=nil)
    if not ok or queued == 0 then
        return false
    end
    st.spawn_at = { sx, sy, sz }
    st.spawn_before = before
    st.spawn_t = prop_clock
    st.tries += 1
    st.stage = "spawning"
    return true
end

prop_request_reference = function(st: PedPropState)
    if not st.motion or not st.clip or prop_clock-(st.reference_requested or -10)<0.25 then return end
    st.reference_requested=prop_clock
    pcall(vise.events.emit,"vi_emotes:pose",{cmd="prop_reference",ped=hex_handle(st.ped),clip=st.clip,tag=tostring(st.motion.tag)})
    if st.move_clip and st.move_clip~=st.clip then pcall(vise.events.emit,"vi_emotes:pose",{cmd="prop_reference",ped=hex_handle(st.ped),clip=st.move_clip,tag=tostring(st.motion.tag)}) end
end

local function prop_load_motion(name: string)
    if name=="vi_emotes_prop_baller" then return require("vi_emotes_prop_baller") end
    if PropTracks.catalog and PropTracks.catalog.motions[name] then return PropTracks.catalog.motions[name]() end
    error("Unknown prop motion module: "..name)
end

local function prop_accept_reference(msg)
    for _,st in pairs(ped_props)do
        if st.motion and hex_handle(st.ped)==msg.ped and (st.clip==msg.clip or st.move_clip==msg.clip) and tostring(st.motion.tag)==msg.tag then
            local r=PropTracks.reference(st.motion,msg,st.move_clip==msg.clip and st.move_clip~=st.clip)
            if r then st.reference=r;st.reference_at=prop_motion_clock end
        end
    end
end

local function prop_attach_now(ped: string, st: PedPropState, dx: number, dy: number, yaw_deg: number)
    if not st.obj then
        return
    end
    local d = st.def
    local ox,oy,oz=d.ox+dx,d.oy+dy,st.oz
    local rx,ry,rz=math.rad(d.rx),math.rad(d.ry),math.rad(yaw_deg)
    if st.motion then
        prop_request_reference(st)
        local r=st.reference
        if not r then return end
        local elapsed=r.elapsed+math.max(0,prop_motion_clock-(st.reference_at or prop_motion_clock))*r.rate
        local ok,p,q
        if d.grip and d.grip.source_motion then
            ok,p,q=pcall(PropTracks.contact,st,call,vise.joaat,elapsed)
        elseif d.grip then
            ok,p,q=pcall(PropTracks.grip,st,call,vise.joaat)
        else
            ok,p,q=pcall(PropTracks.sample,st.motion,r,elapsed)
        end
        if not ok or not p or not q then return end
        if d.grip then
            ox,oy,oz=p[1],p[2],p[3]
        elseif d.root_space then
            ox,oy,oz=p[1],p[2],p[3]+(st.root_z or -1.0)
        else
            ok,p,q=pcall(PropTracks.attach,p,q,{r.qx,r.qy,r.qz,r.qw},r.scale)
            if not ok then return end
            ox,oy,oz=p[1],p[2],p[3]
        end
        rx,ry,rz=PropTracks.euler_zxy(q)
    end
    -- Retain the engine attachment when its LOCAL transform has not changed.
    -- Recreating a static vehicle link every script tick resets its follow state.
    local pose_now={ox,oy,oz,rx,ry,rz}
    local changed=st.attach_obj~=st.obj or not st.attach_pose
    if not changed then
        for i=1,6 do
            local delta=pose_now[i]-st.attach_pose[i]
            if i>3 then delta=math.atan2(math.sin(delta),math.cos(delta))end
            if math.abs(delta)>.00001 then changed=true;break end
        end
    end
    -- Native animated objects can remain logically attached while their task
    -- writes mover translation into the retained link. Compare the actual
    -- parent-local position, not just the requested offset or attached flag.
    -- Static links and healthy animated links keep their existing attachment.
    if not changed and d.root_space and d.native_anim then
        local wx,wy,wz=coords(st.obj :: string)
        if wx and wy and wz then
            local measured,x,y,z=call("ENTITY::GET_OFFSET_FROM_ENTITY_GIVEN_WORLD_COORDS","h,v3->v3",ped,wx,wy,wz)
            if measured and type(x)=="number"and type(y)=="number"and type(z)=="number"then
                local drift=(x-ox)^2+(y-oy)^2+(z-oz)^2
                if drift==drift and drift>.005^2 then
                    changed=true
                    st.follow_corrections=(st.follow_corrections or 0)+1
                    if st.follow_corrections<=4 then
                        vise.log(TAG..string.format("native prop local drift corrected: %s error=%.4fm",st.emote_id,math.sqrt(drift)))
                    end
                end
            end
        end
    end
    if not changed and prop_clock-(st.attach_checked or 0)>=.5 then
        st.attach_checked=prop_clock
        local checked,bound=call("ENTITY::IS_ENTITY_ATTACHED_TO_ENTITY","h,h->b",st.obj :: string,ped)
        if checked and bound==false then changed=true end
    end
    if changed then
    local attached=call(
        "ENTITY::ATTACH_ENTITY_TO_ENTITY",
        "h,h,i32,v3,v3,b,b,b,b,i32->",
        st.obj :: string,
        ped,
        st.bone_idx,
        ox,
        oy,
        oz,
        rx,
        ry,
        rz,
        false,
        false,
        false,
        false,
        2
    )
    if attached then st.attach_pose=pose_now;st.attach_obj=st.obj;st.attach_checked=prop_clock end
    end
    -- Native animation startup reads the object's current transform. Resolve
    -- its parent first, rather than letting it capture the old spawn location.
    call("ENTITY::PROCESS_ENTITY_ATTACHMENTS","h->",ped)
    if st.def.native_anim then
        local started=PropTracks.native.update(st,call,vise.joaat,prop_motion_clock,function(msg)vise.log(TAG..msg)end)
        if started then
            local checked,bound=call("ENTITY::IS_ENTITY_ATTACHED_TO_ENTITY","h,h->b",st.obj,ped)
            if checked and bound==false then
                local attached=call("ENTITY::ATTACH_ENTITY_TO_ENTITY","h,h,i32,v3,v3,b,b,b,b,i32->",
                    st.obj,ped,st.bone_idx,ox,oy,oz,rx,ry,rz,false,false,false,false,2)
                if attached then st.attach_pose=pose_now;st.attach_obj=st.obj;st.attach_checked=prop_clock end
            end
        end
    end
    if st.reference and st.reference.prop_contact and st.root_z and prop_clock-(st.contact_sent or -10)>=.25 then
        st.contact_sent=prop_clock
        pcall(vise.events.emit,"vi_emotes:pose",{cmd="prop_ground",ped=hex_handle(ped),clip=st.clip,ground=tostring(st.root_z)})
    end
    -- Resolve the retained link against this tick's posed skeleton immediately.
    -- Reattaching alone schedules an update and can leave moving props a frame behind.
    call("ENTITY::PROCESS_ENTITY_ATTACHMENTS","h->",ped)
    st.last_dx = dx
    st.last_dy = dy
    st.last_yaw = yaw_deg
end

local function prop_stop(ped: string)
    local keys = {}
    for key, st in pairs(ped_props) do
        if st.ped == ped then table.insert(keys, key) end
    end
    for _, key in ipairs(keys) do
        local st = ped_props[key]
        ped_props[key] = nil
        if st.def.native_anim then PropTracks.native.release(st,call) end
        if st.obj then
            prop_delete_obj(st.obj)
        elseif st.stage == "spawning" and st.spawn_at and st.model_hash then
            table.insert(prop_orphans, { at = st.spawn_at, model = st.model_hash, t = prop_clock, before = st.spawn_before })
        end
    end
end

local function prop_stop_all()
    local keys = {}
    for _, st in pairs(ped_props) do
        table.insert(keys, st.ped)
    end
    for _, ped in ipairs(keys) do
        prop_stop(ped)
    end
end

local function prop_guest_count(): number
    local n = 0
    local counted = {}
    for _, st in pairs(ped_props) do
        if not st.is_player and not counted[st.ped] then
            n += 1
            counted[st.ped] = true
        end
    end
    return n
end

local function prop_start_slot(ped: string, emote, is_player: boolean, def: PropDef, slot: number)
    local key = ped .. ":" .. tostring(slot)
    local existing = ped_props[key]
    if existing and existing.emote_id == emote.id and existing.stage ~= "failed" then
        existing.last_yaw = -99999.0
        return
    end
    local motion=nil
    if def.motion then
        if not prop_tracks_ready then return end
        local ok,source=pcall(prop_load_motion,def.motion)
        if not ok then vise.log(TAG.."prop track unavailable: "..def.motion);return end
        ok,motion=pcall(if def.native_anim or def.motion~="vi_emotes_prop_baller" then function()return PropTracks.request(def.motion,source)end else function()return PropTracks.decode(source)end)
        if not ok then vise.log(TAG.."invalid prop track: "..def.motion);return end
    end
    local has_guest = false
    for _, other in pairs(ped_props) do if other.ped == ped then has_guest = true; break end end
    if not is_player and not has_guest and prop_guest_count() >= (def.max_guests or 12) then
        return
    end
    local mi, mname, mhash = prop_pick_model(def, 1)
    if not mi or not mhash then
        vise.log(TAG .. "prop model not ready; waiting for " .. emote.id)
    end
    local bone_idx = -1
    if def.bone and def.bone ~= "" and def.bone ~= "root" then
        local okb, b = call("PED::GET_PED_BONE_INDEX", "h,u32->i32", ped, vise.joaat(def.bone))
        if okb and type(b) == "number" and b >= 0 then
            bone_idx = b
        else
            vise.log(TAG .. "prop: required bone unavailable: " .. def.bone)
            return
        end
    end
    local st: PedPropState = {
        ped = ped,
        slot = slot,
        emote_id = emote.id,
        def = def,
        is_player = is_player,
        model_i = mi or 0,
        model_name = mname,
        model_hash = mhash,
        stage = if def.motion and not motion then "loading_motion" elseif mhash then "spawning" else "waiting_model",
        obj = nil,
        spawn_at = nil,
        spawn_t = prop_clock,
        tries = 0,
        bone_idx = bone_idx,
        l_thigh_bone = -1,
        r_thigh_bone = -1,
        oz = def.oz,
        last_dx = -99999.0,
        last_dy = -99999.0,
        last_yaw = -99999.0,
        clip = emote.pose or emote.id,
        move_clip = if emote.walk then emote.move_pose or ((emote.pose or emote.id).."_move") else def.move_clip,
        motion = motion,
        motion_key = if def.motion and not motion then def.motion else nil,
    }
    if def.track_hips then
        prop_resolve_hip_bones(ped, st)
    end
    ped_props[key] = st
    if mhash and st.stage~="loading_motion" then prop_request_spawn(ped, st) end
end

local function prop_start(ped: string, emote, is_player: boolean)
    local configured: any = if emote and type(emote.id) == "string" then PROP_DEFS[emote.id] else nil
    if not configured then prop_stop(ped); return end
    for _, st in pairs(ped_props) do
        if st.ped == ped and st.emote_id ~= emote.id then prop_stop(ped); break end
    end
    local definitions = if configured.models then { configured } else configured
    for slot, def in ipairs(definitions) do
        prop_start_slot(ped, emote, is_player, def, slot)
    end
end

local function prop_tick(step: number)
    PropTracks.advance()
    prop_clock += step
    local paused = is_game_paused()
    if not paused then prop_motion_clock+=step end
    local dead_peds = {}
    for _, st in pairs(ped_props) do
        local ped = st.ped
        if not exists(ped) then
            table.insert(dead_peds, ped)
        elseif st.stage == "loading_motion" then
            local motion=PropTracks.cached(st.motion_key)
            if motion then
                if motion.error then st.stage="failed";vise.log(TAG.."invalid prop track: "..st.motion_key)
                else st.motion=motion;st.stage=if st.model_hash then "spawning" else "waiting_model";st.spawn_t=prop_clock end
            end
        elseif st.stage == "waiting_model" then
            if prop_clock-(st.model_checked_at or -1)>=0.25 then
                st.model_checked_at=prop_clock
                local mi,mname,mhash=prop_pick_model(st.def,1)
                if mi and mhash then
                    st.model_i,st.model_name,st.model_hash=mi,mname,mhash
                    st.stage="spawning"
                    vise.log(TAG.."prop model ready: "..st.emote_id)
                    prop_request_spawn(ped,st)
                elseif prop_clock-st.spawn_t>=20 then
                    st.stage="failed"
                    vise.log(TAG.."prop model registration timed out: "..st.emote_id)
                end
            end
        elseif st.stage == "spawning" then
            if st.spawn_at and st.model_hash then
                local found = prop_find_at(st.spawn_at, 0.45, st.model_hash, st.spawn_before)
                if found then
                    st.obj = found
                    if st.def.root_space then
                        local ok,height=call("ENTITY::GET_ENTITY_HEIGHT_ABOVE_GROUND","h->f32",ped)
                        st.root_z=if ok and type(height)=="number"and height>.2 and height<3 then -height else -1.0
                    end
                    if st.def.scale and math.abs(st.def.scale-1)>.00001 then call("OBJECT::_SET_OBJECT_SCALE","h,f32->",found,st.def.scale) end
                    prop_held[found] = ped
                    call("ENTITY::SET_ENTITY_COLLISION", "h,b,b,b->", found, false, false, false)
                    local oz = st.def.oz
                    if st.def.ground_align then
                        local okm, pm = call("ENTITY::GET_ENTITY_MODEL", "h->u64", ped)
                        local ckey = (if okm and type(pm) == "string" then pm else "ped") .. "|" .. (st.model_name or "")
                        local cached_oz = prop_oz_cache[ckey]
                        if cached_oz == nil then
                            local okp, placed = call("OBJECT::PLACE_OBJECT_ON_GROUND_PROPERLY", "h,b,b->b", found, false, false)
                            local _, _, cz = coords(found)
                            local _, _, pz = coords(ped)
                            if okp and placed and cz and pz then
                                local dz = (cz :: number) - (pz :: number)
                                if dz >= -1.08 and dz <= -0.92 then
                                    cached_oz = dz
                                    prop_oz_cache[ckey] = dz
                                    vise.log(TAG .. string.format("prop %s attached (ground_oz=%.3fm, thighs=%d/%d)", st.model_name or "?", dz, st.l_thigh_bone, st.r_thigh_bone))
                                else
                                    vise.log(TAG .. string.format("prop %s ground_oz=%.3fm out of flat range, using -1.01 (thighs=%d/%d)", st.model_name or "?", dz, st.l_thigh_bone, st.r_thigh_bone))
                                end
                            else
                                vise.log(TAG .. string.format("prop %s ground probe ok=%s placed=%s, using -1.01 (thighs=%d/%d)", st.model_name or "?", tostring(okp), tostring(placed), st.l_thigh_bone, st.r_thigh_bone))
                            end
                        end
                        oz = (cached_oz or -1.01) + st.def.oz
                    end
                    st.oz = oz
                    st.stage = "attached"
                    local dx, dy, rel_yaw = prop_live_pose(ped, st)
                    prop_attach_now(ped, st, dx, dy, st.def.rz + rel_yaw)
                elseif prop_clock - st.spawn_t > 3.5 then
                    table.insert(prop_orphans, { at = st.spawn_at, model = st.model_hash, t = prop_clock, before = st.spawn_before })
                    st.spawn_at = nil
                    if st.tries < 2 then
                        prop_request_spawn(ped, st)
                    else
                        local ni, nm, nh = prop_pick_model(st.def, st.model_i + 1)
                        if ni and nh then
                            st.model_i, st.model_name, st.model_hash, st.tries = ni, nm, nh, 0
                            prop_request_spawn(ped, st)
                        else
                            st.stage = "failed"
                            vise.log(TAG .. "prop spawn timed out for " .. st.emote_id)
                        end
                    end
                end
            else
                if not prop_request_spawn(ped, st) and prop_clock - st.spawn_t > (if st.def.native_anim then 15 else 3.5) then
                    st.stage = "failed"
                end
            end
        elseif st.stage == "attached" then
            if not st.obj or not exists(st.obj :: string) then
                if st.obj then
                    prop_held[st.obj :: string] = nil
                    st.obj = nil
                    st.anim_started=nil;st.anim_failed=nil;st.anim_retries=nil
                end
                st.tries = 0
                prop_request_spawn(ped, st)
            elseif st.motion and not paused then
                prop_attach_now(ped,st,0,0,0)
            elseif st.def.track_hips and not paused then
                local dx, dy, rel_yaw = prop_live_pose(ped, st)
                local yaw = st.def.rz + rel_yaw
                local dyaw = if st.last_yaw < -9999.0 then 180.0 else (yaw - st.last_yaw + 540.0) % 360.0 - 180.0
                if math.abs(dyaw) > 0.05
                    or math.abs(dx - st.last_dx) > 0.002
                    or math.abs(dy - st.last_dy) > 0.002
                then
                    prop_attach_now(ped, st, dx, dy, yaw)
                end
            elseif not paused then
                -- A stable LOCAL offset still needs this tick's parent/bone
                -- resolution and periodic detached-link recovery. The attach
                -- cache retains healthy links without recreating them.
                prop_attach_now(ped,st,st.last_dx,st.last_dy,st.last_yaw)
            end
        end
    end
    for _, ped in ipairs(dead_peds) do
        prop_stop(ped)
    end

    prop_sweep_t += step
    local sweep_iv = if #prop_orphans > 0 or #prop_leftover > 0 then 0.15 else 0.5
    if prop_sweep_t >= sweep_iv then
        prop_sweep_t = 0.0
        for i = #prop_orphans, 1, -1 do
            local e = prop_orphans[i]
            if prop_clock - e.t > 30.0 then
                table.remove(prop_orphans, i)
            else
                local late = prop_find_at(e.at, 0.45, e.model, e.before)
                if late then
                    prop_delete_obj(late)
                    table.remove(prop_orphans, i)
                end
            end
        end
        for i = #prop_leftover, 1, -1 do
            local e = prop_leftover[i]
            if not exists(e.h) or e.tries >= 6 then
                prop_dying[e.h] = nil
                table.remove(prop_leftover, i)
            else
                call("ENTITY::DETACH_ENTITY", "h,b,b->", e.h, false, false)
                call("OBJECT::DELETE_OBJECT", "buf->", buffer.fromstring(e.h))
                e.tries += 1
            end
        end
    end
end

-- ---------------------------------------------------------------------------
-- NPC sync
-- ---------------------------------------------------------------------------

local function lock_guest_state(h: string, on: boolean, posed: boolean?, block_player_ragdoll: boolean?)
    call("PED::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS", "h,b->", h, on)
    call("PED::SET_PED_KEEP_TASK", "h,b->", h, on)
    call("PED::SET_PED_CAN_RAGDOLL", "h,b->", h, true)
    call("PED::SET_PED_CAN_RAGDOLL_FROM_PLAYER_IMPACT", "h,b->", h, not (on and block_player_ragdoll == true))
    if on then
        call("PED::SET_PED_ALERTNESS", "h,i32->", h, 0)
        call("PED::SET_PED_CAN_PLAY_AMBIENT_ANIMS", "h,b->", h, posed == false)
        -- Native poses overwrite an animation frame; disabling the base graph can
        -- prevent that frame from being generated for idle/low-LOD NPCs.
        call("PED::SET_PED_CAN_PLAY_AMBIENT_BASE_ANIMS", "h,b->", h, true)
    else
        call("PED::SET_PED_CAN_PLAY_AMBIENT_ANIMS", "h,b->", h, true)
        call("PED::SET_PED_CAN_PLAY_AMBIENT_BASE_ANIMS", "h,b->", h, true)
        vx.show_weapon(h, true)
    end
end

vx.unarmed = {} -- guests whose weapon we put out of sight
function vx.show_weapon(h: string, on: boolean)
    if (on and vx.unarmed[h]) or (not on and settings.hide_guest_weapons) then
        vx.unarmed[h] = if on then nil else true
        call("WEAPON::SET_PED_CURRENT_WEAPON_VISIBLE", "h,b,b,b->", h, on, false, false)
    end
end

local function start_on_guest(h: string, emote): (boolean, boolean)
    vx.show_weapon(h, false)
    if pose_usable(emote) then
        call("TASK::TASK_STAND_STILL", "h,i32->", h, -1)
        set_ik_enabled(h, false)
        pose_play(h, emote.pose, { sync = "1" })
        prop_start(h, emote, false)
        return true, true
    end
    prop_stop(h)
    if emote.pose then return false, false end
    return emote.hash ~= nil and start_scenario(h, emote.hash), false
end

local function release_guest(h: string)
    prop_stop(h)
    local g = guests[h]
    if g and g.posed then
        pose_stop(h)
    end
    if exists(h) then
        call("ENTITY::FREEZE_ENTITY_POSITION", "h,b->", h, false)
        set_ik_enabled(h, true)
        if not flag("ENTITY::IS_ENTITY_DEAD", h) and not flag("PED::IS_PED_RAGDOLL", h) and not in_vehicle(h) then
            clear_tasks(h, false)
        end
        lock_guest_state(h, false, true)
    end
end

local pool_peds: { string } = {}
local pool_peds_seen: { [string]: boolean } = {}
local last_sync_logged = -1

local function yield_tick()
    if type(vise.wait) == "function" then
        vise.wait(0)
    end
end

vx.guard_errors = 0
function vx.guarded(what: string, fn: (...any) -> ...any, ...: any)
    local ok, err = pcall(fn, ...)
    if not ok then
        vx.guard_errors += 1
        if vx.guard_errors <= 5 or vx.guard_errors % 100 == 0 then
            vise.log(TAG .. `{what} failed (#{vx.guard_errors}): ` .. string.sub(tostring(err), 1, 160))
        end
    end
end

local function has_user_job(): boolean
    for _, j in ipairs(jobs) do
        if j.kind ~= "fallback" then
            return true
        end
    end
    return false
end

local function end_sync(allow_yield: boolean?)
    local to_release = guest_list
    if #to_release > 0 and vx.mark_heavy then
        vx.mark_heavy(`release {#to_release}`)
    end
    local posed_map: { [string]: boolean } = {}
    for _, h in ipairs(to_release) do
        local g = guests[h]
        if g and g.posed then
            posed_map[h] = true
        end
    end
    guests = {}
    guest_list = {}
    injured_until = {}
    sync_emote = nil
    sync_on = false
    ui.sync_count = 0
    last_sync_logged = -1

    for idx, h in ipairs(to_release) do
        if not guests[h] then
            prop_stop(h)
            if posed_map[h] then
                pose_stop(h)
            end
            if exists(h) then
                call("ENTITY::FREEZE_ENTITY_POSITION", "h,b->", h, false)
                set_ik_enabled(h, true)
                if not flag("ENTITY::IS_ENTITY_DEAD", h) and not flag("PED::IS_PED_RAGDOLL", h) and not in_vehicle(h) then
                    clear_tasks(h, false)
                end
                lock_guest_state(h, false, true)
            end
        end
        if allow_yield and idx % 12 == 0 then
            yield_tick()
        end
    end
end

local function all_world_peds(ped: string, px: number, py: number, pz: number): { string }
    local now_s = vx.scan_clock or 0
    if pose.ready and #ped == 16 and (#pool_peds == 0 or (now_s - (vx.last_scan_t or -99.0)) >= 0.75) then
        vx.last_scan_t = now_s
        pcall(vise.events.emit, "vi_emotes:pose", {
            cmd = "scan_peds",
            ped = hex_handle(ped),
            x = string.format("%.2f", px),
            y = string.format("%.2f", py),
            z = string.format("%.2f", pz),
            r = tostring(settings.sync_radius),
        })
    end
    local out = {}
    local seen: { [string]: boolean } = {}
    for _, h in ipairs(pool_peds) do
        if not seen[h] then
            seen[h] = true
            table.insert(out, h)
        end
    end
    for _, h in ipairs(nearby_peds(ped)) do
        if not seen[h] then
            seen[h] = true
            table.insert(out, h)
        end
    end
    return out
end

local sync_clock = 0.0
-- notes the last big Party Mode pass for the hitch log (vise.on_tick input handler)
function vx.mark_heavy(what: string)
    vx.heavy_work = what
    vx.heavy_at = sync_clock
end
local recruit_t = 0.0

-- Returns true if the NPC was hit by a vehicle, took damage, ragdolled, or died:
-- in all of these cases they must be immediately unfrozen & released so they can be run over / die naturally.
local function guest_hurt_or_dead(h: string, g: GuestState?): boolean
    if flag("ENTITY::IS_ENTITY_DEAD", h)
        or flag("PED::IS_PED_RAGDOLL", h)
        or flag("ENTITY::HAS_ENTITY_BEEN_DAMAGED_BY_ANY_VEHICLE", h)
    then
        return true
    end
    local oks, spd = call("ENTITY::GET_ENTITY_SPEED", "h->f32", h)
    if oks and type(spd) == "number" and spd == spd and spd > 1.8 then
        return true
    end
    local hp = health(h)
    if hp ~= nil and g ~= nil and g.hp ~= nil and hp < (g.hp :: number) - 1 then
        return true
    end
    return false
end

local function can_keep_guest(h: string, g: GuestState?): (boolean, boolean)
    if not exists(h) then
        return false, false
    end
    if guest_hurt_or_dead(h, g) then
        return false, true
    end
    if in_vehicle(h) or is_attached_blocking(h) or flag("PED::IS_PED_SWIMMING", h) then
        return false, false
    end
    return true, false
end

local function guest_broke_state(h: string, g: GuestState): boolean
    if flag("ENTITY::IS_ENTITY_ATTACHED_TO_ANY_OBJECT", h)
        or flag("PED::IS_PED_FLEEING", h)
        or flag("PED::IS_PED_IN_MELEE_COMBAT", h)
        or flag("PED::IS_PED_SHOOTING", h)
        or flag("PED::IS_PED_RUNNING_MOBILE_PHONE_TASK", h)
        or flag("TASK::IS_PED_RUNNING_TASK_ITEM_INTERACTION", h)
        or flag("TASK::IS_PED_WALKING", h)
        or flag("TASK::IS_PED_RUNNING", h)
        or flag("TASK::IS_PED_SPRINTING", h)
    then
        return true
    end
    if g.posed and is_in_scenario(h) then
        return true
    end
    return false
end

local function enforce_guest_lock(h: string, g: GuestState)
    if flag("ENTITY::IS_ENTITY_ATTACHED_TO_ANY_OBJECT", h) then
        call("ENTITY::DETACH_ENTITY", "h,b,b->", h, true, true)
    end
    if g.posed and is_in_scenario(h) then
        call("PED::SET_PED_SHOULD_PLAY_IMMEDIATE_SCENARIO_EXIT", "h->", h)
    end
    lock_guest_state(h, true, g.posed, g.frozen == true)
    call("TASK::CLEAR_PED_SECONDARY_TASK", "h->", h)
    clear_tasks(h, true)
    level_upright(h)
    call("ENTITY::SET_ENTITY_VELOCITY", "h,v3->", h, 0.0, 0.0, 0.0)
    if g.frozen then
        call("ENTITY::FREEZE_ENTITY_POSITION", "h,b->", h, false)
        g.frozen = false
    end
    if g.posed then
        call("TASK::TASK_STAND_STILL", "h,i32->", h, -1)
        set_ik_enabled(h, false)
    elseif sync_emote and not sync_emote.pose and sync_emote.hash then
        start_scenario(h, sync_emote.hash)
    end
end

-- ---------------------------------------------------------------------------
-- Group emotes (Fortnite group emotes, e.g. You Never Can Tell): the people closest to the player,
-- within GROUP_RADIUS, take the other roles. Each role has its own clip and its place around the
-- player (Fortnite's GroupEmotePositionOffset: x right, y forward, metres, yaw added to the player's
-- heading), and plays in time with the player's clip (sync_clip). They stop with the player's emote.
-- ---------------------------------------------------------------------------

vx.GROUP_RADIUS = 3.0
vx.CONGA_RADIUS = 4.5 -- Conga Line: people you walk past a bit farther away join too
vx.partners = {}       -- [handle] = { role, frozen, freeze_at, hp }
vx.partner_list = {}
vx.partner_emote = nil

function vx.hand_ik_send(h: string, side: string, dr: number, df: number, dz: number, w: number)
    if not pose.ready or #h ~= 16 then
        return
    end
    pcall(vise.events.emit, "vi_emotes:pose", {
        cmd = "hand_ik",
        ped = hex_handle(h),
        side = side,
        dx = string.format("%.4f", dr),
        dy = string.format("%.4f", df),
        dz = string.format("%.4f", dz),
        w = string.format("%.3f", w),
    })
end

function vx.hand_ik_clear(h: string?)
    if not h or not pose.ready or #h ~= 16 then
        return
    end
    pcall(vise.events.emit, "vi_emotes:pose", {
        cmd = "hand_ik",
        ped = hex_handle(h),
        side = "B",
        dx = "0",
        dy = "0",
        dz = "0",
        w = "0",
    })
end

function vx.bone_side(name: string?): string?
    if type(name) ~= "string" then
        return nil
    end
    if string.find(name, "_L_", 1, true) then
        return "L"
    end
    if string.find(name, "_R_", 1, true) then
        return "R"
    end
    return nil
end

function vx.ped_basis(h: string, ffx: number, ffy: number): (number, number, number, number)
    local okf, fx, fy = call("ENTITY::GET_ENTITY_FORWARD_VECTOR", "h->v3", h)
    if okf and type(fx) == "number" and type(fy) == "number" and fx * fx + fy * fy >= 0.25 then
        local fl = math.sqrt(fx * fx + fy * fy)
        fx, fy = fx / fl, fy / fl
        return fx, fy, fy, -fx
    end
    return ffx, ffy, ffy, -ffx
end

function vx.partner_free(h: string)
    vx.hand_ik_clear(h)
    pose_stop(h)
    if exists(h) then
        call("ENTITY::FREEZE_ENTITY_POSITION", "h,b->", h, false)
        set_ik_enabled(h, true)
        if not flag("ENTITY::IS_ENTITY_DEAD", h) and not flag("PED::IS_PED_RAGDOLL", h) and not in_vehicle(h) then
            clear_tasks(h, false)
        end
        lock_guest_state(h, false, true)
    end
end

-- puts a partner on its spot (x, y on the player's floor, facing set by its role); true when it took
function vx.partner_place(h: string, p): boolean
    call("ENTITY::FREEZE_ENTITY_POSITION", "h,b->", h, false)
    local ok = call("ENTITY::SET_ENTITY_COORDS_NO_OFFSET", "h,v3,b,b,b,f32->", h, p.tx, p.ty, p.tz, false, false, false, 0.0)
    local gx, gy = coords(h)
    if not ok or not gx or (gx - p.tx) ^ 2 + ((gy :: number) - p.ty) ^ 2 > 0.04 then
        call("ENTITY::SET_ENTITY_COORDS", "h,v3,b,b,b,f32->", h, p.tx, p.ty, p.tz, false, false, false, 0.0)
        gx, gy = coords(h)
    end
    call("ENTITY::SET_ENTITY_HEADING", "h,f32->", h, p.heading)
    call("ENTITY::SET_ENTITY_VELOCITY", "h,v3->", h, 0.0, 0.0, 0.0)
    if p.frozen then
        call("ENTITY::FREEZE_ENTITY_POSITION", "h,b->", h, true)
    end
    return gx ~= nil and (gx - p.tx) ^ 2 + ((gy :: number) - p.ty) ^ 2 <= 0.04
end

-- how far a partner is from its spot: metres (horizontal), degrees
function vx.partner_error(h: string, p): (number, number)
    local gx, gy = coords(h)
    if not gx then
        return 999, 0
    end
    local d = math.sqrt((gx - p.tx) ^ 2 + ((gy :: number) - p.ty) ^ 2)
    local dh = (heading(h) - p.heading + 3 * math.pi) % (2 * math.pi) - math.pi -- radians (GTA VI)
    return d, math.deg(dh)
end

vx.probe_results = {}
vx.probe_gen = 0

function vx.group_release()
    local list = vx.partner_list
    vx.partner_list = {}
    vx.partners = {}
    vx.partner_emote = nil
    vx.group_fr = nil
    vx.group_moving = false
    vx.group_settle_until = 0
    vx.trail = nil
    vx.group_player_clip = nil
    vx.group_jl_dir = nil
    table.clear(vx.touch_learn)
    table.clear(vx.probe_results)
    vx.hand_ik_clear(player_ped())
    for _, h in ipairs(list) do
        vx.partner_free(h)
    end
end

function vx.group_drop(h: string)
    if not vx.partners[h] then
        return
    end
    vx.partners[h] = nil
    local kept = {}
    for _, ph in ipairs(vx.partner_list) do
        if ph ~= h then
            table.insert(kept, ph)
        end
    end
    vx.partner_list = kept
    vx.partner_free(h)
end

-- people standing within GROUP_RADIUS of the player (same floor), closest first
function vx.group_candidates(ped: string, px: number, py: number, pz: number)
    local out = {}
    local seen: { [string]: boolean } = {}
    local rad = if vx.conga_emote then vx.CONGA_RADIUS else vx.GROUP_RADIUS
    local r2 = rad * rad
    local function consider(h: string)
        if seen[h] or h == ped then
            return
        end
        seen[h] = true
        local x, y, z = coords(h)
        if not x then
            return
        end
        local dx, dy, dz = x - px, (y :: number) - py, (z :: number) - pz
        local d2 = dx * dx + dy * dy
        if d2 > r2 or math.abs(dz) > 1.5 then
            return
        end
        if flag("PED::IS_PED_A_PLAYER", h) or not flag("PED::IS_PED_HUMAN", h) or not can_recruit_guest(h) then
            return
        end
        table.insert(out, { h = h, d2 = d2 })
    end
    for _, h in ipairs(nearby_peds(ped)) do
        consider(h)
    end
    if vx.conga_emote or #vx.partner_list >= 6 then
        -- the game's nearby list holds only the ~16 closest peds: with a long line they are all partners
        -- and nobody new was ever found (the Conga Line stopped growing at 16). The plugin's scan is
        -- sorted by distance: its first 64 are enough
        vx.scan_clock = sync_clock
        local w = all_world_peds(ped, px, py, pz)
        for i = 1, math.min(#w, 64) do
            consider(w[i])
        end
    end
    for _, h in ipairs(guest_list) do
        consider(h)
    end
    table.sort(out, function(a, b)
        return a.d2 < b.d2
    end)
    return out
end

-- world position of a ped bone by name (nil when the game does not give it)
function vx.bone_at(h: string, name: string): (number?, number?, number?)
    local okb, b = call("PED::GET_PED_BONE_INDEX", "h,u32->i32", h, vise.joaat(name))
    if not okb or type(b) ~= "number" or b < 0 then
        return nil
    end
    local ok, x, y, z = call("ENTITY::GET_WORLD_POSITION_OF_ENTITY_BONE", "h,i32->v3", h, b)
    if not ok or type(x) ~= "number" or type(y) ~= "number" or type(z) ~= "number" or (x == 0 and y == 0 and z == 0) then
        return nil
    end
    return x, y, z
end

-- a ped's body size and how high its origin sits above its feet. Size = leg length (thigh->calf->foot,
-- the same in any pose) over the 0.86 m reference, clamped like the pose plugin scales the dance's root
-- motion, so the group spacing grows and shrinks with the bodies (nobody is stretched).
function vx.ped_size(h: string): (number, number?)
    local legs, n = 0, 0
    local foot_z = nil
    for _, side in ipairs({ "L", "R" }) do
        local tx, ty, tz = vx.bone_at(h, `SKEL_{side}_Thigh`)
        local cx, cy, cz = vx.bone_at(h, `SKEL_{side}_Calf`)
        local fx, fy, fz = vx.bone_at(h, `SKEL_{side}_Foot`)
        if tx and cx and fx then
            local a = math.sqrt((tx - cx) ^ 2 + ((ty :: number) - (cy :: number)) ^ 2 + ((tz :: number) - (cz :: number)) ^ 2)
            local b = math.sqrt((cx - fx) ^ 2 + ((cy :: number) - (fy :: number)) ^ 2 + ((cz :: number) - (fz :: number)) ^ 2)
            if a + b > 0.35 and a + b < 1.5 then
                legs += a + b
                n += 1
            end
        end
        if fz then
            foot_z = if foot_z then math.min(foot_z, fz :: number) else fz
        end
    end
    local size = if n > 0 then math.clamp(legs / n / 0.86, 0.7, 1.3) else 1.0
    local _, _, oz = coords(h)
    local drop = if oz and foot_z then (oz :: number) - (foot_z :: number) else nil
    return size, drop
end

function vx.shoulder_z(h: string): number?
    local _, _, lz = vx.bone_at(h, "SKEL_L_UpperArm")
    local _, _, rz = vx.bone_at(h, "SKEL_R_UpperArm")
    if lz and rz then
        return ((lz :: number) + (rz :: number)) * 0.5
    end
    return lz or rz
end

-- the player's place and facing when the group emote starts: every role keeps its spot around it
function vx.group_frame(ped: string)
    local px, py, pz = coords(ped)
    if not px then
        return nil
    end
    -- GTA VI entity headings are RADIANS (GET/SET_ENTITY_HEADING, binary-verified in VISE's examples)
    local hd = heading(ped)
    local okf, fx, fy = call("ENTITY::GET_ENTITY_FORWARD_VECTOR", "h->v3", ped)
    if not okf or type(fx) ~= "number" or type(fy) ~= "number" or fx * fx + fy * fy < 0.25 then
        fx, fy = -math.sin(hd), math.cos(hd)
    end
    local fl = math.sqrt(fx * fx + fy * fy)
    fx, fy = fx / fl, fy / fl
    -- which way headings turn (GTA V: counter-clockwise), read from the game's own forward vector, so a
    -- role's yaw (degrees, counter-clockwise like GTA) turns the right way whatever the convention
    local ccw = (-math.sin(hd) - fx) ^ 2 + (math.cos(hd) - fy) ^ 2 <= (math.sin(hd) - fx) ^ 2 + (math.cos(hd) - fy) ^ 2
    local size, drop = vx.ped_size(ped)
    return { ped = ped, px = px, py = py :: number, pz = pz :: number, hd = hd, fx = fx, fy = fy, rx = fy, ry = -fx, -- right of forward (z up)
        ys = if ccw then 1 else -1, size = size, feet_z = if drop then (pz :: number) - drop else nil,
        sh_z = vx.shoulder_z(ped) }
end

-- Fixed millimeter-calibrated partner offsets (right, fwd in leader frame, metres) for the two
-- fixed story protagonists: Jason (size 0.91, leg 0.83m) <-> Lucia (size 1.04, leg 0.87m), whatever their outfit's
-- bone count. Until 20/12 the two names were the wrong way round here (the spots were always right for the pair
-- they were measured on: only the labels were swapped).
-- Key format: "<emote>:<role>:J2L" (Jason leader, Lucia partner) or "<emote>:<role>:L2J" (Lucia leader, Jason partner).
-- Derived directly from live vise.log probe measurements with err = 0.0mm; all other NPC pairs stay dynamic.
vx.JL_FIXED = {
    -- Bear Hug (identical spot both ways: bearhug_j / bearhug_l are exact 180-deg mirrors; Lucia plays bearhug_j)
    ["bearhug:1:L2J"]    = { x =  0.040, y = 1.120 },
    ["bearhug:1:J2L"]    = { x =  0.040, y = 1.120 },
    -- High Five (right hand slap)
    ["highfive:1:L2J"]   = { x =  0.80, y = 1.08 },
    ["highfive:1:J2L"]   = { x =  0.77, y = 1.03 },
    -- Fusion! Hah!! (both top & bottom index fingers)
    ["fusionhah:1:L2J"]  = { x = -1.42, y = 0.08 },
    ["fusionhah:1:J2L"]  = { x = -1.39, y = 0.02 },
    -- Shake & Split (right hand handshake)
    ["shakesplit:1:L2J"] = { x = -0.08, y = 1.21 },
    ["shakesplit:1:J2L"] = { x = -0.09, y = 1.10 },
    -- Feel It (both hands clasped)
    ["feelit:1:L2J"]     = { x =  0.03, y = 1.23 },
    ["feelit:1:J2L"]     = { x =  0.00, y = 1.18 },
    -- Side-by-side / facing non-touch group emotes
    ["lastforever:1:L2J"]  = { x =  1.47, y = 0.00 },
    ["lastforever:1:J2L"]  = { x =  1.47, y = 0.00 },
    ["nevercantell:1:L2J"] = { x =  0.00, y = 1.13 },
    ["nevercantell:1:J2L"] = { x =  0.00, y = 1.13 },
    -- Fortnite-direct group emotes: from the "dyn spot" the Jason/Lucia probes logged on 20/12 (both ways, mean of
    -- the plays; Jason-leads Fist Bump / Boop! / Bazooka re-measured with the dense 0.08 s contact sampling and
    -- Boop!'s nose target). Bazooka keeps 0.80 m on purpose (the handshake alone asks 0.65-0.67 m and the bodies go through
    -- each other): the arms reach the rest.
    ["fistbump:1:L2J"]   = { x =  0.026, y = 1.433 },
    ["fistbump:1:J2L"]   = { x =  0.018, y = 1.359 },
    ["boop:1:L2J"]       = { x =  0.036, y = 1.013 },
    ["boop:1:J2L"]       = { x = -0.028, y = 0.975 },
    ["illegal:1:L2J"]    = { x =  0.019, y = 1.390 },
    ["illegal:1:J2L"]    = { x = -0.009, y = 1.397 },
    ["bazooka:1:L2J"]    = { x = -0.80, y = -0.003 },
    ["bazooka:1:J2L"]    = { x = -0.80, y = -0.080 },
    ["businessupfront:1:L2J"] = { x = -0.010, y = 1.430 },
    ["businessupfront:1:J2L"] = { x = -0.052, y = 1.419 },
}

vx.PROTAG_MODELS = {
    ["0XC2EF4E3028B7EF11"] = true, -- vise-validate: model-hash (a protagonist; which one is not verified)
    ["0X0D55AC9A19F4487A"] = true, -- vise-validate: model-hash (the other protagonist)
}

function vx.jl_dir_from_size(s_a: number, s_b: number): string?
    -- Fast frame-0 match: Lucia measures 1.04, Jason 0.91 (leg bones; checked in game 20/12: the 0.91 player was Jason)
    if s_a >= 1.01 and s_a <= 1.07 and s_b >= 0.88 and s_b <= 0.94 then
        return "L2J"
    elseif s_b >= 1.01 and s_b <= 1.07 and s_a >= 0.88 and s_a <= 0.94 then
        return "J2L"
    end
    return nil
end

function vx.jl_dir_from_peds(ped_a: string?, ped_b: string?, s_a: number?, s_b: number?, skel_a: number?, skel_b: number?): string?
    -- Outfit/hair changes alter GTA VI protagonist bone counts (e.g. Jason 867 vs 902),
    -- so identify Jason <-> Lucia via immutable entity model hashes first.
    if ped_a and ped_b then
        local oka, ma = call("ENTITY::GET_ENTITY_MODEL", "h->u64", ped_a)
        local okb, mb = call("ENTITY::GET_ENTITY_MODEL", "h->u64", ped_b)
        if oka and okb and type(ma) == "string" and type(mb) == "string" then
            local ua, ub = string.upper(ma), string.upper(mb)
            if ua ~= ub and vx.PROTAG_MODELS[ua] and vx.PROTAG_MODELS[ub] then
                local sa_v = s_a or vx.ped_size(ped_a)
                local sb_v = s_b or vx.ped_size(ped_b)
                if math.abs(sa_v - sb_v) > 0.04 then
                    return if sa_v > sb_v then "L2J" else "J2L" -- the longer legs are Lucia's
                end
                return if ua == "0XC2EF4E3028B7EF11" then "L2J" else "J2L" -- vise-validate: model-hash
            end
            if not (skel_a and skel_b and skel_a >= 700 and skel_b >= 700) then
                return nil
            end
        end
    end
    -- Fallback for story/cutscene hero model variants (hero rigs have >= 700 bones vs crowd NPCs ~200-450)
    if skel_a and skel_b then
        if skel_a >= 700 and skel_b >= 700 and s_a and s_b then
            return vx.jl_dir_from_size(s_a, s_b)
        end
        return nil
    end
    if s_a and s_b then
        return vx.jl_dir_from_size(s_a, s_b)
    end
    return nil
end

-- Picks the player's actual clip for character-keyed Jason <-> Lucia group emotes (e.g. Bear Hug: Lucia always
-- plays bearhug_j, Jason bearhug_l, so the two directions are exact 180-deg mirrors).
function vx.pick_group_player_clip(ped: string, emote): string
    vx.group_player_clip = nil
    vx.group_jl_dir = nil
    if not emote.jl_clips or not emote.group then
        return emote.pose
    end
    local px, py, pz = coords(ped)
    if not px then
        return emote.pose
    end
    local cands = vx.group_candidates(ped, px, py :: number, pz :: number)
    if #cands == 0 then
        return emote.pose
    end
    local psize = vx.ped_size(ped)
    local csize = vx.ped_size(cands[1].h)
    local jl_dir = vx.jl_dir_from_peds(ped, cands[1].h, psize, csize)
    local pair = if jl_dir then emote.jl_clips[jl_dir] else nil
    if pair and type(pair.player) == "string" and pair.player ~= "" then
        vx.group_player_clip = pair.player
        vx.group_jl_dir = jl_dir
        return pair.player
    end
    return emote.pose
end

-- puts person h on role i of the group emote, in time with the player's clip
function vx.partner_add(emote, fr, i: number, h: string, moving: boolean?)
    local role = emote.group[i]
    if guests[h] then
        -- a party guest standing next to you takes the role: it leaves the party
        guests[h] = nil
        vx.left_party = true
    end
    local psize, pdrop = vx.ped_size(h)
    local tz = if fr.feet_z and pdrop then math.clamp(fr.feet_z + pdrop, fr.pz - 0.35, fr.pz + 0.35) else fr.pz
    local k = (fr.size + psize) / 2
    local fix_key = `{emote.pose}:{i}`
    local jl_dir = vx.jl_dir_from_peds(fr.ped, h, fr.size, psize)
    local jl_spot = if jl_dir then vx.JL_FIXED[`{fix_key}:{jl_dir}`] else nil
    local x = if jl_spot then jl_spot.x else (tonumber(role.x) or 0) * k
    local y = if jl_spot then jl_spot.y else (tonumber(role.y) or 0) * k
    local tx = fr.px + fr.rx * x + fr.fx * y
    local ty = fr.py + fr.ry * x + fr.fy * y
    local th = (fr.hd + fr.ys * math.rad(tonumber(role.yaw) or 0)) % (2 * math.pi)
    if role.trail and vx.trail and vx.partner_emote == emote then
        local qx, qy, qfx, qfy = vx.trail_point(fr.px, fr.py, math.max(0.3, -(tonumber(role.y) or 0) * vx.QUEUE_K))
        tx, ty = qx, qy
        th = (if fr.ys > 0 then math.atan2(-qfx, qfy) else math.atan2(qfx, qfy)) % (2 * math.pi)
    end
    lock_guest_state(h, true, true, true)
    call("ENTITY::CLEAR_ENTITY_LAST_DAMAGE_ENTITY", "h->", h)
    if flag("ENTITY::IS_ENTITY_ATTACHED_TO_ANY_OBJECT", h) then
        call("ENTITY::DETACH_ENTITY", "h,b,b->", h, true, true)
    end
    if is_in_scenario(h) then
        call("PED::SET_PED_SHOULD_PLAY_IMMEDIATE_SCENARIO_EXIT", "h->", h)
    end
    call("TASK::CLEAR_PED_SECONDARY_TASK", "h->", h)
    clear_tasks(h, true)
    local ox, oy, oz = coords(h)
    -- its root height above the ground as the game's physics keeps it (moving group emotes put it back there
    -- on every step); a seated or odd one is not trusted, yours stands in for it
    local rh0, ankle0 = nil, nil
    if ox and not is_in_scenario(h) then
        local g0 = vx.ground_z(ox, oy :: number, oz :: number)
        if g0 then
            local v = (oz :: number) - g0
            if v > 0.6 and v < 1.4 and (not vx.player_rh or math.abs(v - vx.player_rh) < 0.2) then
                rh0 = v
                -- its ankles above the ground standing on its own: where a planted foot belongs
                local fz = vx.foot_min_z(h, nil)
                if fz and fz - g0 > 0.03 and fz - g0 < 0.2 then
                    ankle0 = fz - g0
                end
            end
        end
    end
    local yang = fr.ys * math.rad(tonumber(role.yaw) or 0)
    local yc, ys = math.cos(yang), math.sin(yang)
    local pfx = fr.fx * yc - fr.fy * ys
    local pfy = fr.fx * ys + fr.fy * yc
    local jl_pair = if i == 1 and jl_dir and emote.jl_clips then emote.jl_clips[jl_dir] else nil
    local partner_clip = if jl_pair and type(jl_pair.partner) == "string" and jl_pair.partner ~= "" then jl_pair.partner else tostring(role.clip)
    local sync_clip = vx.group_player_clip or emote.pose
    local role_touch = role.touch
    if jl_dir == "J2L" and role.touch_j2l then
        role_touch = role.touch_j2l
    elseif jl_dir == "L2J" and role.touch_l2j then
        role_touch = role.touch_l2j
    end
    vx.probe_gen += 1
    local p = { role = i, frozen = false, freeze_at = sync_clock + 0.45, hp = health(h),
        tx = tx, ty = ty, tz = tz, tx_base = tx, ty_base = ty, heading = th, fx = pfx, fy = pfy,
        psize = psize, jl_locked = jl_spot ~= nil, dh_z = 0.0, ik = {}, probes = {}, probe_done = false, probe_tries = 0,
        probe_gen = vx.probe_gen, fixes = 0, k = k, fix_key = fix_key, touch = role_touch,
        drop = pdrop, dz0 = tz - fr.pz, -- for moving group emotes: root height above the feet, height vs yours
        min_dist = (tonumber(role.min_dist) or 0.0) * k, rh = rh0, ankle0 = ankle0, rh_adj = 0.0 }
    local placed = vx.partner_place(h, p)
    local psh_z = vx.shoulder_z(h)
    if fr.sh_z and psh_z then
        p.dh_z = math.clamp((fr.sh_z :: number) - (psh_z :: number), -0.35, 0.35)
    else
        p.dh_z = math.clamp((fr.size - psize) * 1.45, -0.35, 0.35)
    end
    local ed, eh = vx.partner_error(h, p)
    vise.log(TAG .. string.format(
        "group partner %d (%s): player (%.2f, %.2f) heading %.0f size %.2f -> spot (%.2f, %.2f, z %+.2f) heading %.0f size %.2f (spacing x%.2f); was (%.2f, %.2f), now %.2f m / %.0f deg off%s",
        i, partner_clip, fr.px, fr.py, math.deg(fr.hd), fr.size, tx, ty, tz - fr.pz, math.deg(th), psize, k, ox or 0, oy or 0, ed, eh,
        if placed then "" else " (TELEPORT FAILED)"))
    call("TASK::TASK_STAND_STILL", "h,i32->", h, -1)
    set_ik_enabled(h, false)
    if moving then
        -- you are walking: straight into the walk, carried by group_move_tick (never frozen meanwhile)
        p.freeze_at = math.huge
        p.mv_t = 0.0
        call("ENTITY::FREEZE_ENTITY_POSITION", "h,b->", h, true)
        pose_play(h, partner_clip .. "_move", { sync = "1", sync_clip = sync_clip .. "_move", fixed_facing = "1" })
    else
        pose_play(h, partner_clip, { sync = "1", sync_clip = sync_clip, fixed_facing = "1" })
    end
    vx.partners[h] = p
    table.insert(vx.partner_list, h)
end

function vx.prune_guest_list()
    if not vx.left_party then
        return
    end
    vx.left_party = false
    local kept = {}
    for _, gh in ipairs(guest_list) do
        if guests[gh] then
            table.insert(kept, gh)
        end
    end
    guest_list = kept
    ui.sync_count = #guest_list
end

function vx.group_start(ped: string, emote)
    local pclip, jdir = vx.group_player_clip, vx.group_jl_dir
    vx.group_release()
    vx.group_player_clip, vx.group_jl_dir = pclip, jdir
    local roles = emote.group
    if type(roles) ~= "table" or #roles == 0 or not pose_usable(emote) then
        return
    end
    local fr = vx.group_frame(ped)
    if not fr then
        return
    end
    vx.group_fr = fr
    vx.partner_emote = emote
    vx.group_fill_at = sync_clock + 0.6
    local cands = vx.group_candidates(ped, fr.px, fr.py, fr.pz)
    if #cands == 0 and settings.group_wait_toast then
        toast(`{emote.label}: nobody within {vx.GROUP_RADIUS} m yet`)
    end
    for i = 1, math.min(#roles, #cands) do
        vx.partner_add(emote, fr, i, cands[i].h)
    end
    vx.prune_guest_list()
    vise.log(TAG .. `group emote {emote.pose}: {#vx.partner_list} of {#roles} partner role(s) filled ({#cands} within {vx.GROUP_RADIUS} m)`)
end

-- looping group emotes: people who come close later take the free roles, in time with everyone
function vx.group_fill(ped: string)
    local emote = vx.partner_emote
    if not emote or current ~= emote or not emote.loop or not vx.group_fr or sync_clock < (vx.group_fill_at or 0) then
        return
    end
    -- walking emotes (Toony Stride): people you walk past join the line while you walk, like in Fortnite
    local moving_join = walking and emote.walk == true
    if (vx.group_moving or walking) and not moving_join then
        return
    end
    vx.group_fill_at = sync_clock + (if moving_join then 0.3 else 0.6)
    local roles = emote.group
    if #vx.partner_list >= #roles then
        return
    end
    local used = {}
    for _, h in ipairs(vx.partner_list) do
        used[vx.partners[h].role] = true
    end
    local fr = vx.group_fr
    if moving_join then
        -- spots behind where you are now (the line then settles onto your path)
        fr = vx.group_frame(ped) or fr
    end
    local added = 0
    for _, c in ipairs(vx.group_candidates(ped, fr.px, fr.py, fr.pz)) do
        if not vx.partners[c.h] then
            local free = nil
            for i = 1, #roles do
                if not used[i] then
                    free = i
                    break
                end
            end
            if not free then
                break
            end
            used[free] = true
            vx.partner_add(emote, fr, free, c.h, moving_join)
            added += 1
        end
    end
    if added > 0 then
        vx.prune_guest_list()
        if moving_join and not vx.group_moving then
            -- you were walking alone: the group walks from now on
            vx.group_moving = true
            vx.trail = nil
        end
        vise.log(TAG .. `group emote {emote.pose}: {added} more joined ({#vx.partner_list} of {#roles} roles){if moving_join then " while walking" else ""}`)
    end
end

-- Hands that should touch (catalog `touch` on a role): during the contact window the real hand bones of you
-- and the partner are compared with the gap the Fortnite animation has there (scaled to both bodies), and
-- the partner slides a few cm at a time until they meet. What it learns is kept for the next plays of the
-- emote (placed right from the start). learn_only contacts (an instant, like a high five slap) never move
-- the partner mid-move: they only teach the next play. Only the partner's spot changes: no bone is touched.
vx.touch_fix = {}
vx.touch_learn = {}
vx.TOUCH_MAX = 0.45 -- the most a role is ever moved from its catalog spot (metres)
function vx.touch_gap(gap, t: number): (number?, number?)
    local n = #gap
    if n == 0 then
        return nil
    end
    if t <= gap[1][1] then
        return gap[1][2], gap[1][3]
    end
    for j = 2, n do
        local b = gap[j]
        if t <= b[1] then
            local a = gap[j - 1]
            local u = (t - a[1]) / math.max(b[1] - a[1], 1e-3)
            return a[2] + (b[2] - a[2]) * u, a[3] + (b[3] - a[3]) * u
        end
    end
    return gap[n][2], gap[n][3]
end

-- Parses a probe_contact `pts` timeline string into samples in each ped's canonical body frame.
function vx.parse_probe_pts(pts_str: string?)
    local out = {}
    if type(pts_str) ~= "string" or pts_str == "" then
        return out
    end
    for item in string.gmatch(pts_str, "[^;]+") do
        local vals = {}
        for v in string.gmatch(item, "[^,]+") do
            table.insert(vals, tonumber(v))
        end
        if #vals >= 19 then
            table.insert(out, {
                t = vals[1],
                ax = vals[2], ay = vals[3], az = vals[4],
                bx = vals[5], by = vals[6], bz = vals[7],
                sax = vals[8], say = vals[9], saz = vals[10],
                sbx = vals[11], sby = vals[12], sbz = vals[13],
                wax = vals[14], way = vals[15], waz = vals[16],
                wbx = vals[17], wby = vals[18], wbz = vals[19],
            })
        elseif #vals >= 13 then
            table.insert(out, {
                t = vals[1],
                ax = vals[2], ay = vals[3], az = vals[4],
                bx = vals[5], by = vals[6], bz = vals[7],
                sax = vals[8], say = vals[9], saz = vals[10],
                sbx = vals[11], sby = vals[12], sbz = vals[13],
                wax = vals[2], way = vals[3], waz = vals[4],
                wbx = vals[5], wby = vals[6], wbz = vals[7],
            })
        end
    end
    return out
end

function vx.parse_reach_pair(s: string?): (number, number)
    if type(s) ~= "string" or s == "" then
        return 0.0, 0.0
    end
    local a, b = string.match(s, "^([^,]+),([^,]+)$")
    return tonumber(a) or 0.0, tonumber(b) or 0.0
end

-- Clamps wrist offset (vx, vy, vz) relative to shoulder socket inside [rmin, rmax] (matching C++ hand_ik).
function vx.clamp_to_reach(wx: number, wy: number, wz: number, rmin: number, rmax: number): (number, number, number)
    if rmax <= 0.05 then
        return wx, wy, wz
    end
    local d = math.sqrt(wx * wx + wy * wy + wz * wz)
    if d < 1e-4 then
        return wx, wy, wz
    end
    if d > rmax then
        local k = rmax / d
        return wx * k, wy * k, wz * k
    elseif rmin > 0.0 and d < rmin then
        local k = rmin / d
        return wx * k, wy * k, wz * k
    end
    return wx, wy, wz
end

-- Reach-aware 50/50 split of world-space hand delta (dx, dy, dz) between ped A (leader) and ped B (partner).
-- If one ped's arm hits its real spherical reach shell around its shoulder, the leftover residual transfers
-- automatically to the other ped so hands still meet accurately on tall/short or straight-arm pairs.
function vx.split_reach(
    dx: number, dy: number, dz: number,
    awx: number, awy: number, awz: number, armin: number, armax: number,
    bwx: number, bwy: number, bwz: number, brmin: number, brmax: number
): (number, number, number, number, number, number, number, number)
    -- Weight slightly by available arm-reach slack (capped near 50/50) so on fixed-height pairs
    -- like Jason <-> Lucia the longer/bent arm smoothly helps before the shorter arm locks out.
    local wa = 0.5
    if armax > 0.05 and brmax > 0.05 then
        local la = math.sqrt(awx * awx + awy * awy + awz * awz)
        local lb = math.sqrt(bwx * bwx + bwy * bwy + bwz * bwz)
        local sa = math.max(0.025, armax - la)
        local sb = math.max(0.025, brmax - lb)
        wa = math.clamp(sa / (sa + sb), 0.38, 0.62)
    end
    local wb = 1.0 - wa
    local ax, ay, az = -wa * dx, -wa * dy, -wa * dz
    local bx, by, bz = wb * dx, wb * dy, wb * dz
    if armax <= 0.05 and brmax <= 0.05 then
        return ax, ay, az, bx, by, bz, 0.0, 0.0
    end
    local moved = 0.0
    for _ = 1, 3 do
        -- Clamp A to its real shoulder reach, push leftover onto B
        local cax, cay, caz = vx.clamp_to_reach(awx + ax, awy + ay, awz + az, armin, armax)
        local nax, nay, naz = cax - awx, cay - awy, caz - awz
        local rax, ray, raz = nax - ax, nay - ay, naz - az
        if rax * rax + ray * ray + raz * raz > 1e-6 then
            ax, ay, az = nax, nay, naz
            bx += rax
            by += ray
            bz += raz
            moved = math.max(moved, math.sqrt(rax * rax + ray * ray + raz * raz))
        end
        -- Clamp B to its real shoulder reach, push leftover onto A
        local cbx, cby, cbz = vx.clamp_to_reach(bwx + bx, bwy + by, bwz + bz, brmin, brmax)
        local nbx, nby, nbz = cbx - bwx, cby - bwy, cbz - bwz
        local rbx, rby, rbz = nbx - bx, nby - by, nbz - bz
        if rbx * rbx + rby * rby + rbz * rbz > 1e-6 then
            bx, by, bz = nbx, nby, nbz
            ax += rbx
            ay += rby
            az += rbz
            moved = math.max(moved, math.sqrt(rbx * rbx + rby * rby + rbz * rbz))
        end
    end
    -- Final safety clamp on A & compute true remaining unreachable gap (0.000m when both arms meet!)
    local fax, fay, faz = vx.clamp_to_reach(awx + ax, awy + ay, awz + az, armin, armax)
    ax, ay, az = fax - awx, fay - awy, faz - awz
    local err_x = (bx - ax) - dx
    local err_y = (by - ay) - dy
    local err_z = (bz - az) - dz
    local unreach = math.sqrt(err_x * err_x + err_y * err_y + err_z * err_z)
    return ax, ay, az, bx, by, bz, moved, unreach
end

-- Pre-warms all group emote partner/solo clips into the plugin's RAM LRU cache (zero hitch on join).
vx.group_preloaded = false
function vx.preload_group_clips(extra: string?)
    if not pose.ready then
        return
    end
    local names = {}
    local seen = {}
    local function add(n: string?)
        if type(n) == "string" and n ~= "" and not seen[n] then
            seen[n] = true
            table.insert(names, n)
        end
    end
    if extra then
        add(extra)
    end
    for _, em in ipairs(all_emotes) do
        if type(em.group) == "table" and #em.group > 0 then
            add(em.pose)
            add(em.solo)
            for _, role in ipairs(em.group) do
                add(role.clip)
            end
            if type(em.jl_clips) == "table" then
                for _, pair in pairs(em.jl_clips) do
                    if type(pair) == "table" then
                        add(pair.player)
                        add(pair.partner)
                    end
                end
            end
        end
    end
    if #names > 0 then
        pcall(vise.events.emit, "vi_emotes:pose", { cmd = "preload", clips = table.concat(names, ",") })
    end
end

-- Recomputes the exact pre-calculated 3D reach-aware arm IK timeline curves for every contact window
-- of partner `h` from the cached offline FK probe curves and both peds' settled world coords.
function vx.probe_recompute_ik(ped: string, h: string, p, fr, just_placed: boolean?): (number, number)
    if not p or not p.touch or not fr then
        return 0.0, 0.0
    end
    local cur_px, cur_py, cur_pz = coords(ped)
    local cur_hx, cur_hy, cur_hz = coords(h)
    local lpx = cur_px or fr.px
    local lpy = (cur_py :: number?) or fr.py
    local lpz = (cur_pz :: number?) or fr.pz
    local phx = if just_placed then p.tx else (cur_hx or p.tx)
    local phy = if just_placed then p.ty else ((cur_hy :: number?) or p.ty)
    local phz = if just_placed then p.tz else ((cur_hz :: number?) or p.tz)
    local lfx, lfy, lrx, lry = vx.ped_basis(ped, fr.fx, fr.fy)
    local pfx, pfy, prx, pry = vx.ped_basis(h, p.fx or fr.fx, p.fy or fr.fy)
    local max_redist = 0.0
    local max_unreach = 0.0
    for ti, tc in ipairs(p.touch) do
        local pr = p.probes[ti]
        if pr and pr.pts and #pr.pts > 0 then
            local st = p.ik[ti] or { x = 0.0, y = 0.0, z = 0.0, active = false, curve = {} }
            local curve = {}
            local mid_i = math.max(1, math.ceil(#pr.pts * 0.5))
            local gap_tbl = tc.gap
            local ez_val = tc.ez or 0.0
            local g_scale = if tc.exact_gap then 1.0 else p.k
            if tc.nose and p.nose_gap then
                gap_tbl = p.nose_gap
                ez_val = p.nose_ez
                g_scale = 1.0
            elseif p.jl_dir == "J2L" and tc.gap_j2l then
                gap_tbl = tc.gap_j2l
                if tc.ez_j2l ~= nil then
                    ez_val = tc.ez_j2l
                end
                g_scale = 1.0
            elseif p.jl_dir == "L2J" and tc.gap_l2j then
                gap_tbl = tc.gap_l2j
                if tc.ez_l2j ~= nil then
                    ez_val = tc.ez_l2j
                end
                g_scale = 1.0
            end
            local raw_d = {}
            local sum_dx, sum_dy, sum_dz = 0.0, 0.0, 0.0
            for k, pt in ipairs(pr.pts) do
                local dx, dy, dz = 0.0, 0.0, 0.0
                if tc.height_only then
                    dz = math.clamp((lpz + pt.az) - (phz + pt.bz), -0.60, 0.60)
                else
                    local la_wx = lrx * pt.ax + lfx * pt.ay
                    local la_wy = lry * pt.ax + lfy * pt.ay
                    local pb_wx = prx * pt.bx + pfx * pt.by
                    local pb_wy = pry * pt.bx + pfy * pt.by
                    local ef, er = vx.touch_gap(gap_tbl, pt.t)
                    local gw_x = (lfx * (ef or 0.0) + lrx * (er or 0.0)) * g_scale
                    local gw_y = (lfy * (ef or 0.0) + lry * (er or 0.0)) * g_scale
                    local gw_z = ez_val * g_scale
                    dx = math.clamp((lpx + la_wx) - (phx + pb_wx) - gw_x, -0.45, 0.45)
                    dy = math.clamp((lpy + la_wy) - (phy + pb_wy) - gw_y, -0.45, 0.45)
                    dz = math.clamp((lpz + pt.az) - (phz + pt.bz) - gw_z, -0.60, 0.60)
                end
                raw_d[k] = { dx = dx, dy = dy, dz = dz }
                sum_dx += dx
                sum_dy += dy
                sum_dz += dz
            end
            local avg_dx = sum_dx / #pr.pts
            local avg_dy = sum_dy / #pr.pts
            local avg_dz = sum_dz / #pr.pts
            for k, pt in ipairs(pr.pts) do
                local dx = if tc.avg_delta then avg_dx else raw_d[k].dx
                local dy = if tc.avg_delta then avg_dy else raw_d[k].dy
                local dz = if tc.avg_delta then avg_dz else raw_d[k].dz
                -- Exact shoulder->WRIST vectors in world space (even when probing a fingertip like
                -- Fusion! Hah!! SKEL_*_Finger13) so reach-aware redistribution matches C++ hand_ik() to <1mm.
                local aw_x = lrx * (pt.wax - pt.sax) + lfx * (pt.way - pt.say)
                local aw_y = lry * (pt.wax - pt.sax) + lfy * (pt.way - pt.say)
                local aw_z = pt.waz - pt.saz
                local bw_x = prx * (pt.wbx - pt.sbx) + pfx * (pt.wby - pt.sby)
                local bw_y = pry * (pt.wbx - pt.sbx) + pfy * (pt.wby - pt.sby)
                local bw_z = pt.wbz - pt.sbz
                local lax, lay, laz, pbx, pby, pbz, redist, unreach = 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0
                if tc.one_sided == "a" then
                    local cax, cay, caz = vx.clamp_to_reach(aw_x - dx, aw_y - dy, aw_z - dz, pr.armin or 0.0, pr.armax or 0.0)
                    lax, lay, laz = cax - aw_x, cay - aw_y, caz - aw_z
                    local ex, ey, ez = lax + dx, lay + dy, laz + dz
                    unreach = math.sqrt(ex * ex + ey * ey + ez * ez)
                elseif tc.one_sided == "b" then
                    local cbx, cby, cbz = vx.clamp_to_reach(bw_x + dx, bw_y + dy, bw_z + dz, pr.brmin or 0.0, pr.brmax or 0.0)
                    pbx, pby, pbz = cbx - bw_x, cby - bw_y, cbz - bw_z
                    local ex, ey, ez = pbx - dx, pby - dy, pbz - dz
                    unreach = math.sqrt(ex * ex + ey * ey + ez * ez)
                else
                    lax, lay, laz, pbx, pby, pbz, redist, unreach = vx.split_reach(
                        dx, dy, dz,
                        aw_x, aw_y, aw_z, pr.armin or 0.0, pr.armax or 0.0,
                        bw_x, bw_y, bw_z, pr.brmin or 0.0, pr.brmax or 0.0
                    )
                end
                if redist > max_redist then
                    max_redist = redist
                end
                if unreach > max_unreach then
                    max_unreach = unreach
                end
                table.insert(curve, {
                    t = pt.t,
                    lax = lax, lay = lay, laz = laz,
                    pbx = pbx, pby = pby, pbz = pbz,
                })
                if k == mid_i then
                    st.x = dx
                    st.y = dy
                    st.z = dz
                end
            end
            st.curve = curve
            p.ik[ti] = st
        end
    end
    return max_redist, max_unreach
end

-- Linearly interpolates pre-calculated (la, pb) IK vectors along the contact curve at clip time `ct`.
function vx.eval_probe_ik(st, ct: number): (number, number, number, number, number, number)
    local curve = st and st.curve
    if not curve or #curve == 0 then
        local x, y, z = (st and st.x) or 0.0, (st and st.y) or 0.0, (st and st.z) or 0.0
        return -0.5 * x, -0.5 * y, -0.5 * z, 0.5 * x, 0.5 * y, 0.5 * z
    end
    local n = #curve
    if n == 1 or ct <= curve[1].t then
        local c = curve[1]
        return c.lax, c.lay, c.laz, c.pbx, c.pby, c.pbz
    end
    if ct >= curve[n].t then
        local c = curve[n]
        return c.lax, c.lay, c.laz, c.pbx, c.pby, c.pbz
    end
    for k = 2, n do
        local b = curve[k]
        if ct <= b.t then
            local a = curve[k - 1]
            local u = (ct - a.t) / math.max(b.t - a.t, 1e-4)
            return a.lax + (b.lax - a.lax) * u,
                   a.lay + (b.lay - a.lay) * u,
                   a.laz + (b.laz - a.laz) * u,
                   a.pbx + (b.pbx - a.pbx) * u,
                   a.pby + (b.pby - a.pby) * u,
                   a.pbz + (b.pbz - a.pbz) * u
        end
    end
    local c = curve[n]
    return c.lax, c.lay, c.laz, c.pbx, c.pby, c.pbz
end

-- Boop!: where the partner's nose tip really is, from its own face. The Fortnite gap puts the fingertip at the
-- height of the head bone, which on GTA faces is the mouth / chin (the GTA head bone sits at the top of the neck).
-- With the eye bones (FB_L/R_Eye_000) the nose tip is 3 cm in front of the eyeballs' centre and 4 cm below it;
-- without them, a typical GTA face: 10.5 cm in front of the head bone and 4 cm above it. Turned into the touch's
-- gap (fingertip bone = SKEL_R_Finger13, the last joint, 2 cm short of the tip) in your frame, in real metres.
function vx.nose_target(h: string, p, tc, pfx: number, pfy: number, prx: number, pry: number)
    local nf, nr, nu, src = 0.105, 0.0, 0.04, "default face"
    local hx, hy, hz = vx.bone_at(h, "SKEL_Head")
    local lx, ly, lz = vx.bone_at(h, "FB_L_Eye_000")
    local rx, ry, rz = vx.bone_at(h, "FB_R_Eye_000")
    if hx and lx and rx then
        local dx = (lx + rx) * 0.5 - hx
        local dy = ((ly :: number) + (ry :: number)) * 0.5 - (hy :: number)
        local dz = ((lz :: number) + (rz :: number)) * 0.5 - (hz :: number)
        local f = dx * pfx + dy * pfy + 0.03
        local r = dx * prx + dy * pry
        local u = dz - 0.04
        if f > 0.03 and f < 0.22 and math.abs(r) < 0.05 and u > -0.06 and u < 0.16 then
            nf, nr, nu, src = f, r, u, "eyes"
        else
            src = string.format("eyes odd (%.3f, %.3f, %.3f), default face", f, r, u)
        end
    end
    -- partner faces you: its forward is your backward, its right your left
    local t = tc.t_probe or tc.t0 or 0.0
    p.nose_gap = { { t, -nf - 0.02, -nr } }
    p.nose_ez = nu
    vise.log(TAG .. string.format("group nose %s: tip %.3f fwd / %+.3f right / %+.3f up of the head bone (%s)",
        tostring(p.fix_key), nf, nr, nu, src))
end

-- Runs on frame 1 (~33 ms after start, during blend-in): asks vi-emotes-pose.asi for exact multi-keyframe
-- offline FK timelines + arm reach shells on both real GTA VI skeletons, places the partner ONCE at the
-- exact millimeter, and builds smooth reach-aware open-loop 3D arm IK curves.
function vx.probe_partner(ped: string, h: string, p, fr)
    if p.probe_done or not p.touch or not pose.ready or #ped ~= 16 or #h ~= 16 then
        return
    end
    p.probe_tries += 1
    if p.probe_tries > 45 then
        p.probe_done = true
        return
    end
    local all_ok = true
    for ti, tc in ipairs(p.touch) do
        if not p.probes[ti] then
            local t0 = tc.t0 or (tc.t_probe or 0.0)
            local t1 = tc.t1 or t0
            local span = math.max(0.0, t1 - t0)
            -- a sample every 0.08 s of the contact (a handshake goes up and down: 3 samples cut through it). The
            -- plugin answers at most 8 per request, so long contacts are asked in pieces on the same spacing.
            local n_pts = if span <= 0.05 then 1 else math.clamp(math.ceil(span / 0.08) + 1, 2, 64)
            local t_p = tc.t_probe or ((t0 + t1) * 0.5)
            local pts = {}
            local res = nil
            local ok_all = true
            local j0 = 0
            while j0 < n_pts do
                local j1 = math.min(n_pts - 1, j0 + 7)
                local req = `{p.fix_key}:{ti}:{p.probe_gen}:{j0}`
                vx.probe_results[req] = nil
                local ta = if n_pts > 1 then t0 + span * j0 / (n_pts - 1) else t_p
                local tb = if n_pts > 1 then t0 + span * j1 / (n_pts - 1) else t_p
                local payload = {
                    cmd = "probe_contact",
                    req = req,
                    ped_a = hex_handle(ped),
                    ped_b = hex_handle(h),
                    bone_a = tc.a,
                    bone_b = tc.b,
                    t = string.format("%.3f", ta),
                }
                if j1 > j0 then
                    payload.t0 = string.format("%.3f", ta)
                    payload.t1 = string.format("%.3f", tb)
                    payload.n = tostring(j1 - j0 + 1)
                end
                pcall(vise.events.emit, "vi_emotes:pose", payload)
                local r = vx.probe_results[req]
                vx.probe_results[req] = nil
                if not r or r.ready ~= "1" then
                    ok_all = false
                    break
                end
                res = r
                local part = vx.parse_probe_pts(r.pts)
                if #part == 0 then
                    local ax, ay, az = tonumber(r.ax), tonumber(r.ay), tonumber(r.az)
                    local bx, by, bz = tonumber(r.bx), tonumber(r.by), tonumber(r.bz)
                    if ax and ay and az and bx and by and bz then
                        part = { { t = ta, ax = ax, ay = ay, az = az, bx = bx, by = by, bz = bz,
                                   sax = ax, say = ay, saz = az, sbx = bx, sby = by, sbz = bz,
                                   wax = ax, way = ay, waz = az, wbx = bx, wby = by, wbz = bz } }
                    end
                end
                for _, pt in ipairs(part) do
                    table.insert(pts, pt)
                end
                j0 = j1 + 1
            end
            if ok_all and res and #pts > 0 then
                local armin, armax = vx.parse_reach_pair(res.ra)
                local brmin, brmax = vx.parse_reach_pair(res.rb)
                p.skel_a = tonumber(res.sa) or 0
                p.skel_b = tonumber(res.sb) or 0
                p.probes[ti] = { pts = pts, t_mid = t_p, armin = armin, armax = armax, brmin = brmin, brmax = brmax }
            else
                all_ok = false
            end
        end
    end
    if not all_ok then
        return
    end
    p.probe_done = true
    -- Place partner ONCE using live leader position/basis and the average of all overlapping samples in
    -- the primary contact window (so dual-hand emotes like Feel It & Fusion! Hah!! center both hands).
    local cur_px, cur_py = coords(ped)
    local lpx = cur_px or fr.px
    local lpy = (cur_py :: number?) or fr.py
    local lfx, lfy, lrx, lry = vx.ped_basis(ped, fr.fx, fr.fy)
    local pfx, pfy, prx, pry = vx.ped_basis(h, p.fx or fr.fx, p.fy or fr.fy)
    for _, tc in ipairs(p.touch) do
        if tc.nose and not p.nose_gap then
            vx.nose_target(h, p, tc, pfx, pfy, prx, pry)
        end
    end
    local shift_f, shift_r = 0.0, 0.0
    local primary_t: number? = nil
    local sum_x, sum_y, cnt_p = 0.0, 0.0, 0
    local total_pts = 0
    for ti, tc in ipairs(p.touch) do
        local pr = p.probes[ti]
        if pr and pr.pts then
            total_pts += #pr.pts
            if not tc.height_only and (not tc.one_sided or tc.place) then
                if primary_t == nil then
                    primary_t = pr.t_mid
                end
                if math.abs(pr.t_mid - (primary_t :: number)) <= 0.25 then
                    for _, pt in ipairs(pr.pts) do
                        local la_wx = lrx * pt.ax + lfx * pt.ay
                        local la_wy = lry * pt.ax + lfy * pt.ay
                        local pb_wx = prx * pt.bx + pfx * pt.by
                        local pb_wy = pry * pt.bx + pfy * pt.by
                        local use_nose = tc.nose and p.nose_gap
                        local ef, er = vx.touch_gap(if use_nose then p.nose_gap else tc.gap, pt.t)
                        local gs = if use_nose then 1.0 else p.k
                        local gw_x = (lfx * (ef or 0.0) + lrx * (er or 0.0)) * gs
                        local gw_y = (lfy * (ef or 0.0) + lry * (er or 0.0)) * gs
                        sum_x += lpx + la_wx - pb_wx - gw_x
                        sum_y += lpy + la_wy - pb_wy - gw_y
                        cnt_p += 1
                    end
                end
            end
        end
    end
    local did_place = false
    -- the spot the contacts alone ask for (right, fwd of the leader): logged for calibrating JL_FIXED
    local dyn_r, dyn_f = 0.0, 0.0
    if cnt_p > 0 then
        local ddx, ddy = sum_x / cnt_p - lpx, sum_y / cnt_p - lpy
        dyn_r = ddx * lrx + ddy * lry
        dyn_f = ddx * lfx + ddy * lfy
    end
    -- Verify exact Jason <-> Lucia protagonist pair via entity model hash (outfit-invariant).
    -- When locked to a fixed J+L spot, keep (p.tx, p.ty) untouched (zero frame-1/2 teleport!) and
    -- only compute the exact multi-keyframe hand_ik curve for current ground slope / fixed Δz.
    local jl_dir = vx.jl_dir_from_peds(ped, h, fr.size, p.psize, p.skel_a, p.skel_b)
    p.jl_dir = jl_dir
    local jl_spot = if jl_dir then vx.JL_FIXED[`{p.fix_key}:{jl_dir}`] else nil
    if jl_spot then
        local want_tx = lpx + lrx * jl_spot.x + lfx * jl_spot.y
        local want_ty = lpy + lry * jl_spot.x + lfy * jl_spot.y
        shift_f = (want_tx - p.tx) * lfx + (want_ty - p.ty) * lfy
        shift_r = (want_tx - p.tx) * lrx + (want_ty - p.ty) * lry
        if math.abs(want_tx - p.tx) > 0.002 or math.abs(want_ty - p.ty) > 0.002 then
            p.tx = want_tx
            p.ty = want_ty
            did_place = true
        end
        p.jl_locked = true
    elseif p.jl_locked then
        -- Frame-0 heuristic matched but model/rig verification says not J+L: fall back to dynamic!
        p.jl_locked = false
    end
    if not p.jl_locked and cnt_p > 0 then
        local want_tx = sum_x / cnt_p
        local want_ty = sum_y / cnt_p
        local sdx, sdy = want_tx - p.tx_base, want_ty - p.ty_base
        local sm = math.sqrt(sdx * sdx + sdy * sdy)
        if sm > 0.65 then
            want_tx = p.tx_base + sdx / sm * 0.65
            want_ty = p.ty_base + sdy / sm * 0.65
        end
        -- the role's min_dist: never closer to you than that (the arms reach the rest, hand IK)
        local md = p.min_dist or 0.0
        if md > 0 then
            local mx, my = want_tx - lpx, want_ty - lpy
            local ml = math.sqrt(mx * mx + my * my)
            if ml < md and ml > 1e-3 then
                want_tx = lpx + mx / ml * md
                want_ty = lpy + my / ml * md
            end
        end
        shift_f = (want_tx - p.tx) * lfx + (want_ty - p.ty) * lfy
        shift_r = (want_tx - p.tx) * lrx + (want_ty - p.ty) * lry
        if math.abs(want_tx - p.tx) > 0.002 or math.abs(want_ty - p.ty) > 0.002 then
            p.tx = want_tx
            p.ty = want_ty
            did_place = true
        end
    end
    -- Reach-closure refinement (Pythagoras fix for dynamic NPC pairs):
    -- if a height delta leaves ANY contact unreachable inside both arms' spherical shells, pull the
    -- partner smoothly inward up to 0.18m until residual reaches 0.0mm.
    local max_redist, max_unreach = vx.probe_recompute_ik(ped, h, p, fr, did_place)
    if cnt_p > 0 and max_unreach > 0.002 then
        local closed = 0.0
        for _ = 1, 12 do
            if max_unreach <= 0.002 or closed >= 0.18 then
                break
            end
            local rx_v, ry_v = lpx - p.tx, lpy - p.ty
            local rl = math.sqrt(rx_v * rx_v + ry_v * ry_v)
            local floor_d = math.max(0.20, p.min_dist or 0.0)
            if rl <= floor_d + 1e-3 then
                break
            end
            local step_in = math.min(0.02, max_unreach * 0.65, 0.18 - closed, rl - floor_d)
            p.tx += rx_v / rl * step_in
            p.ty += ry_v / rl * step_in
            closed += step_in
            did_place = true
            max_redist, max_unreach = vx.probe_recompute_ik(ped, h, p, fr, true)
        end
    end
    if did_place then
        vx.partner_place(h, p)
    end
    local dz_parts = {}
    for ti = 1, math.min(#p.touch, 4) do
        local st = p.ik[ti]
        table.insert(dz_parts, string.format("%+.2f", if st then st.z else 0.0))
    end
    local pair_tag = if jl_dir then `FIXED-{jl_dir}({p.skel_a}/{p.skel_b})` else `{p.skel_a or 0}/{p.skel_b or 0}`
    vise.log(TAG .. string.format(
        "group probe %s [%s]: pre-placed (fwd %+.2fm, right %+.2fm), %d pts, dz %sm (redist %.2fm, err %.1fmm, tries=%d)%s",
        p.fix_key, pair_tag, shift_f, shift_r, total_pts,
        table.concat(dz_parts, "/"), max_redist, max_unreach * 1000.0, p.probe_tries,
        if cnt_p > 0 then string.format(", dyn spot (%.3f, %.3f)", dyn_r, dyn_f) else ""))
end

function vx.touch_tick(ped: string, _step: number)
    local emote = vx.partner_emote
    local fr = vx.group_fr
    if not emote or current ~= emote or not fr or #vx.partner_list == 0 then
        return
    end
    -- the clip time the plugin is at (looping emotes repeat from the end of the intro)
    local ct = current_t
    if emote.loop and emote.loop_s > 0 and ct > emote.intro_s then
        ct = emote.intro_s + (ct - emote.intro_s) % emote.loop_s
    end
    local lfx, lfy, lrx, lry = vx.ped_basis(ped, fr.fx, fr.fy)
    local leader_cmd: { [string]: { dr: number, df: number, dz: number, w: number } } = {}
    local leader_clr: { [string]: boolean } = {}
    for _, h in ipairs(vx.partner_list) do
        local p = vx.partners[h]
        if p and p.touch then
            if not p.probe_done then
                vx.probe_partner(ped, h, p, fr)
            end
            local pfx, pfy, prx, pry = vx.ped_basis(h, p.fx or fr.fx, p.fy or fr.fy)
            local part_cmd: { [string]: { dr: number, df: number, dz: number, w: number } } = {}
            local part_clr: { [string]: boolean } = {}
            for ti, tc in ipairs(p.touch) do
                local lead = tc.lead or 0.35
                local tail = tc.tail or 0.35
                local sa = vx.bone_side(tc.a)
                local sb = vx.bone_side(tc.b)
                local st = p.ik[ti]
                if not st then
                    st = { x = 0.0, y = 0.0, z = if tc.one_sided then 0.0 else (p.dh_z or 0.0), active = false }
                    p.ik[ti] = st
                end
                if ct >= tc.t0 - lead and ct <= tc.t1 + tail then
                    local w = 1.0
                    if ct < tc.t0 and lead > 1e-3 then
                        local u = math.clamp((ct - (tc.t0 - lead)) / lead, 0.0, 1.0)
                        w = u * u * (3.0 - 2.0 * u)
                    elseif ct > tc.t1 and tail > 1e-3 then
                        local u = math.clamp(1.0 - (ct - tc.t1) / tail, 0.0, 1.0)
                        w = u * u * (3.0 - 2.0 * u)
                    end
                    -- Smooth deterministic open-loop timeline interpolation with reach-aware split.
                    -- Arbitrate by highest weight per (ped, side) so overlapping/loop-wrapping windows
                    -- never overwrite an active w=1 target with an exiting w=0 command.
                    local lx, ly, lz, px_d, py_d, pz_d = vx.eval_probe_ik(st, ct)
                    local mag = math.abs(lx) + math.abs(ly) + math.abs(lz) + math.abs(px_d) + math.abs(py_d) + math.abs(pz_d)
                    if w > 1e-4 and mag > 0.004 then
                        if sa then
                            local prev = leader_cmd[sa]
                            if not prev or w > prev.w then
                                leader_cmd[sa] = { dr = lx * lrx + ly * lry, df = lx * lfx + ly * lfy, dz = lz, w = w }
                            end
                        end
                        if sb then
                            local prev = part_cmd[sb]
                            if not prev or w > prev.w then
                                part_cmd[sb] = { dr = px_d * prx + py_d * pry, df = px_d * pfx + py_d * pfy, dz = pz_d, w = w }
                            end
                        end
                        st.active = true
                    end
                elseif st.active then
                    if sa then
                        leader_clr[sa] = true
                    end
                    if sb then
                        part_clr[sb] = true
                    end
                    st.active = false
                end
            end
            for side, cmd in pairs(part_cmd) do
                vx.hand_ik_send(h, side, cmd.dr, cmd.df, cmd.dz, cmd.w)
            end
            for side in pairs(part_clr) do
                if not part_cmd[side] then
                    vx.hand_ik_send(h, side, 0.0, 0.0, 0.0, 0.0)
                end
            end
        end
    end
    for side, cmd in pairs(leader_cmd) do
        vx.hand_ik_send(ped, side, cmd.dr, cmd.df, cmd.dz, cmd.w)
    end
    for side in pairs(leader_clr) do
        if not leader_cmd[side] then
            vx.hand_ik_send(ped, side, 0.0, 0.0, 0.0, 0.0)
        end
    end
end

-- adds a correction (metres in your frame) to the role's learned fix, within TOUCH_MAX of the catalog spot;
-- returns the part that was accepted
function vx.touch_store(p, df: number, dr: number): (number, number)
    local fix = vx.touch_fix[p.fix_key] or { f = 0, r = 0 }
    local nf, nr = fix.f + df / p.k, fix.r + dr / p.k
    local m = math.sqrt(nf * nf + nr * nr)
    if m > vx.TOUCH_MAX then
        nf, nr = nf / m * vx.TOUCH_MAX, nr / m * vx.TOUCH_MAX
    end
    local af, ar = (nf - fix.f) * p.k, (nr - fix.r) * p.k
    fix.f, fix.r = nf, nr
    vx.touch_fix[p.fix_key] = fix
    return af, ar
end

function vx.touch_move(h: string, p, df: number, dr: number): (number, number)
    local fr = vx.group_fr
    local af, ar = vx.touch_store(p, df, dr)
    if af == 0 and ar == 0 then
        return 0, 0
    end
    p.tx += fr.fx * af + fr.rx * ar
    p.ty += fr.fy * af + fr.ry * ar
    vx.partner_place(h, p)
    return af, ar
end

-- one-shot group emotes (hug, high five...): the player holds the waiting pose until someone is close,
-- then the emote starts again with that person (like Fortnite's group emote request)
vx.group_waiting = nil
function vx.group_wait_tick(ped: string)
    local emote = vx.group_waiting
    if not emote or current ~= emote then
        vx.group_waiting = nil
        return
    end
    if sync_clock < (vx.group_wait_at or 0) then
        return
    end
    vx.group_wait_at = sync_clock + 0.3
    local px, py, pz = coords(ped)
    if px and #vx.group_candidates(ped, px, py :: number, pz :: number) > 0 then
        vx.group_waiting = nil
        enqueue({ kind = "play", emote = emote })
    end
end

-- every 0.15 s while partners dance: hurt / gone / dragged away partners are let go, the rest held
function vx.group_watch(ped: string?)
    if #vx.partner_list == 0 then
        return
    end
    local px, py, pz = nil, nil, nil
    if ped then
        px, py, pz = coords(ped)
    end
    for _, h in ipairs(table.clone(vx.partner_list)) do
        local p = vx.partners[h]
        if p then
            local keep = exists(h) and not guest_hurt_or_dead(h, p)
                and not in_vehicle(h) and not flag("PED::IS_PED_SWIMMING", h)
            if keep and px then
                local gx, gy, gz = coords(h)
                if not gx then
                    keep = false
                else
                    local dx, dy, dz = gx - px, (gy :: number) - (py :: number), (gz :: number) - (pz :: number)
                    -- queue roles (trail) stand their place in the line behind you
                    local lim = 6.0
                    local em = vx.partner_emote
                    local role = if em then em.group[p.role] else nil
                    if role and role.trail then
                        lim = math.max(6.0, -(tonumber(role.y) or 0) * p.k + 4.0)
                    end
                    keep = dx * dx + dy * dy + dz * dz <= lim * lim
                end
            end
            if not keep then
                vx.group_drop(h)
            elseif vx.group_moving then
                -- walking with you: group_move_tick carries it, only the pose lock is kept here
                if guest_broke_state(h, { posed = true } :: any) then
                    enforce_guest_lock(h, { posed = true, frozen = true } :: any)
                else
                    set_ik_enabled(h, false)
                end
            else
                if not p.frozen and sync_clock >= p.freeze_at
                    and (not flag("ENTITY::IS_ENTITY_IN_AIR", h) or sync_clock >= p.freeze_at + 1.2)
                then
                    local sx, sy, settled_z = coords(h)
                    if settled_z and math.abs((settled_z :: number) - p.tz) <= 0.55 then
                        p.tz = settled_z :: number
                        -- the height physics settled it at above the ground: what a moving group emote keeps
                        local g0 = vx.ground_z(sx :: number, sy :: number, settled_z :: number)
                        if g0 and (settled_z :: number) - g0 > 0.6 and (settled_z :: number) - g0 < 1.4 then
                            p.rh = (settled_z :: number) - g0
                        end
                    end
                    level_upright(h)
                    call("ENTITY::SET_ENTITY_HEADING", "h,f32->", h, p.heading)
                    call("ENTITY::SET_ENTITY_VELOCITY", "h,v3->", h, 0.0, 0.0, 0.0)
                    call("ENTITY::FREEZE_ENTITY_POSITION", "h,b->", h, true)
                    p.frozen = true
                    if ped and p.probe_done then
                        vx.probe_recompute_ik(ped, h, p, vx.group_fr)
                    end
                end
                -- something moved or turned it (AI, scenario exit, physics): back on its spot
                local ed, eh = vx.partner_error(h, p)
                if ed > 0.25 or math.abs(eh) > 8 then
                    p.fixes += 1
                    if p.fixes <= 5 or p.fixes % 50 == 0 then
                        vise.log(TAG .. string.format("group partner %d off its spot by %.2f m / %.0f deg (fix #%d)", p.role, ed, eh, p.fixes))
                    end
                    vx.partner_place(h, p)
                end
                if guest_broke_state(h, { posed = true } :: any) then
                    enforce_guest_lock(h, { posed = true, frozen = p.frozen } :: any)
                else
                    set_ik_enabled(h, false)
                end
            end
        end
    end
end

vx.WALK_BLEND = "0.6" -- s: the walk <-> stand switch of moving emotes (you and the partners)
-- Moving group emotes (Toony Stride and its 50-person queue): lib/vi_emotes_queue.luau
require("vi_emotes_queue")(vx, {
    call = call, coords = coords, heading = heading, flag = flag, pose_play = pose_play, TAG = TAG,
    current = function()
        return current
    end,
    walking = function()
        return walking
    end,
    clock = function()
        return sync_clock
    end,
})

-- Fast, non-yielding round-robin guest maintenance (stays well under VISE's 120k step budget
-- without ever blocking music, player input, or recruitment):
-- * Always checks the closest nearby guests (<= 45m) + a rolling slice of 45 guests per tick.
-- * Immediately unfreezes & releases any guest hit by a vehicle, hurt, ragdolled, or killed.
-- * Keeps the base graph active, retries visible fallback poses, and blocks AI overrides.
local watch_cursor = 1

local function maintain_one_guest(h: string, g: GuestState, px: number?, py: number?, pz: number?, r2: number, drop_r2: number): boolean
    local keep, hurt = can_keep_guest(h, g)
    local d2 = g.d2 or 0
    if keep and px then
        local gx, gy, gz = coords(h)
        if gx then
            local dx, dy, dz = gx - px, (gy :: number) - (py :: number), (gz :: number) - (pz :: number)
            d2 = dx * dx + dy * dy + dz * dz
            g.d2 = d2
            g.at = { gx, gy :: number, gz :: number }
            if current ~= nil and d2 > drop_r2 then
                keep = false
            end
        else
            keep = false
        end
    end
    if not keep then
        release_guest(h)
        guests[h] = nil
        if hurt then
            injured_until[h] = sync_clock + 12.0
        end
        return false
    end
    if g.frozen then
        call("ENTITY::FREEZE_ENTITY_POSITION", "h,b->", h, false)
        g.frozen = false
    end
    if sync_emote and g.clip ~= (sync_emote.pose or sync_emote.id) then
        if not pose_usable(sync_emote) then pose_stop(h) end
        clear_tasks(h, true)
        g.clip = sync_emote.pose or sync_emote.id
        local ok, posed = start_on_guest(h, sync_emote)
        if not ok then
            release_guest(h)
            guests[h] = nil
            return false
        end
        g.posed = posed
        lock_guest_state(h, true, posed)
    end
    if d2 <= 65 * 65 then
        if guest_broke_state(h, g) then
            enforce_guest_lock(h, g)
        elseif g.posed then
            set_ik_enabled(h, false)
        end
    end
    if not g.posed and g.retry_pose and sync_clock >= (g.retry_at or 0) and d2 <= r2
        and (d2 <= 65 * 65 or flag("ENTITY::IS_ENTITY_ON_SCREEN", h)) and pose_usable(sync_emote) then
        g.retry_at = sync_clock + RESCAN_INTERVAL
        clear_tasks(h, true)
        level_upright(h)
        g.clip = sync_emote.pose or sync_emote.id
        local ok, posed = start_on_guest(h, sync_emote)
        if ok then
            g.posed = posed
            lock_guest_state(h, true, posed)
            if posed then
                g.retry_pose = false
            end
        end
    end
    return true
end

-- Every-tick fast vehicle/ragdoll check for nearby Party Mode guests so hitting them with
-- any vehicle (car, bike, truck, boat, AI traffic) never feels like a wall or delays ragdoll.
function vx.fast_guest_impact_check(ped: string?)
    if not sync_emote or #guest_list == 0 then
        return
    end
    local px, py, pz = nil, nil, nil
    local veh: string? = nil
    local veh_spd = 0.0
    local vvx, vvy = 0.0, 0.0
    if ped then
        if in_vehicle(ped) then
            local okv, vh = call("PED::GET_VEHICLE_PED_IS_USING", "h,b->h", ped, false)
            if okv and type(vh) == "string" and vise.native.handle_valid(vh) and exists(vh) then
                veh = vh
                px, py, pz = coords(vh)
                local oks, sp = call("ENTITY::GET_ENTITY_SPEED", "h->f32", vh)
                if oks and type(sp) == "number" and sp == sp then
                    veh_spd = sp
                end
                local okvel, vx0, vy0 = call("ENTITY::GET_ENTITY_VELOCITY", "h,i32->v3", vh, -1)
                if okvel and type(vx0) == "number" and type(vy0) == "number" then
                    vvx, vvy = vx0, vy0
                end
            end
        end
        if not px then
            px, py, pz = coords(ped)
        end
    end
    local veh_moving = veh ~= nil and veh_spd > 1.5
    local pre_r = if veh_moving then math.clamp(3.6 + veh_spd * 0.18, 3.8, 8.5) else 0.0
    local pre_r2 = pre_r * pre_r
    local side_r2 = 3.4 * 3.4
    local bump_r2 = 3.2 * 3.2
    local scan_r2 = if veh ~= nil then 42 * 42 else 18 * 18
    local checked = 0
    local dropped = false

    for _, h in ipairs(guest_list) do
        local g = guests[h]
        if g and (g.d2 or 0) <= scan_r2 then
            checked += 1
            local drop = false
            local hurt = false
            if not exists(h) then
                drop = true
            else
                local d2 = g.d2 or 999999
                local dx, dy = 0.0, 0.0
                if px then
                    local gx, gy, gz = coords(h)
                    if gx then
                        dx, dy = gx - px, (gy :: number) - (py :: number)
                        local dz = (gz :: number) - (pz :: number)
                        d2 = dx * dx + dy * dy + dz * dz
                        g.d2 = d2
                    else
                        drop = true
                    end
                end
                if not drop and veh ~= nil and d2 <= pre_r2 + 16 then
                    if veh_moving and d2 <= side_r2 then
                        drop = true
                    elseif veh_moving and d2 <= pre_r2 then
                        local dist = math.sqrt(d2)
                        if dist < 0.01 or (dx * vvx + dy * vvy) > 0.25 * dist * veh_spd then
                            drop = true
                        end
                    elseif veh_spd > 0.4 and d2 <= bump_r2 then
                        drop = true
                    end
                end
                if not drop and guest_hurt_or_dead(h, g) then
                    drop = true
                    hurt = true
                end
            end
            if drop then
                release_guest(h)
                guests[h] = nil
                injured_until[h] = sync_clock + (if hurt then 12.0 else 3.5)
                dropped = true
            end
            if checked >= 28 then
                break
            end
        end
    end
    if dropped then
        local kept = {}
        for _, h in ipairs(guest_list) do
            if guests[h] then
                table.insert(kept, h)
            end
        end
        guest_list = kept
        ui.sync_count = #guest_list
    end
end

local function watch_guests(ped: string?)
    local n = #guest_list
    if n == 0 or not sync_emote then
        return
    end
    local px, py, pz = nil, nil, nil
    if ped then
        px, py, pz = coords(ped)
    end
    local r2 = settings.sync_radius * settings.sync_radius
    local drop_r = settings.sync_radius + 25
    local drop_r2 = drop_r * drop_r
    local near_r2 = 45 * 45

    local checked: { [string]: boolean } = {}
    local dropped = false
    local done = 0
    -- each guest costs ~15-25 native calls: yield regularly so a big crowd never runs this tick
    -- handler past VISE's 120k-safepoint budget (an overrun stops the handler for good: no more
    -- NPC upkeep, and Y / wheel jobs are never processed again until the script reloads)
    local function pace()
        done += 1
        if done % 6 == 0 then
            yield_tick()
        end
    end

    -- 1) Always check nearby visible guests (within 45m, up to 16 closest)
    local near_done = 0
    for _, h in ipairs(guest_list) do
        local g = guests[h]
        if g and (g.d2 or 0) <= near_r2 then
            checked[h] = true
            if not maintain_one_guest(h, g, px, py, pz, r2, drop_r2) then
                dropped = true
            end
            pace()
            near_done += 1
            if near_done >= 16 then
                break
            end
        end
    end

    -- 2) Rolling slice of 18 guests across the full crowd so all 500 guests stay fresh without lag
    local batch = math.min(n, 18)
    for _ = 1, batch do
        if watch_cursor > n then
            watch_cursor = 1
        end
        local h = guest_list[watch_cursor]
        watch_cursor += 1
        if h and not checked[h] then
            local g = guests[h]
            if g then
                checked[h] = true
                if not maintain_one_guest(h, g, px, py, pz, r2, drop_r2) then
                    dropped = true
                end
                pace()
            else
                dropped = true
            end
        end
    end

    if dropped then
        local kept = {}
        for _, h in ipairs(guest_list) do
            if guests[h] then
                table.insert(kept, h)
            end
        end
        guest_list = kept
        ui.sync_count = #guest_list
    end
end

-- Fast, non-yielding area rescan & recruitment:
-- Recruits the closest 60 new NPCs immediately on frame 0; if more remain, schedules a quick
-- follow-up pass (0.08s) so huge crowds (400+) fill in under half a second with zero stalls.
local function recruit(ped: string)
    if not sync_emote then
        return
    end
    local px, py, pz = coords(ped)
    if not px then
        return
    end
    for ih, until_t in pairs(injured_until) do
        if sync_clock >= until_t then
            injured_until[ih] = nil
        end
    end
    local r2 = settings.sync_radius * settings.sync_radius

    -- Clean out any nil entries from guest_list
    local kept = {}
    for _, h in ipairs(guest_list) do
        if guests[h] then
            table.insert(kept, h)
        end
    end
    guest_list = kept

    -- Pass 1 (cheap, 1 native per ped): everyone in range, skipping already-recruited guests.
    -- The 10+ eligibility natives run only in pass 2, lazily, for the closest candidates we actually
    -- take. Both passes yield regularly: a 500 m / 500-ped crowd used to run this non-yielding scan
    -- past VISE's 120k-safepoint budget, which stops the whole worker tick handler for good (NPCs
    -- left frozen half-recruited, upkeep gone, and Y / wheel jobs never processed again).
    local emote = sync_emote
    if not emote.loop and emote.kind == "rdr" then
        -- a one-shot emote about to end: nobody new joins only to freeze on its last frame
        local len = if emote.intro_s > 0 then emote.intro_s else emote.loop_s
        if sync_clock - (vx.sync_started or sync_clock) > len - 1.0 then
            return
        end
    end
    vx.scan_clock = sync_clock
    local scanned = all_world_peds(ped, px, py :: number, pz :: number)
    local candidates: { { h: string, d2: number, at: { number } } } = {}
    for i, h in ipairs(scanned) do
        if h ~= ped
            and not guests[h]
            and not vx.partners[h]
            and not (injured_until[h] and sync_clock < injured_until[h])
        then
            local x, y, z = coords(h)
            if x then
                local dx, dy, dz = x - px, (y :: number) - py, (z :: number) - (pz :: number)
                local d2 = dx * dx + dy * dy + dz * dz
                if d2 <= r2 then
                    table.insert(candidates, { h = h, d2 = d2, at = { x, y :: number, z :: number } })
                end
            end
        end
        if i % 60 == 0 then
            yield_tick()
        end
    end
    if sync_emote ~= emote then
        return
    end
    table.sort(candidates, function(a, b)
        return a.d2 < b.d2
    end)

    local recruited_now = 0
    local checks = 0
    local MAX_PER_PASS = 48 -- was 18: ~2.5x faster to fill a big party (same work per frame, fewer rescans)
    local veh_skip_r2 = 0.0
    if in_vehicle(ped) then
        local okv, vh = call("PED::GET_VEHICLE_PED_IS_USING", "h,b->h", ped, false)
        if okv and type(vh) == "string" and vise.native.handle_valid(vh) and exists(vh) then
            local oks, sp = call("ENTITY::GET_ENTITY_SPEED", "h->f32", vh)
            if oks and type(sp) == "number" and sp > 1.5 then
                local r = math.clamp(5.0 + sp * 0.25, 5.5, 11.0)
                veh_skip_r2 = r * r
            end
        end
    end
    for _, cand in ipairs(candidates) do
        if sync_emote ~= emote then
            return
        end
        if veh_skip_r2 > 0 and cand.d2 <= veh_skip_r2 then
            continue
        end
        checks += 1
        if checks % 12 == 0 then
            yield_tick()
            if sync_emote ~= emote then
                return
            end
        end
        if guests[cand.h]
            or flag("PED::IS_PED_A_PLAYER", cand.h)
            or not flag("PED::IS_PED_HUMAN", cand.h)
            or not can_recruit_guest(cand.h)
        then
            continue
        end
        if recruited_now >= MAX_PER_PASS then
            -- More NPCs still waiting in the area: grab the next batch almost immediately
            recruit_t = math.max(recruit_t, RESCAN_INTERVAL - 0.08)
            break
        end
        if #guest_list >= settings.sync_max then
            -- If full, evict the farthest guest when a noticeably closer NPC is right next to us
            local far_idx: number? = nil
            local far_d2 = cand.d2 + 100
            for gidx, gh in ipairs(guest_list) do
                local gg = guests[gh]
                local gd2 = if gg then (gg.d2 or 0) else 0
                if gd2 > far_d2 then
                    far_d2 = gd2
                    far_idx = gidx
                end
            end
            if not far_idx then
                break
            end
            local evicted = table.remove(guest_list, far_idx :: number) :: string
            release_guest(evicted)
            guests[evicted] = nil
        end
        local h = cand.h
        local was_attached_obj = flag("ENTITY::IS_ENTITY_ATTACHED_TO_ANY_OBJECT", h)
        local in_scen = is_in_scenario(h)
        lock_guest_state(h, true, pose_usable(sync_emote))
        call("ENTITY::CLEAR_ENTITY_LAST_DAMAGE_ENTITY", "h->", h)
        if was_attached_obj then
            call("ENTITY::DETACH_ENTITY", "h,b,b->", h, true, true)
        end
        if in_scen then
            call("PED::SET_PED_SHOULD_PLAY_IMMEDIATE_SCENARIO_EXIT", "h->", h)
        end
        call("TASK::CLEAR_PED_SECONDARY_TASK", "h->", h)
        clear_tasks(h, true)
        level_upright(h)
        call("ENTITY::SET_ENTITY_VELOCITY", "h,v3->", h, 0.0, 0.0, 0.0)
        local ok, posed = start_on_guest(h, sync_emote)
        if ok then
            -- Never FREEZE_ENTITY_POSITION on Party Mode guests: frozen peds become immovable
            -- brick walls to vehicles and break ragdoll physics. TASK_STAND_STILL + keep_task
            -- keeps them planted while preserving live dynamic ragdoll on vehicle impact.
            guests[h] = {
                posed = posed,
                clip = sync_emote.pose or sync_emote.id,
                retry_pose = false,
                retry_at = 0,
                frozen = false,
                freeze_at = 0,
                hp = health(h),
                d2 = cand.d2,
                at = cand.at,
            }
            table.insert(guest_list, h)
            recruited_now += 1
            if recruited_now % 4 == 0 then
                yield_tick()
            end
        else
            lock_guest_state(h, false, true)
        end
    end
    ui.sync_count = #guest_list
    if recruited_now > 0 then
        vx.mark_heavy(`recruit +{recruited_now}`)
    end
    if ui.sync_count ~= last_sync_logged then
        last_sync_logged = ui.sync_count
        vise.log(TAG .. `sync: {ui.sync_count} dancing ({#scanned} world peds scanned)`)
    end
end

-- every guest switches to the new emote (closest first, batched every 10 guests so switching 130+ NPCs stays <2ms/tick)
local function switch_guests(emote)
    sync_emote = emote
    vx.mark_heavy(`switch {#guest_list}`)
    local snap = table.clone(guest_list)
    table.sort(snap, function(a, b)
        local ga, gb = guests[a], guests[b]
        return (if ga then (ga.d2 or 0) else 0) < (if gb then (gb.d2 or 0) else 0)
    end)
    local want_pose = pose_usable(emote)
    for idx, h in ipairs(snap) do
        if sync_emote ~= emote then
            break
        end
        if guests[h] and exists(h) then
            local g = guests[h]
            local was_frozen = if g then g.frozen == true else false
            local hp = if g then g.hp else health(h)
            local d2 = if g then g.d2 else 0
            local at = if g then g.at else nil
            local freeze_at = if g then (g.freeze_at or 0) else 0
            if g and g.posed and want_pose then
                -- Already posed & locked: swap pose clip directly without redundant task/lock native storms
                prop_start(h, emote, false)
                pose_play(h, emote.pose, { sync = "1" })
                guests[h] = {
                    posed = true,
                    clip = emote.pose or emote.id,
                    retry_pose = false,
                    retry_at = 0,
                    frozen = was_frozen,
                    freeze_at = freeze_at,
                    hp = hp,
                    d2 = d2,
                    at = at,
                }
            else
                if g and g.posed and not want_pose then
                    pose_stop(h)
                end
                clear_tasks(h, true)
                local ok, posed = start_on_guest(h, emote)
                if not ok then
                    release_guest(h)
                    guests[h] = nil
                    return false
                end
                lock_guest_state(h, true, posed)
                guests[h] = {
                    posed = posed,
                    clip = emote.pose or emote.id,
                    retry_pose = false,
                    retry_at = 0,
                    frozen = was_frozen,
                    freeze_at = freeze_at,
                    hp = hp,
                    d2 = d2,
                    at = at,
                }
            end
        end
        if idx % 10 == 0 then
            yield_tick()
        end
    end
end

-- ---------------------------------------------------------------------------
-- Jobs (worker tick: may wait)
-- ---------------------------------------------------------------------------

local start_health = nil :: number?
vx.current_ped = nil

local function stop_player(ped: string?)
    vx.group_release()
    vx.group_waiting = nil
    local target = vx.current_ped or ped
    vx.current_ped = nil
    if target then
        prop_stop(target)
        vx.hand_ik_clear(target)
    end
    if ped and ped ~= target then
        prop_stop(ped)
        vx.hand_ik_clear(ped)
    end
    if target and current then
        if current_posed then
            pose_stop(target)
            if exists(target) then
                set_ik_enabled(target, true)
                set_player_anim_lock(target, false)
                if walking or walk_mbr ~= nil then
                    clear_walk(target)
                end
            end
        elseif exists(target) then
            clear_tasks(target, false)
        end
    end
    current = nil
    current_posed = false
    walking = false
    ui.walking = false
    ui.playing = nil
end

-- Rotation lock: while a posed emote plays the player has no task of its own, so GTA VI's on-foot
-- player control keeps turning the character toward the camera when you look around. Stop it at the
-- source: a scripted stand-still task replaces that control task for as long as the emote plays
-- (movement keys are read by this script, so stopping / walking still works). It is dropped while a
-- walking emote walks, when the setting is OFF, and with "Movement cancels emote" OFF while you move.
-- A heading hold stays behind it as a safety net (it does nothing while the task holds).
vx.heading_lock = nil
vx.heading_ped = nil
vx.rot_task_ped = nil

function vx.release_rotation(clear: boolean)
    local h = vx.rot_task_ped
    vx.rot_task_ped = nil
    vx.heading_lock = nil
    if h and clear and exists(h) then
        clear_tasks(h, false)
    end
end

function vx.hold_rotation(ped: string, moving: boolean)
    local moving_free = not settings.cancel_on_move and moving
    if (not settings.lock_rotation and vx.partner_emote == nil and vx.group_waiting == nil) or walking or moving_free then
        if vx.rot_task_ped then
            vx.release_rotation(true)
        end
        vx.heading_lock = nil
        return
    end
    if vx.rot_task_ped ~= ped then
        call("TASK::TASK_STAND_STILL", "h,i32->", ped, -1)
        vx.rot_task_ped = ped
        vx.heading_lock = heading(ped)
        vx.heading_ped = ped
        return
    end
    if vx.heading_lock == nil or vx.heading_ped ~= ped then
        vx.heading_lock = heading(ped)
        vx.heading_ped = ped
        return
    end
    -- radians (GTA VI): put it back when it drifts more than ~1 degree
    local d = (heading(ped) - (vx.heading_lock :: number) + 3 * math.pi) % (2 * math.pi) - math.pi
    if math.abs(d) > 0.0175 then
        call("ENTITY::SET_ENTITY_HEADING", "h,f32->", ped, vx.heading_lock)
    end
end

local function do_play(emote, from_sync: boolean?)
    local ped = player_ped()
    if not ped then
        return
    end
    pcall(vise.events.emit,"vi_emotes:control",{cmd="emote_start",source="vi_emotes"})
    if not can_emote(ped) then
        toast("Cannot emote right now")
        return
    end
    if vx.current_ped and vx.current_ped ~= ped then
        stop_player(vx.current_ped)
    end
    if current and current_posed and (walking or walk_mbr ~= nil) then
        clear_walk(ped)
    end
    if current and not current_posed then
        clear_tasks(ped, true)
    end
    walking = false
    ui.walking = false

    local posed = pose_usable(emote)
    if emote.pose and not posed and not emote.hash then
        toast("Source animation is still loading: " .. emote.label)
        return
    end
    local wait_solo = false
    if posed and emote.group and emote.solo then
        local wx, wy, wz = coords(ped)
        wait_solo = wx ~= nil and #vx.group_candidates(ped, wx, wy :: number, wz :: number) == 0
    end
    if posed then
        if not current then
            clear_tasks(ped, true)
        end
        set_player_anim_lock(ped, true)
        set_ik_enabled(ped, false)
        local played_clip = if wait_solo then emote.solo else vx.pick_group_player_clip(ped, emote)
        if wait_solo then
            vx.group_player_clip = nil
            vx.group_jl_dir = nil
        end
        pose_play(ped, played_clip)
        if emote.walk then
            prime_walk(ped, emote.walk_speed)
        end
        vise.log(TAG .. "pose: " .. tostring(played_clip))
    else
        if current and current_posed then
            pose_stop(ped)
            set_ik_enabled(ped, true)
            set_player_anim_lock(ped, false)
        end
        if not emote.hash or not start_scenario(ped, emote.hash) then
            current = nil
            ui.playing = nil
            music_stop()
            toast("Emote unavailable: " .. emote.label)
            return
        end
    end
    if emote.group and (sync_on or #guest_list > 0) then
        end_sync(false)
        if settings.party_group_toast then
            toast("Party Mode off (group emote)")
        end
    end
    if posed and emote.group and not wait_solo then
        vx.group_start(ped, emote)
    elseif #vx.partner_list > 0 or vx.partner_emote then
        vx.group_release()
    end
    vx.group_waiting = if wait_solo then emote else nil
    if wait_solo and settings.group_wait_toast then
        toast(`{emote.label}: waiting for someone within {vx.GROUP_RADIUS} m`)
    end
    current = emote
    vx.play_at = vx.uptime or 0 -- for the hitch log
    current_posed = posed
    current_t = 0
    vx.current_ped = ped
    if posed then
        prop_start(ped, emote, true)
    else
        prop_stop(ped)
    end
    start_health = health(ped)
    last_emote = emote
    ui.playing = emote.label
    ui_sound("play")
    local x, y, z = coords(ped)
    if wait_solo then
        music_stop()
    elseif x then
        music_start(emote, x, y :: number, z :: number)
    end

    if not wait_solo and not emote.group and (sync_on or #guest_list > 0 or (settings.party_auto and emote.party)) then
        if sync_emote ~= emote or (not from_sync and #guest_list > 0) then
            switch_guests(emote)
        end
        sync_emote = emote
        vx.sync_started = sync_clock -- guests (and late joiners, sync="1") follow this start
        if not from_sync then
            recruit(ped)
            recruit_t = math.max(recruit_t, RESCAN_INTERVAL - 0.15)
        end
    end
end

local function do_stop(everyone: boolean)
    local ped = player_ped()
    stop_player(ped)
    if everyone or (not sync_on and #guest_list == 0) then
        music_stop()
        end_sync(true)
    end
    -- otherwise synced NPCs keep dancing until manually unlocked (Y or Reset), and the music with them
end

local function do_reset()
    local ped = player_ped()
    if vx.set_weapon_wheel_lock then
        vx.set_weapon_wheel_lock(false)
    end
    vx.group_release()
    vx.group_waiting = nil
    vx.idle_cfg_restore()
    vx.release_rotation(false)
    vx.hand_ik_clear(ped)
    prop_stop_all()
    pose_stop(nil)
    music_stop()
    time_scale(1.0)
    local prev_ped = vx.current_ped
    vx.current_ped = nil
    if prev_ped and prev_ped ~= ped and exists(prev_ped) then
        set_ik_enabled(prev_ped, true)
        set_player_anim_lock(prev_ped, false)
        clear_walk(prev_ped)
        call("ENTITY::FREEZE_ENTITY_POSITION", "h,b->", prev_ped, false)
        clear_tasks(prev_ped, true)
        level_upright(prev_ped)
    end
    if ped then
        set_ik_enabled(ped, true)
        set_player_anim_lock(ped, false)
        clear_walk(ped)
        call("ENTITY::FREEZE_ENTITY_POSITION", "h,b->", ped, false)
        clear_tasks(ped, true)
        level_upright(ped)
    end
    current = nil
    current_posed = false
    walking = false
    ui.walking = false
    ui.playing = nil
    end_sync(true)
    toast("Reset: emote & NPC sync stopped")
end

local function do_sync()
    local ped = player_ped()
    if not ped then
        return
    end
    if sync_on or #guest_list > 0 then
        if not current then
            music_stop()
        end
        end_sync(true)
        if settings.show_hud then
            toast("NPC sync: OFF")
        end
        return
    end
    local emote = current or last_emote
    if not emote then
        toast("Play an emote first, then press " .. settings.sync_key)
        return
    end
    if emote.group then
        toast("Party Mode is not available for group emotes")
        return
    end
    sync_on = true
    if current == emote and current_posed then
        -- already dancing it: you go on where you are and the NPCs join in time with you (their clips take
        -- your clip's clock, sync="1"), instead of everyone starting over
        sync_emote = emote
        vx.sync_started = sync_clock - current_t
    else
        -- nothing playing (or a GTA fallback dance): you dance it too, from the start, so everyone is in time
        do_play(emote, true)
        if current ~= emote then
            sync_on = false
            return
        end
    end
    sync_emote = emote
    recruit(ped)
    recruit_t = math.max(recruit_t, RESCAN_INTERVAL - 0.15)
    if settings.show_hud then
        toast(`NPC sync: {ui.sync_count} dancing with you`)
    end
end

local function do_walk(on: boolean)
    local ped = player_ped()
    if not ped or not current or not current_posed or not current.walk then
        walking = false
        ui.walking = false
        return
    end
    if on then
        walking = true
        ui.walking = true
        if not walk_mbr then
            prime_walk(ped, current.walk_speed)
        end
        -- walk <-> stand: a long eased blend (plugin 1.0.56 "blend"), on the same beat (keep_phase)
        pose_play(ped, current.move_pose or (current.pose .. "_move"), { keep_phase = "1", blend = vx.WALK_BLEND })
        vx.group_move_set(ped, true)
    else
        walking = false
        ui.walking = false
        call("PED::SET_PED_MOVE_RATE_OVERRIDE", "h,f32->", ped, 1.0)
        pose_play(ped, current.pose, { loop = "1", keep_phase = "1", blend = vx.WALK_BLEND })
        vx.group_move_set(ped, false)
    end
end

-- A source pose failure must never masquerade as a different dance.
local function do_fallback(h: string, clip: string, reason: string?)
    local ped = player_ped()
    if ped and h == ped then
        if current and current_posed and current.pose and string.sub(clip, 1, #current.pose) == current.pose then
        if not current.hash then -- an imported (fn_) emote never falls back to a different dance
            do_stop(false)
            toast("Source animation unavailable; playback stopped")
            return
        end
            current_posed = false
            prop_stop(ped)
            vx.group_release()
            vx.group_waiting = nil
            vx.hand_ik_clear(ped)
            set_ik_enabled(ped, true)
            set_player_anim_lock(ped, false)
            if walking or walk_mbr ~= nil then
                clear_walk(ped)
            end
            walking = false
            ui.walking = false
            start_scenario(ped, current.hash or DEFAULT_DANCE)
            toast("Custom animation unavailable: GTA dance fallback")
        end
        return
    end
    if vx.partners[h] then
        vise.log(TAG .. `group partner could not be posed ({tostring(reason)}): released`)
        vx.group_drop(h)
        return
    end
    local g = guests[h]
    if g then
        local key = if reason and reason ~= "" then reason else "prep"
        vx.fallback_counts[key] = (vx.fallback_counts[key] or 0) + 1
    end
    if g and g.posed and sync_emote and g.clip == clip then
        pose_stop(h)
        g.posed = false
        if reason == "no_skel" or reason == "no_pass" or reason == "no_tracks" or reason == "lost" or reason == "full" then
            g.retry_pose = true
            g.retry_at = sync_clock + RESCAN_INTERVAL
        end
        if exists(h) then
            if g.frozen then call("ENTITY::FREEZE_ENTITY_POSITION", "h,b->", h, false) end
            g.frozen = false
            set_ik_enabled(h, true)
            lock_guest_state(h, true, false)
            -- Release the standing task and retry only the requested source pose.
            clear_tasks(h, true)
        end
    end
end

local wheel_scroll = 0      -- pending mouse wheel notches from vi-emotes-pose.asi

vise.events.on("vi_emotes:control",function(msg: any)
    if type(msg)=="table"and msg.cmd=="stop_for_webs"and msg.source=="webswing"then
        enqueue({kind="stop",everyone=false})
    end
end)

vise.events.on("vi_emotes:pose_status", function(msg: any)
    if type(msg) ~= "table" then
        return
    end
    if msg.cmd == "ready" then
        if not pose.ready then
            vise.log(TAG .. "body animations: vi-emotes-pose " .. tostring(msg.version or "?"))
        end
        pose.ready = true
        pose.music_ready = msg.music == "1"
        prop_tracks_ready = msg.prop_tracks == "1"
        vx.shop_ui_open = msg.shop == "1"
        vx.in_shop = msg.in_shop == "1"
        if not vx.group_preloaded then
            vx.group_preloaded = true
            vx.preload_group_clips()
        end
    elseif msg.cmd == "music_fail" then
        pose.music_ready = false
        music.plugin = false
        ui.music_on = false
        if music.emote then
            enqueue({ kind = "music_fallback" })
        end
    elseif msg.cmd == "shop_ui" then
        vx.shop_ui_open = msg.open == "1"
        vx.in_shop = msg.in_shop == "1"
    elseif msg.cmd == "pad" then
        vx.hw_pad_has = msg.has == "1"
        vx.hw_pad_mask = tonumber(msg.mask) or 0
    elseif msg.cmd == "prop_reference" then
        prop_accept_reference(msg)
    elseif msg.cmd == "paused" then
        local was = plugin_paused
        plugin_paused = msg.value == "1"
        if was and not plugin_paused then
            resume_grace_t = 0.25
        end
    elseif msg.cmd == "wheel" then
        local d = tonumber(msg.delta)
        if ui.wheel_open and d and d ~= 0 then
            wheel_scroll += math.floor(d)
        end
    elseif msg.cmd == "mouse" then
        if ui.wheel_open then
            local dx = tonumber(msg.dx) or 0
            local dy = tonumber(msg.dy) or 0
            if dx ~= 0 or dy ~= 0 then
                vx.m_dx = (vx.m_dx or 0) + dx
                vx.m_dy = (vx.m_dy or 0) + dy
            end
            if msg.lmb == "1" then
                vx.m_lmb = true
            end
            if msg.rmb == "1" then
                vx.m_rmb = true
            end
        end
    elseif msg.cmd == "probe_result" and type(msg.req) == "string" then
        vx.probe_results[msg.req] = msg
    elseif msg.cmd == "stale" and type(msg.list) == "string" then
        for hex in string.gmatch(msg.list, "%x+") do
            local h = vx.decode_hex16(hex)
            if h and guests[h] then
                vx.stale_pending[h] = true
            end
        end
    elseif msg.cmd == "peds" and type(msg.list) == "string" then
        if msg.first == "1" then
            pool_peds = {}
            pool_peds_seen = {}
        end
        for hex in string.gmatch(msg.list, "%x+") do
            local h = vx.decode_hex16(hex)
            if h and vise.native.handle_valid(h) and not pool_peds_seen[h] then
                pool_peds_seen[h] = true
                table.insert(pool_peds, h)
            end
        end
    elseif (msg.cmd == "prepared" and msg.ok == "0" or msg.cmd == "lost") and type(msg.ped) == "string" and #msg.ped == 32 then
        local h = vx.decode_hex16(msg.ped)
        if h then
            local rsn = if msg.cmd == "lost" then "lost" else tostring(msg.reason or "")
            enqueue({ kind = "fallback", ped = h, clip = tostring(msg.clip or ""), reason = rsn })
        end
    end
end)

-- ---------------------------------------------------------------------------
-- VISE menu (Insert > Extensions & Custom Menus)
-- ---------------------------------------------------------------------------

local bridge = nil
local main_page = nil

local function radius_label(): string
    return `NPC sync radius: {settings.sync_radius} m  (press for +50)`
end

local function max_label(): string
    return `Max NPCs: {settings.sync_max}  (press for +50)`
end

local function volume_label(): string
    return `Music volume: {math.floor(settings.music_volume * 100 + 0.5)}%  (press for +25%)`
end

local PAD_BTN_LABELS: { [string]: string } = {
    DPAD_LEFT = "D-Pad Left",
    DPAD_RIGHT = "D-Pad Right",
    DPAD_UP = "D-Pad Up",
    DPAD_DOWN = "D-Pad Down",
    LB = "LB / L1",
    RB = "RB / R1",
    LT = "LT / L2",
    RT = "RT / R2",
    LS = "LS / L3",
    RS = "RS / R3",
    BACK = "Select / Share",
    TOUCHPAD = "Touchpad",
    A = "A / Cross",
    B = "B / Circle",
    X = "X / Square",
    Y = "Y / Triangle",
}

vx.hw_pad_has = false
vx.hw_pad_mask = 0
vx.PAD_BIT = {
    DPAD_UP    = 1,
    DPAD_DOWN  = 2,
    DPAD_LEFT  = 4,
    DPAD_RIGHT = 8,
    A          = 16,
    B          = 32,
    X          = 64,
    Y          = 128,
    LB         = 256,
    RB         = 512,
    LT         = 1024,
    RT         = 2048,
    LS         = 4096,
    RS         = 8192,
    BACK       = 16384,
    TOUCHPAD   = 32768,
}

local REBIND_KB_KEYS: { string } = {
    "A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L", "M",
    "N", "O", "P", "Q", "R", "S", "T", "U", "V", "W", "X", "Y", "Z",
    "0", "1", "2", "3", "4", "5", "6", "7", "8", "9",
    "F1", "F2", "F3", "F4", "F5", "F6", "F7", "F8", "F9", "F10", "F11", "F12",
    "TAB", "CAPS", "LSHIFT", "RSHIFT", "LCTRL", "RCTRL", "LALT", "RALT",
    "MMB", "MOUSE4", "MOUSE5",
    "NUM0", "NUM1", "NUM2", "NUM3", "NUM4", "NUM5", "NUM6", "NUM7", "NUM8", "NUM9",
    "GRAVE", "MINUS", "EQUALS", "LBRACKET", "RBRACKET", "SEMICOLON", "APOSTROPHE",
    "COMMA", "PERIOD", "SLASH", "BACKSLASH", "HOME", "END", "DELETE", "PAGEUP", "PAGEDOWN",
}

local REBIND_PAD_BTNS: { string } = {
    "DPAD_LEFT", "DPAD_RIGHT", "DPAD_UP", "DPAD_DOWN",
    "LB", "RB", "LT", "RT", "LS", "RS",
    "BACK", "TOUCHPAD", "X", "Y", "B", "A",
}

local rebind_mode: string? = nil -- "kb", "kb_mod", "pad", "pad_mod"
local rebind_t = 0.0
local rebind_arm_t = 0.0
local rebind_cooldown_t = 0.0
vx.rebind_wait_release = false
vx.rebind_wait_t = 0.0
vx.rebind_first = nil
vx.rebind_hold_t = 0.0
vx.rebind_release_t = 0.0

function vx.kb_combo_str(): string
    if type(settings.wheel_key_mod) == "string" and settings.wheel_key_mod ~= "" then
        return `{settings.wheel_key_mod} + {settings.wheel_key}`
    end
    return settings.wheel_key
end

function vx.pad_combo_str(): string
    local p = PAD_BTN_LABELS[settings.pad_button] or settings.pad_button
    if type(settings.pad_mod) == "string" and settings.pad_mod ~= "" then
        local m = PAD_BTN_LABELS[settings.pad_mod] or settings.pad_mod
        return `{m} + {p}`
    end
    return p
end

-- which keys the key capture below writes: the wheel's, or the Conga Line's (same capture, combos included)
vx.RBK_WHEEL = { k = "wheel_key", km = "wheel_key_mod", p = "pad_button", pm = "pad_mod", kname = "KB wheel", pname = "Pad wheel" }
vx.RBK_CONGA = { k = "conga_key", km = "conga_key_mod", p = "conga_pad", pm = "conga_pad_mod", kname = "Conga Line", pname = "Conga Line (pad)" }
vx.rbk = vx.RBK_WHEEL
function vx.rb_kstr(t): string
    t = t or vx.rbk
    local m = settings[t.km]
    return if type(m) == "string" and m ~= "" then `{m} + {settings[t.k]}` else settings[t.k]
end
function vx.rb_pstr(t): string
    t = t or vx.rbk
    local pb, m = settings[t.p], settings[t.pm]
    local pl = PAD_BTN_LABELS[pb] or pb
    return if type(m) == "string" and m ~= "" then `{PAD_BTN_LABELS[m] or m} + {pl}` else pl
end
function vx.conga_kb_label(): string
    if rebind_mode == "kb" and vx.rbk == vx.RBK_CONGA then
        return "Conga Line key (KB/Mouse): [PRESS KEY OR COMBO...]"
    end
    return `Conga Line key (KB/Mouse): {vx.rb_kstr(vx.RBK_CONGA)}`
end
function vx.conga_pad_label(): string
    if rebind_mode == "pad" and vx.rbk == vx.RBK_CONGA then
        return "Conga Line button (pad): [PRESS BUTTON OR COMBO...]"
    end
    return `Conga Line button (pad): {vx.rb_pstr(vx.RBK_CONGA)}`
end

local function kb_bind_label(): string
    if rebind_mode == "kb" and vx.rbk == vx.RBK_WHEEL then
        return "KB wheel key: [PRESS KEY OR COMBO...]"
    end
    return `KB wheel key: {settings.wheel_key}  (active: {vx.kb_combo_str()})`
end

function vx.kb_mod_label(): string
    if rebind_mode == "kb_mod" then
        return "KB wheel combo (2nd key): [PRESS KEY...]"
    end
    local m = if settings.wheel_key_mod ~= "" then settings.wheel_key_mod else "None"
    return `KB wheel combo (2nd key): {m}`
end

local function pad_bind_label(): string
    if rebind_mode == "pad" and vx.rbk == vx.RBK_WHEEL then
        return "Pad wheel button: [PRESS BUTTON OR COMBO...]"
    end
    local pretty = PAD_BTN_LABELS[settings.pad_button] or settings.pad_button
    return `Pad wheel button: {pretty}  (active: {vx.pad_combo_str()})`
end

function vx.pad_mod_label(): string
    if rebind_mode == "pad_mod" then
        return "Pad wheel combo (2nd button): [PRESS BUTTON...]"
    end
    local m = if settings.pad_mod ~= "" then (PAD_BTN_LABELS[settings.pad_mod] or settings.pad_mod) else "None"
    return `Pad wheel combo (2nd button): {m}`
end

local function pad_page_label(): string
    if settings.pad_page_mode == "BUMPERS" then
        return "Pad page buttons: LB / RB (L1 / R1)"
    end
    return "Pad page buttons: LT / RT (L2 / R2)"
end

local function refresh_bind_labels()
    if main_page then
        main_page:set_label("bind_kb", kb_bind_label())
        main_page:set_label("bind_kb_mod", vx.kb_mod_label())
        main_page:set_label("bind_pad", pad_bind_label())
        main_page:set_label("bind_pad_mod", vx.pad_mod_label())
        main_page:set_label("conga_kb", vx.conga_kb_label())
        main_page:set_label("conga_pad", vx.conga_pad_label())
        if bridge then
            pcall(function()
                bridge:sync(true)
            end)
        end
    end
end

function vx.finish_rebind(cooldown: number)
    rebind_mode = nil
    vx.rebind_wait_release = false
    vx.rebind_wait_t = 0.0
    vx.rebind_first = nil
    vx.rebind_hold_t = 0.0
    vx.rebind_release_t = 0.70
    rebind_cooldown_t = cooldown
    refresh_bind_labels()
end

local function start_rebind(mode: string)
    vx.rbk = if mode == "conga_kb" or mode == "conga_pad" then vx.RBK_CONGA else vx.RBK_WHEEL
    if mode == "conga_kb" then
        mode = "kb"
    elseif mode == "conga_pad" then
        mode = "pad"
    end
    rebind_mode = mode
    rebind_t = 12.0
    rebind_arm_t = 0.15
    vx.rebind_wait_release = true
    vx.rebind_wait_t = 0.0
    vx.rebind_first = nil
    vx.rebind_hold_t = 0.0
    vx.rebind_release_t = 0.0
    pcall(vise.events.emit, "vi_emotes:pose", { cmd = "wheel_lock", hold = "1" })
    refresh_bind_labels()
    if mode == "kb" then
        toast(`{vx.rbk.kname}: press key (or hold 1st + press 2nd for combo) - ESC cancels, BACKSPACE = {DEFAULTS[vx.rbk.k]}`)
    elseif mode == "kb_mod" then
        toast("Press 2nd KB key for wheel combo - ESC cancels, BACKSPACE = None")
    elseif mode == "pad" then
        toast(`{vx.rbk.pname}: press pad button (or hold 1st + press 2nd for combo) - ESC cancels, BACKSPACE = {if vx.rbk == vx.RBK_CONGA then "RS/R3 + D-Pad Up" else "D-Pad Left + RS/R3"}`)
    else
        toast("Press 2nd pad button for wheel combo - ESC cancels, BACKSPACE = None")
    end
end

if MenuBridge then
    local ok, err = pcall(function()
        bridge = MenuBridge.new()
        main_page = bridge:add_menu("vi_emotes", "VI Emotes", "Emote wheel, controls, audio, and NPC party sync")

        -- Quick Actions
        main_page:add_action("stop", "Reset / Unstuck (stop all)", "Unstuck player, stop emote, music, and release all synced NPCs.", function()
            enqueue({ kind = "reset" })
        end)
        main_page:add_action("sync", "Toggle NPC Party Sync (Y)", "Nearby NPCs dance your emote in sync with you.", function()
            enqueue({ kind = "sync" })
        end)

        -- Controls & Keybinds
        main_page:add_action("hdr_controls", "--- CONTROLS & KEYBINDS ---", "Configure single keys or 2-button combos to open the emote wheel.", function() end)
        main_page:add_action("bind_kb", kb_bind_label(), "Press Enter, then press a key (or hold modifier + key for a combo). BACKSPACE resets to B.", function()
            start_rebind("kb")
        end)
        main_page:add_action("bind_kb_mod", vx.kb_mod_label(), "Optional 2nd keyboard/mouse key required together with the wheel key (e.g. LALT + B). BACKSPACE = None.", function()
            start_rebind("kb_mod")
        end)
        main_page:add_action("bind_pad", pad_bind_label(), "Press Enter, then press a controller button (or hold 2 buttons together for a combo). BACKSPACE resets to D-Pad Left + RS/R3.", function()
            start_rebind("pad")
        end)
        main_page:add_action("bind_pad_mod", vx.pad_mod_label(), "Optional 2nd controller button required together with the pad wheel button (e.g. LT + D-Pad Left). BACKSPACE = None.", function()
            start_rebind("pad_mod")
        end)
        main_page:add_action("clear_combos", "Clear wheel combos (back to single button)", "Removes both KB and Pad 2nd combo buttons so single key/button opens the wheel.", function()
            settings.wheel_key_mod = ""
            settings.pad_mod = ""
            save_settings()
            refresh_bind_labels()
            toast("Wheel combos cleared (single button mode)")
        end)
        main_page:add_action("pad_page", pad_page_label(), "Switch wheel page buttons between LB/RB (L1/R1) and LT/RT (L2/R2).", function()
            settings.pad_page_mode = if settings.pad_page_mode == "BUMPERS" then "TRIGGERS" else "BUMPERS"
            save_settings()
            main_page:set_label("pad_page", pad_page_label())
        end)
        main_page:add_toggle("quick_tap", "Quick-tap wheel (stop / replay)", "Tap the wheel button to stop the active emote or replay the last emote (OFF = hold-only).", settings.quick_tap, function(on)
            settings.quick_tap = on
            save_settings()
        end)

        -- Wheel & HUD
        main_page:add_action("hdr_wheel", "--- WHEEL & HUD ---", "Wheel appearance, context blocks, and popup notifications.", function() end)
        main_page:add_action("wheel_style", `Wheel style: {if settings.wheel_style == "CLASSIC" then "Classic RDR2" else "Fortnite"}`, "Switch between the modern Fortnite emote wheel and the classic RDR2 wheel.", function()
            settings.wheel_style = if settings.wheel_style == "CLASSIC" then "FORTNITE" else "CLASSIC"
            save_settings()
            main_page:set_label("wheel_style", `Wheel style: {if settings.wheel_style == "CLASSIC" then "Classic RDR2" else "Fortnite"}`)
        end)
        main_page:add_toggle("wheel_in_vehicle", "Allow wheel in vehicles", "Allow opening the emote wheel while inside vehicles (OFF avoids car radio conflicts).", settings.wheel_in_vehicle, function(on)
            settings.wheel_in_vehicle = on
            save_settings()
        end)
        main_page:add_toggle("block_scripted_cam", "Block wheel in cutscenes & scripted cams", "Prevents opening the emote wheel during cutscenes, shops/counters, and focus cameras.", settings.block_scripted_cam, function(on)
            settings.block_scripted_cam = on
            save_settings()
        end)
        main_page:add_toggle("extra_pages", "Extra wheel pages (GTA dances)", "Append GTA scenario dances and legacy pages at the end of the wheel.", settings.extra_pages, function(on)
            settings.extra_pages = on
            save_settings()
            build_pages()
            ui.page = 1
            ui.slot = nil
        end)
        main_page:add_toggle("show_hud", "Show status HUD", "Show bottom popup with active emote, dancing NPC count, and sync notifications.", settings.show_hud, function(on)
            settings.show_hud = on
            save_settings()
        end)
        main_page:add_toggle("hide_wheel_cursor", "Hide wheel mouse cursor", "Hide the dot cursor inside the emote wheel when selecting with the mouse.", settings.hide_wheel_cursor, function(on)
            settings.hide_wheel_cursor = on
            save_settings()
        end)
        main_page:add_toggle("group_wait_toast", "Group waiting toast", "Show the popup when waiting for someone to join a group emote.", settings.group_wait_toast, function(on)
            settings.group_wait_toast = on
            save_settings()
        end)
        main_page:add_toggle("party_group_toast", "Party off toast (group emote)", "Show the popup when Party Mode turns off after switching to a group emote.", settings.party_group_toast, function(on)
            settings.party_group_toast = on
            save_settings()
        end)

        -- Animation & Movement
        main_page:add_action("hdr_anim", "--- ANIMATION & MOVEMENT ---", "Body animation engine, movement cancel, and rotation lock.", function() end)
        main_page:add_toggle("use_pose", "Custom body animations", "Use retargeted animations (vi-emotes-pose plugin). OFF falls back to GTA dances.", settings.use_pose, function(on)
            settings.use_pose = on
            save_settings()
        end)
        main_page:add_toggle("cancel_on_move", "Movement cancels emote", "A, S, D, SPACE stop the emote (W walks during traversal emotes).", settings.cancel_on_move, function(on)
            settings.cancel_on_move = on
            save_settings()
        end)
        main_page:add_toggle("lock_rotation", "Lock rotation during emotes", "Character keeps facing the same way while turning the camera (walking emotes still turn).", settings.lock_rotation, function(on)
            settings.lock_rotation = on
            save_settings()
        end)

        -- Audio
        main_page:add_action("hdr_audio", "--- AUDIO ---", "Emote music playback, volume, and wheel UI sound effects.", function() end)
        main_page:add_toggle("music", "Emote music", "Play each emote's intro and loop music.", settings.music, function(on)
            settings.music = on
            save_settings()
            if not on then
                enqueue({ kind = "music_off" })
            end
        end)
        main_page:add_action("volume", volume_label(), "Cycle emote music volume from 25% to 200%.", function()
            settings.music_volume = if settings.music_volume >= 2.0 then 0.25 else settings.music_volume + 0.25
            save_settings()
            main_page:set_label("volume", volume_label())
        end)
        main_page:add_toggle("music_walls", "Walls muffle party music", "Party music is quieter and duller when a wall is between you and the dancers (off by default).", settings.music_walls, function(on)
            settings.music_walls = on
            save_settings()
        end)
        main_page:add_toggle("hide_guest_weapons", "Hide NPC weapons", "People dancing with you put their weapon out of sight until they stop.", settings.hide_guest_weapons, function(on)
            settings.hide_guest_weapons = on
            save_settings()
        end)
        main_page:add_toggle("party_music_follow", "Party music follows player", "Keep emote music following you when you detach from an active Party Mode dance (OFF = stays where you danced).", settings.party_music_follow, function(on)
            settings.party_music_follow = on
            save_settings()
        end)
        main_page:add_toggle("ui_sounds", "Wheel UI sounds", "Navigation ticks and activation sound.", settings.ui_sounds, function(on)
            settings.ui_sounds = on
            save_settings()
        end)

        -- NPC Party Mode
        main_page:add_action("hdr_party", "--- NPC PARTY MODE ---", "Settings for synced crowd dancing around the player.", function() end)
        main_page:add_toggle("party_auto", "Auto-join party mode", "Nearby NPCs automatically join when you dance without pressing Y.", settings.party_auto, function(on)
            settings.party_auto = on
            save_settings()
        end)
        main_page:add_toggle("quick_party", "Quick Party Mode (Y)", "While an emote plays, press Y (pad) or the Party key (KB/Mouse) to turn Party Mode on or off without opening the emote wheel.", settings.quick_party, function(on)
            settings.quick_party = on
            save_settings()
        end)
        main_page:add_action("radius", radius_label(), "NPC sync recruitment radius from 50 to 500 metres.", function()
            settings.sync_radius = if settings.sync_radius >= 500 then 50 else math.min(500, settings.sync_radius + 50)
            save_settings()
            main_page:set_label("radius", radius_label())
        end)
        main_page:add_action("max", max_label(), "Maximum simultaneous dancing NPCs from 50 to 500.", function()
            settings.sync_max = if settings.sync_max >= 500 then 50 else math.min(500, settings.sync_max + 50)
            save_settings()
            main_page:set_label("max", max_label())
        end)

        -- Conga Line
        main_page:add_action("hdr_conga", "--- CONGA LINE ---", "With a moving emote (W) on, people nearby line up single file behind you doing it too.", function() end)
        main_page:add_action("conga_kb", vx.conga_kb_label(), "Key or combo that starts / stops the Conga Line. Press Enter, then a key, or hold one key and press a 2nd for a combo. BACKSPACE resets to C.", function()
            start_rebind("conga_kb")
        end)
        main_page:add_action("conga_pad", vx.conga_pad_label(), "Pad button or combo for the Conga Line. Press Enter, then a button, or hold one and press a 2nd for a combo. BACKSPACE resets to RS/R3 + D-Pad Up.", function()
            start_rebind("conga_pad")
        end)
        main_page:add_toggle("conga_anywhere", "Conga Line key outside the wheel", "The key / combo also works while the emote wheel is closed (OFF = only inside the wheel).", settings.conga_anywhere, function(on)
            settings.conga_anywhere = on
            save_settings()
        end)

        -- Reuse 20 actions: eagerly registering 1,277 entries exceeds the VM budget.
        local per = 20
        local menu_page = 1
        local menu_pages = math.ceil(#rdr_emotes / per)
        local page = bridge:add_menu("vi_emotes_rdr", "VI Emotes: Browse", "Browse all emotes, 20 at a time")
        local function update_browser()
            for slot = 1, per do
                local emote = rdr_emotes[(menu_page - 1) * per + slot]
                local label = "(empty)"
                if emote then
                    label = emote.label .. (if emote.is_experimental then "  [EXP]" elseif emote.is_new then "  [NEW]" else "") .. (if emote.walk then "  (W)" else "")
                end
                page:set_label(`e{slot}`, label)
            end
            page:set_label("previous", `Previous page ({menu_page}/{menu_pages})`)
            page:set_label("next", `Next page ({menu_page}/{menu_pages})`)
        end
        page:add_action("previous", "Previous page", "", function()
            menu_page = (menu_page - 2) % menu_pages + 1
            update_browser()
        end)
        page:add_action("next", "Next page", "", function()
            menu_page = menu_page % menu_pages + 1
            update_browser()
        end)
        for slot = 1, per do
            page:add_action(`e{slot}`, "Loading emote", "", function()
                local emote = rdr_emotes[(menu_page - 1) * per + slot]
                if emote then
                    enqueue({ kind = "play", emote = emote })
                end
            end)
        end
        update_browser()
        if not bridge:sync(true) then
            vise.log(TAG .. "VISE menu: sync refused")
        end
    end)
    if not ok then
        vise.log(TAG .. "VISE menu pages not added: " .. tostring(err))
        bridge = nil
    end
end

-- ---------------------------------------------------------------------------
-- Input tick (never waits)
-- ---------------------------------------------------------------------------

local hold_t = 0.0
local hold_down = false
local wheel_cancelled = false
local block_grace_t = 0.0
local sync_t = 0.0

-- Game PAD:: control hashes (verified on build 1.0.2.1 in scripts/lib/ui_kit_game.luau)
-- so PlayStation DualSense / DualShock and any controller the game reads work natively,
-- not only XInput pads seen by vise.input.pad_*.
local GAME_PAD_BTNS: { [string]: { number } } = {
    DPAD_UP = { 0x911CB09E, 0x0DC15ADD, 0x6319DB71 },
    DPAD_DOWN = { 0x4403F97F, 0xB1DA5574, 0x05CA7C52 },
    DPAD_LEFT = { 0xAD7FCC5B, 0x1AF81D9E, 0xA65EBAB4 },
    DPAD_RIGHT = { 0x65F9EC5B, 0x82A9B758, 0xDEB34313 },
    A = { 0x43DBF61F, 0x37933367, 0xC7B5340A, 0x8FFC75D6 },
    B = { 0x308588E6, 0x22A3B800, 0x156F7119, 0xE30CD707, 0xB2F377E8 },
    X = { 0xFBD7B3E6, 0xA4DB0458, 0x6DB8C62F, 0xD9D0E1C0 },
    Y = { 0xD596CFB0, 0x771D6E13, 0x7C0162C0, 0xCEFD9220 },
    LB = { 0xCBD5B26E, 0xE624C062, 0xE885EF16, 0xAC4BD4F1, 0x9469BE68 },
    RB = { 0x110AD1D2, 0x91E9231C, 0x17BEC168, 0xDE794E3E },
    LT = { 0x26E9DC00, 0x2B314A1E, 0x51104035, 0xF84FA74F },
    RT = { 0x8CC9CD42, 0x26E9CD17, 0x6FED71BC, 0x07CE1E61 },
    LS = { 0xDB096B85, 0x43CDA5B0 },
    RS = { 0x9959A6F0, 0x7DA48D2A },
    BACK = { 0x171910DC },
}

local GAME_PAD_TRIGGERS: { [string]: { number } } = {
    LT = { 0xF84FA74F, 0x26E9DC00, 0x2B314A1E, 0x51104035 },
    RT = { 0x07CE1E61, 0x8CC9CD42, 0x26E9CD17, 0x6FED71BC },
}

local GAME_PAD_AXES: { [string]: { hashes: { number }, invert: boolean } } = {
    RX = { hashes = { 0xA6B769E9, 0x3D23549A, 0xA987235F }, invert = false },
    RY = { hashes = { 0x27A5EBC0, 0xEB4130DF, 0xD2047988 }, invert = true },
    LX = { hashes = { 0x1F8EEF84, 0xFB56DD5B, 0x4D8FB4C1 }, invert = false },
    LY = { hashes = { 0x5418D8AB, 0x091178D0, 0xFDA83190 }, invert = true },
}

-- Weapon-wheel / holster / quick-draw controls disabled with bDisableRelatedActions=true
-- so L1/LB page switching never opens the weapon wheel or quick-draws a gun on any pad.
vx.WHEEL_BLOCK_WPN = {
    0xAC4BD4F1, -- INPUT_OPEN_WHEEL_MENU (L1/LB hold)
    0x9469BE68, -- draw / holster weapon (L1/LB tap)
    0xB238FE0B, -- INPUT_TOGGLE_HOLSTER
    0x080B8809, -- INPUT_SELECT_WEAPON
    0x6070D032, -- INPUT_QUICK_EQUIP_ITEM
    0xCE303F91, -- INPUT_QUICK_SELECT_WEAPON
    0xD0842EDF, -- INPUT_SELECT_NEXT_WEAPON
    0xF78D7337, -- INPUT_SELECT_PREV_WEAPON
    0xFD0F0C2C, -- INPUT_NEXT_WEAPON
    0xCC1075A7, -- INPUT_PREV_WEAPON
    0xC70843F0, -- INPUT_WEAPON_WHEEL_NEXT
    0x8601EC91, -- INPUT_WEAPON_WHEEL_PREV
    0xDD1F39CD, -- INPUT_WEAPON_WHEEL_UD
    0xD14898A0, -- INPUT_WEAPON_WHEEL_LR
    0x2A6D2983, -- INPUT_WHEEL_NEXT
    0x197ACAA2, -- INPUT_WHEEL_PREV
    0x4CC0E2FE, -- INPUT_OPEN_SATCHEL_MENU
    0x889A626F, -- vehicle weapon
}

-- Gameplay controls suppressed each tick while the emote wheel is open (and during
-- post-close release grace) so L1/R1, Circle/B, Triangle/Y and Right Stick never open
-- the weapon wheel, quick-draw a weapon, take cover, punch or spin the camera.
local WHEEL_BLOCK: { number } = {
    0xDE794E3E, -- cover (R1/RB)
    0xCEE12B50, -- special ability
    0xE30CD707, -- reload (Circle/B)
    0xB2F377E8, -- melee (Circle/B)
    0xCEFD9220, -- enter vehicle (Triangle/Y)
    0x07CE1E61, -- attack
    0xF84FA74F, -- aim
    0xF8982F00, -- lock-on
    0xF63A17F9, -- lock-on option 1
    0x26A18F47, -- lock-on option 2
    0x09A92B8B, -- lock-on option 3
    0xD9D0E1C0, -- jump
    0x8FFC75D6, -- sprint
    0x06052D11, -- dive
    0x972F8D1E, -- character wheel
    0x4CF871D0, -- phone
    0x0F39B3D4, -- radar mode
    0xE8342FF2, -- multiplayer info
    0x580C4473, -- HUD special
    0x7DCA9C75, -- talk
    0xB73BCA77, -- context
    0xF19BE385, -- context secondary
    0xF6BB7378, -- interact
    0x424BD2D2, -- interact alt
    0x22E0F7E7, -- radio
    0x9785CE13, -- radio alt
    0x9959A6F0, -- look behind
    0xA987235F, -- look LR (camera)
    0xD2047988, -- look UD (camera)
    0xDB096B85, -- duck (L3)
    0x7F8D09B8, -- next camera (R3)
    0x8FFC75D6, -- sprint
    0xC0651D40, -- look up only
    0x8ED92E16, -- look down only
    0x08F8BC6D, -- look left only
    0xA1EB1353, -- look right only
    0x5D4CBC22, -- scaled look LR
    0x1863BE3D, -- scaled look UD
    0x3C38CE23, -- vehicle look LR
    0x18597A71, -- vehicle look UD
    0x39CCABD5, -- vehicle mouse control override
    0xA6B769E9, -- script right axis X
    0x27A5EBC0, -- script right axis Y
}

-- Only while the wheel is open: whoever still holds the stick or W walks on as soon as it closes.
vx.move_block = {
    0x4D8FB4C1, -- move LR
    0xFDA83190, -- move UD
}
-- What must be let go after the wheel closes before the game gets its controls back
vx.held_pad = { "LB", "RB", "LT", "RT", "A", "B", "X", "Y", "LS", "RS" }
vx.held_keys = { "LMB", "RMB" }
vx.wait_release = false

local pad_prev: { [string]: boolean } = {}
local pad_now: { [string]: boolean } = {}

local function key_down(name: string): boolean
    local ok, r = pcall(vise.input.is_down, name)
    return ok and r == true
end

local function key_pressed(name: string): boolean
    local ok, r = pcall(vise.input.just_pressed, name)
    return ok and r == true
end

local function pad_down(name: string): boolean
    if vx.hw_pad_has then
        local bit = vx.PAD_BIT[name]
        if bit then
            return bit32.band(vx.hw_pad_mask, bit) ~= 0
        end
        return false
    end
    local ok, r = pcall(vise.input.pad_is_down, name)
    if ok and r == true then
        return true
    end
    if name == "LT" or name == "RT" then
        local oka, ax = pcall(vise.input.pad_axis, name)
        if oka and type(ax) == "number" and ax > 0.45 then
            return true
        end
    end
    local hashes = GAME_PAD_BTNS[name]
    if hashes and vise.native.available() then
        local need_unbound = ui.wheel_open or block_grace_t > 0 or vx.wheel_release_wait == true
            or name == settings.pad_button or name == settings.pad_mod
        for _, h in ipairs(hashes) do
            local okc, down = call("PAD::IS_CONTROL_PRESSED", "i32,u32->b", 0, h)
            if okc and down == true then
                return true
            end
            if need_unbound then
                local oku, uv = call("PAD::GET_CONTROL_UNBOUND_NORMAL", "i32,u32->f32", 0, h)
                if oku and type(uv) == "number" and uv == uv and uv > 0.5 then
                    return true
                end
            end
        end
    end
    local thashes = GAME_PAD_TRIGGERS[name]
    if thashes and vise.native.available() then
        for _, h in ipairs(thashes) do
            local okc, v = call("PAD::GET_CONTROL_UNBOUND_NORMAL", "i32,u32->f32", 0, h)
            if okc and type(v) == "number" and v == v and v > 0.45 then
                return true
            end
        end
    end
    return false
end

local function poll_pad_edges()
    for _, btn in ipairs({ "LB", "RB", "LT", "RT", "B", "X", "Y", settings.conga_pad }) do
        pad_prev[btn] = pad_now[btn] == true
        pad_now[btn] = pad_down(btn)
    end
end

local function pad_pressed(name: string): boolean
    local ok, r = pcall(vise.input.pad_just_pressed, name)
    if ok and r == true then
        return true
    end
    return pad_now[name] == true and pad_prev[name] ~= true
end

local function pad_axis(name: string): number
    local ok, r = pcall(vise.input.pad_axis, name)
    if ok and type(r) == "number" and math.abs(r) > 0.05 then
        return r
    end
    local spec = GAME_PAD_AXES[name]
    if spec and vise.native.available() then
        local best = 0.0
        for _, h in ipairs(spec.hashes) do
            local okc, v = call("PAD::GET_CONTROL_NORMAL", "i32,u32->f32", 0, h)
            if not okc or type(v) ~= "number" or math.abs(v) < 0.01 then
                okc, v = call("PAD::GET_CONTROL_UNBOUND_NORMAL", "i32,u32->f32", 0, h)
            end
            if okc and type(v) == "number" and v == v and math.abs(v) > math.abs(best) then
                best = v
            end
        end
        if math.abs(best) > 0.01 then
            return if spec.invert then -best else best
        end
    end
    return 0.0
end

vx.wpn_lock_ped = nil

function vx.set_weapon_wheel_lock(locked: boolean)
    if not vise.native.available() then
        return
    end
    if locked then
        local ped = player_ped()
        if ped and vx.wpn_lock_ped ~= ped then
            if vx.wpn_lock_ped and exists(vx.wpn_lock_ped) then
                call("WEAPON::_ENABLE_WEAPON_SELECTION_FOR_PED", "h,b->", vx.wpn_lock_ped, false)
            end
            call("WEAPON::_DISABLE_WEAPON_SELECTION_FOR_PED", "h,b,i32->", ped, false, 0)
            vx.wpn_lock_ped = ped
        end
    elseif vx.wpn_lock_ped then
        local h = vx.wpn_lock_ped
        vx.wpn_lock_ped = nil
        if exists(h) then
            call("WEAPON::_ENABLE_WEAPON_SELECTION_FOR_PED", "h,b->", h, false)
        end
    end
end

local function block_wheel_controls()
    if not vise.native.available() then
        return
    end
    vx.set_weapon_wheel_lock(true)
    for _, h in ipairs(vx.WHEEL_BLOCK_WPN) do
        call("PAD::DISABLE_CONTROL_ACTION", "i32,u32,b->", 0, h, true)
    end
    -- the wheel's own buttons are read from the game on some pads: never block those
    local own = GAME_PAD_BTNS[settings.pad_button]
    local own2 = if settings.pad_mod ~= "" then GAME_PAD_BTNS[settings.pad_mod] else nil
    for _, h in ipairs(WHEEL_BLOCK) do
        if not ((own and table.find(own, h)) or (own2 and table.find(own2, h))) then
            call("PAD::DISABLE_CONTROL_ACTION", "i32,u32,b->", 0, h, false)
        end
    end
    if ui.wheel_open then
        for _, h in ipairs(vx.move_block) do
            call("PAD::DISABLE_CONTROL_ACTION", "i32,u32,b->", 0, h, false)
        end
    end
end

-- A trigger, button or the right stick still held from the wheel would fire, aim or swing the
-- camera the moment the game gets it back.
function vx.still_held(): boolean
    for _, btn in ipairs(vx.held_pad) do
        if pad_down(btn) then
            return true
        end
    end
    for _, key in ipairs(vx.held_keys) do
        if key_down(key) then
            return true
        end
    end
    local rx, ry = pad_axis("RX"), pad_axis("RY")
    return rx * rx + ry * ry > 0.04
end

local function page_slots(): number
    local page = pages[ui.page]
    return if page then #page.emotes else 0
end

local function select_slot(slot: number?)
    if slot ~= ui.slot then
        ui.slot = slot
        if slot then
            ui_sound("nav")
        end
    end
end

local function change_page(delta: number)
    if #pages == 0 then
        return
    end
    ui.page = ((ui.page - 1 + delta) % #pages) + 1
    if vx.fw then
        vx.fw.on_page(delta)
    end
    ui_sound("page")
    if ui.slot and ui.slot > page_slots() then
        ui.slot = nil
    end
end

vx.m_x = 0.0
vx.m_y = 0.0
vx.m_dx = 0.0
vx.m_dy = 0.0
vx.m_lmb = false
vx.m_rmb = false
vx.m_active = false
vx.wheel_src = "kb"
vx.wheel_toggle = false

local function open_wheel(open: boolean)
    if ui.wheel_open == open then
        return
    end
    ui.wheel_open = open
    wheel_scroll = 0
    vx.m_x = 0.0
    vx.m_y = 0.0
    vx.m_dx = 0.0
    vx.m_dy = 0.0
    vx.m_lmb = false
    vx.m_rmb = false
    vx.m_active = open and vx.wheel_src == "kb"
    vx.pad_rel_t = 0
    if not open then
        vx.wheel_toggle = false
    end
    if vx.fw then
        vx.fw.on_open(open)
    end
    if open then
        ui_sound("open")
        vx.wheel_release_wait = false
        vise.log(TAG .. `wheel open (src={vx.wheel_src}, hw_pad={tostring(vx.hw_pad_has)}, b={settings.pad_button}, m={settings.pad_mod})`)
        -- settle pad buttons so anything already held when opening does not trigger at once
        for _, btn in ipairs({ "LB", "RB", "LT", "RT", "B", "X", "Y", settings.conga_pad }) do
            local d = pad_down(btn)
            pad_now[btn] = d
            pad_prev[btn] = d
        end
        block_wheel_controls()
        pcall(vise.events.emit, "vi_emotes:pose", { cmd = "wheel", open = "1" })
    else
        ui_sound("close")
        vise.log(TAG .. `wheel close (slot={tostring(ui.slot)}, hold_t={string.format("%.2f", hold_t)}, cancel={tostring(wheel_cancelled)})`)
        block_grace_t = 0.35
        vx.wheel_release_wait = true
        block_wheel_controls()
        pcall(vise.events.emit, "vi_emotes:pose", { cmd = "wheel", open = "0", hold = "1" })
    end
    if settings.slow_wheel then
        enqueue({ kind = "time", scale = if open then 0.3 else 1.0 })
    end
end

local function wheel_input()
    poll_pad_edges()
    if vx.m_lmb then
        vx.m_lmb = false
        local page = pages[ui.page]
        local emote = if page and ui.slot then page.emotes[ui.slot] else nil
        open_wheel(false)
        wheel_cancelled = true
        if emote then
            walk_asked = false
            enqueue({ kind = "play", emote = emote })
        end
        return
    end
    if vx.m_rmb or key_pressed("ESC") then
        vx.m_rmb = false
        open_wheel(false)
        wheel_cancelled = true
        return
    end
    local reset_kb = settings.wheel_key ~= "R" and settings.wheel_key_mod ~= "R" and key_pressed("R")
    local reset_pad = settings.pad_button ~= "X" and settings.pad_mod ~= "X" and pad_pressed("X")
    if reset_kb or reset_pad then
        open_wheel(false)
        wheel_cancelled = true
        pose_stop(nil)
        music_stop()
        jobs = {}
        enqueue({ kind = "reset" })
        return
    end
    if settings.pad_button ~= "B" and settings.pad_mod ~= "B" and pad_pressed("B") then
        open_wheel(false)
        wheel_cancelled = true
        return
    end
    if settings.pad_button ~= "Y" and settings.pad_mod ~= "Y" and pad_pressed("Y") then
        enqueue({ kind = "sync" })
    end
    if wheel_scroll ~= 0 then
        -- Fortnite convention: scroll down (negative delta) = next page (+1), scroll up = previous (-1)
        change_page(-wheel_scroll)
        wheel_scroll = 0
    end
    local pad_prev_btn = if settings.pad_page_mode == "BUMPERS" then "LB" else "LT"
    local pad_next_btn = if settings.pad_page_mode == "BUMPERS" then "RB" else "RT"
    if key_pressed("COMMA") or key_pressed("PAGEUP")
        or (settings.pad_button ~= pad_prev_btn and settings.pad_mod ~= pad_prev_btn and pad_pressed(pad_prev_btn)) then
        change_page(-1)
    end
    if key_pressed("PERIOD") or key_pressed("PAGEDOWN")
        or (settings.pad_button ~= pad_next_btn and settings.pad_mod ~= pad_next_btn and pad_pressed(pad_next_btn)) then
        change_page(1)
    end
    local n = page_slots()
    for i = 1, math.min(n, SLOTS) do
        if key_pressed(tostring(i)) then
            select_slot(i)
        end
    end
    if key_pressed("0") then
        select_slot(nil)
    end
    -- Precision 1:1 raw-mouse virtual radial cursor (clamped to R=150 px ring, 18 px deadzone,
    -- ±3.5 deg wedge-border hysteresis, zero virtual right-stick jitter).
    if vx.m_dx ~= 0 or vx.m_dy ~= 0 then
        local engage = vx.m_active or vx.wheel_src == "kb" or (math.abs(vx.m_dx) + math.abs(vx.m_dy)) >= 6
        local dx_m, dy_m = vx.m_dx, vx.m_dy
        vx.m_dx = 0
        vx.m_dy = 0
        if engage then
            vx.m_active = true
            vx.m_x += dx_m * 0.50
            vx.m_y += dy_m * 0.50
            local r = math.sqrt(vx.m_x * vx.m_x + vx.m_y * vx.m_y)
            if r > 150.0 then
                local sc_r = 150.0 / r
                vx.m_x *= sc_r
                vx.m_y *= sc_r
                r = 150.0
            end
            if r < 14.0 then
                select_slot(nil)
            elseif r >= 18.0 and n > 0 then
                local a = math.atan2(vx.m_x, -vx.m_y) -- 0 at top, clockwise
                if a < 0 then
                    a += 2 * math.pi
                end
                local step_a = 2 * math.pi / SLOTS
                local slot = math.floor((a + step_a * 0.5) / step_a) % SLOTS + 1
                if ui.slot and slot ~= ui.slot then
                    local cur_c = (ui.slot - 1) * step_a
                    local diff = ((a - cur_c + math.pi) % (2 * math.pi)) - math.pi
                    if math.abs(diff) <= step_a * 0.5 + math.rad(3.5) then
                        slot = ui.slot
                    end
                end
                if slot <= n then
                    select_slot(slot)
                else
                    select_slot(nil)
                end
            end
        end
    end
    -- Only read analog right-stick when opened from pad and mouse cursor hasn't taken over,
    -- so larp's mouse-to-right-stick emulation never fights the raw mouse cursor.
    if not vx.m_active and vx.wheel_src ~= "kb" then
        local rx, ry = pad_axis("RX"), pad_axis("RY")
        if rx * rx + ry * ry > 0.36 and n > 0 then
            local a = math.atan2(rx, ry) -- 0 at the top, clockwise
            if a < 0 then
                a += 2 * math.pi
            end
            local slot = math.floor((a + math.pi / SLOTS) / (2 * math.pi / SLOTS)) % SLOTS + 1
            if slot <= n then
                select_slot(slot)
            end
        end
    end
end

-- "forward" (W, or the left stick) and "other" moves (A, S, D, SPACE)
local function move_keys(): (boolean, boolean, boolean)
    local fwd = key_down("W")
    local other = key_down("A") or key_down("S") or key_down("D")
    local jump = key_down("SPACE")
    local lx, ly = pad_axis("LX"), pad_axis("LY")
    if lx * lx + ly * ly > 0.04 then
        fwd = true -- the stick walks the way it points, like Fortnite
    end
    return fwd, other, jump
end

local move_t = 0.0
local still_t = 0.0
local walk_asked = false    -- a walk job is queued or done (the worker owns `walking`)

local function ask_stop(step: number)
    move_t += step
    if move_t > 0.12 then
        move_t = 0
        enqueue({ kind = "stop", everyone = false })
    end
end

vise.on_tick(function(dt: number)
    local step = if dt > 0 and dt < 0.5 then dt else 1 / 60

    -- Stutter diagnostics: this handler never waits, so dt is the frame interval. A long frame is
    -- logged with what the mod was doing, to tell a Party Mode hitch from a game / emulator one
    -- (VODKA itself logs only frames >= 65 ms in launcher.log, "hitch: frame interval").
    -- Only stalls of the game thread show here (where VISE scripts, plugin events and the pose pass run):
    -- a slow present on VODKA's side (shader translation "thin_wait", Reflex) leaves dt at ~33 ms.
    vx.uptime = (vx.uptime or 0) + step
    if dt >= 0.045 and dt < 3.0 and vx.uptime > 45 and not is_game_paused()
        and vx.uptime - (vx.hitch_logged_at or -10) > 1.0 then
        vx.hitch_logged_at = vx.uptime
        local work = vx.heavy_work or "-"
        local ago = sync_clock - (vx.heavy_at or -99)
        vise.log(TAG .. string.format(
            "hitch %.0f ms at t=%.1f s: emote %s (started %.2f s ago), wheel %s, party %s, %d NPC(s), last heavy work %s %.2f s ago",
            dt * 1000, vx.uptime, if current then tostring(current.id) else "-", vx.uptime - (vx.play_at or -99),
            if ui.wheel_open then "open" else "closed", if sync_on then "on" else "off", #guest_list, work, ago))
    end

    if ui.toast_t > 0 then
        ui.toast_t -= step
    end
    local block_reason: string? = if vx.shop_ui_open == true then "shop_ui" else nil
    if not block_reason and vise.native.available() then
        local ped = player_ped()
        if not settings.wheel_in_vehicle and ped and in_vehicle(ped, true) then
            block_reason = "in_vehicle"
        else
            -- Walking freely inside a shop (vx.in_shop == true) is allowed; block only when
            -- browsing/buying at a counter/barber/rack (shop UI, scripted/hint cam, scripted action,
            -- item interaction, or scenario). NOTE: PLAYER::IS_PLAYER_CONTROL_ON(id) in 1.0.2.1 is
            -- misnamed (really "is standalone interaction prompt id valid") and MUST NOT be called here!
            if settings.block_scripted_cam or vx.in_shop then
                local ok_gc, gc = call("CAMERA::IS_GAMEPLAY_CAM_RENDERING", "->b")
                if ok_gc and gc == false then
                    block_reason = "no_gameplay_cam"
                end
                if not block_reason then
                    local ok_ic, ic = call("CAMERA::IS_INTERPOLATING_TO_SCRIPT_CAMS", "->b")
                    if ok_ic and ic == true then
                        block_reason = "interp_script_cam"
                    end
                end
                if not block_reason then
                    local ok_gh, gh = call("CAMERA::IS_GAMEPLAY_HINT_ACTIVE", "->b")
                    if ok_gh and gh == true then
                        block_reason = "gameplay_hint"
                    end
                end
                if not block_reason and settings.block_scripted_cam then
                    local ok_cs, cs = call("ANIMSCENE::_IS_CUTSCENE_PLAYING", "->b")
                    if ok_cs and cs == true then
                        block_reason = "cutscene"
                    end
                end
            end
            if not block_reason and ped then
                local ok_sa, sa = call("TASK::_IS_IN_SCRIPTED_ACTION", "h->b", ped)
                if ok_sa and sa == true then
                    block_reason = "scripted_action"
                end
            end
            if not block_reason and ped then
                local ok_ii, ii = call("ENTITY::_IS_ENTITY_IN_ITEM_INTERACTION", "h->b", ped)
                if ok_ii and ii == true then
                    block_reason = "item_interaction"
                end
            end
            if not block_reason and ped and (current == nil or current_posed) then
                if is_in_scenario(ped) then
                    block_reason = "scenario"
                end
            end
            if not block_reason and ped then
                local ok_ph, ph = call("MOBILE::_IS_PED_MOBILE_PHONE_ACTIVE", "h->b", ped)
                if ok_ph and ph == true then
                    block_reason = "mobile_phone"
                end
            end
            if not block_reason then
                local ok_pp, pp = call("PLAYER::IS_PLAYER_PLAYING", "i32->b", 0)
                if ok_pp and pp == false then
                    block_reason = "not_playing"
                end
            end
        end
    end
    local wheel_blocked_ctx = block_reason ~= nil

    if block_grace_t > 0 or vx.wheel_release_wait then
        if wheel_blocked_ctx then
            block_grace_t = 0
            if vx.wheel_release_wait then
                vx.wheel_release_wait = false
                pcall(vise.events.emit, "vi_emotes:pose", { cmd = "wheel_lock", hold = "0" })
            end
            vx.set_weapon_wheel_lock(false)
        else
            if block_grace_t > 0 then
                block_grace_t = math.max(0, block_grace_t - step)
            end
            if not ui.wheel_open then
                block_wheel_controls()
                local any_held = pad_down("LB") or pad_down("RB") or pad_down("LT") or pad_down("RT")
                    or pad_down("B") or pad_down("X") or pad_down("Y")
                    or pad_down(settings.pad_button)
                    or (settings.pad_mod ~= "" and pad_down(settings.pad_mod))
                    or vx.still_held() -- also A, both sticks pushed in, the right stick and the mouse buttons
                if vx.wheel_release_wait and block_grace_t <= 0 and not any_held then
                    vx.wheel_release_wait = false
                    pcall(vise.events.emit, "vi_emotes:pose", { cmd = "wheel_lock", hold = "0" })
                    vx.set_weapon_wheel_lock(false)
                end
            end
        end
    elseif not ui.wheel_open and vx.wpn_lock_ped then
        vx.set_weapon_wheel_lock(false)
    end

    if bridge then
        bridge:poll()
        sync_t += step
        if sync_t >= 0.25 and bridge:is_dirty() then
            sync_t = 0
            bridge:sync(false)
        end
    end

    -- Ignore gameplay keys/pad while the game is paused or right after closing the Pause Menu
    -- so pressing B/Circle/ESC or navigating with WASD/stick never cancels the emote or jams the wheel.
    if dt > 0.35 then
        resume_grace_t = math.max(resume_grace_t, 0.25)
    end
    if is_game_paused() then
        if ui.wheel_open then
            open_wheel(false)
        end
        if rebind_mode ~= nil or vx.rebind_release_t > 0 then
            rebind_mode = nil
            vx.rebind_wait_release = false
            vx.rebind_first = nil
            vx.rebind_release_t = 0.0
            pcall(vise.events.emit, "vi_emotes:pose", { cmd = "wheel_lock", hold = "0" })
            vx.set_weapon_wheel_lock(false)
            refresh_bind_labels()
        end
        hold_down = false
        hold_t = 0
        move_t = 0
        still_t = 0
        resume_grace_t = 0.25
        return
    end
    if resume_grace_t > 0 then
        resume_grace_t -= step
        hold_down = false
        hold_t = 0
        move_t = 0
        still_t = 0
        return
    end

    if rebind_mode ~= nil then
        if ui.wheel_open then
            open_wheel(false)
        end
        hold_down = false
        hold_t = 0
        -- Freeze vise-menu / other mods and gameplay actions so Cross/Circle/D-Pad/Enter
        -- never re-click the menu item or make the character sprint/jump while binding.
        pcall(vise.events.emit, "vi_emotes:pose", { cmd = "wheel_lock", hold = "1" })
        block_wheel_controls()
        rebind_t -= step
        if rebind_arm_t > 0 then
            rebind_arm_t -= step
        elseif key_pressed("ESC") or rebind_t <= 0 then
            vx.finish_rebind(0.25)
            toast("Keybind change cancelled")
        elseif key_pressed("BACKSPACE") then
            if rebind_mode == "kb" then
                settings[vx.rbk.k] = DEFAULTS[vx.rbk.k]
                if settings[vx.rbk.km] == settings[vx.rbk.k] then
                    settings[vx.rbk.km] = ""
                end
                toast(vx.rbk.kname .. " key reset to " .. vx.rb_kstr())
            elseif rebind_mode == "kb_mod" then
                settings[vx.rbk.km] = ""
                toast(vx.rbk.kname .. " combo cleared (single key: " .. settings[vx.rbk.k] .. ")")
            elseif rebind_mode == "pad" then
                settings[vx.rbk.p] = DEFAULTS[vx.rbk.p]
                settings[vx.rbk.pm] = DEFAULTS[vx.rbk.pm]
                toast(vx.rbk.pname .. " button reset to " .. vx.rb_pstr())
            else
                settings[vx.rbk.pm] = ""
                toast(vx.rbk.pname .. " combo cleared (single button: " .. (PAD_BTN_LABELS[settings[vx.rbk.p]] or settings[vx.rbk.p]) .. ")")
            end
            save_settings()
            vx.finish_rebind(0.35)
        elseif vx.rebind_wait_release then
            -- Wait until the menu-confirm press (Cross / Enter) is released before capturing
            vx.rebind_wait_t += step
            local still_down = false
            if rebind_mode == "pad" or rebind_mode == "pad_mod" then
                for _, btn in ipairs(REBIND_PAD_BTNS) do
                    if pad_down(btn) then
                        still_down = true
                        break
                    end
                end
            else
                still_down = key_down("ENTER") or key_down("SPACE")
            end
            if not still_down or vx.rebind_wait_t >= 0.85 then
                vx.rebind_wait_release = false
                vx.rebind_wait_t = 0.0
            end
        elseif rebind_mode == "kb" then
            local held_keys = {}
            for _, k in ipairs(REBIND_KB_KEYS) do
                if key_down(k) then
                    table.insert(held_keys, k)
                end
            end
            if #held_keys >= 2 then
                local k1 = if vx.rebind_first then vx.rebind_first else held_keys[1]
                local k2 = held_keys[2]
                for _, k in ipairs(held_keys) do
                    if k ~= k1 then
                        k2 = k
                        break
                    end
                end
                settings[vx.rbk.km] = k1
                settings[vx.rbk.k] = k2
                save_settings()
                vise.log(TAG .. `rebind kb combo: {k1} + {k2}`)
                vx.finish_rebind(0.35)
                toast(vx.rbk.kname .. " combo set to: " .. vx.rb_kstr())
            elseif #held_keys == 1 then
                local k = held_keys[1]
                if vx.rebind_first == nil then
                    vx.rebind_first = k
                    vx.rebind_hold_t = 0.0
                elseif vx.rebind_first == k then
                    vx.rebind_hold_t += step
                    if vx.rebind_hold_t >= 1.5 then
                        settings[vx.rbk.k] = k
                        settings[vx.rbk.km] = ""
                        save_settings()
                        vise.log(TAG .. `rebind kb single: {k}`)
                        vx.finish_rebind(0.35)
                        toast(vx.rbk.kname .. " key set to: " .. vx.rb_kstr())
                    end
                else
                    settings[vx.rbk.km] = vx.rebind_first
                    settings[vx.rbk.k] = k
                    save_settings()
                    vise.log(TAG .. `rebind kb combo: {vx.rebind_first} + {k}`)
                    vx.finish_rebind(0.35)
                    toast(vx.rbk.kname .. " combo set to: " .. vx.rb_kstr())
                end
            elseif vx.rebind_first ~= nil then
                local k = vx.rebind_first
                settings[vx.rbk.k] = k
                settings[vx.rbk.km] = ""
                save_settings()
                vise.log(TAG .. `rebind kb single: {k}`)
                vx.finish_rebind(0.35)
                toast(vx.rbk.kname .. " key set to: " .. vx.rb_kstr())
            end
        elseif rebind_mode == "kb_mod" then
            for _, k in ipairs(REBIND_KB_KEYS) do
                if key_pressed(k) then
                    if k == settings[vx.rbk.k] then
                        toast("Combo key must be different from " .. settings[vx.rbk.k])
                    else
                        settings[vx.rbk.km] = k
                        save_settings()
                        vise.log(TAG .. `rebind kb_mod: {k}`)
                        vx.finish_rebind(0.35)
                        toast(vx.rbk.kname .. " combo set to: " .. vx.rb_kstr())
                    end
                    break
                end
            end
        elseif rebind_mode == "pad" then
            local held_btns = {}
            for _, btn in ipairs(REBIND_PAD_BTNS) do
                if pad_down(btn) then
                    table.insert(held_btns, btn)
                end
            end
            if #held_btns >= 2 then
                local b1 = if vx.rebind_first then vx.rebind_first else held_btns[1]
                local b2 = held_btns[2]
                for _, btn in ipairs(held_btns) do
                    if btn ~= b1 then
                        b2 = btn
                        break
                    end
                end
                settings[vx.rbk.pm] = b1
                settings[vx.rbk.p] = b2
                save_settings()
                vise.log(TAG .. `rebind pad combo: {b1} + {b2}`)
                vx.finish_rebind(0.45)
                toast(vx.rbk.pname .. " combo set to: " .. vx.rb_pstr())
            elseif #held_btns == 1 then
                local btn = held_btns[1]
                if vx.rebind_first == nil then
                    vx.rebind_first = btn
                    vx.rebind_hold_t = 0.0
                elseif vx.rebind_first == btn then
                    vx.rebind_hold_t += step
                    if vx.rebind_hold_t >= 1.5 then
                        settings[vx.rbk.p] = btn
                        settings[vx.rbk.pm] = ""
                        save_settings()
                        vise.log(TAG .. `rebind pad single: {btn}`)
                        vx.finish_rebind(0.40)
                        toast(vx.rbk.pname .. " bind set to: " .. vx.rb_pstr())
                    end
                else
                    settings[vx.rbk.pm] = vx.rebind_first
                    settings[vx.rbk.p] = btn
                    save_settings()
                    vise.log(TAG .. `rebind pad combo: {vx.rebind_first} + {btn}`)
                    vx.finish_rebind(0.45)
                    toast(vx.rbk.pname .. " combo set to: " .. vx.rb_pstr())
                end
            elseif vx.rebind_first ~= nil then
                local btn = vx.rebind_first
                settings[vx.rbk.p] = btn
                settings[vx.rbk.pm] = ""
                save_settings()
                vise.log(TAG .. `rebind pad single: {btn}`)
                vx.finish_rebind(0.40)
                toast(vx.rbk.pname .. " bind set to: " .. vx.rb_pstr())
            end
        elseif rebind_mode == "pad_mod" then
            for _, btn in ipairs(REBIND_PAD_BTNS) do
                if pad_down(btn) then
                    if btn == settings[vx.rbk.p] then
                        toast("Combo button must be different from " .. (PAD_BTN_LABELS[settings[vx.rbk.p]] or settings[vx.rbk.p]))
                        vx.rebind_wait_release = true
                        vx.rebind_wait_t = 0.0
                    else
                        settings[vx.rbk.pm] = btn
                        save_settings()
                        vise.log(TAG .. `rebind pad_mod: {btn}`)
                        vx.finish_rebind(0.40)
                        toast(vx.rbk.pname .. " combo set to: " .. vx.rb_pstr())
                    end
                    break
                end
            end
        end
        return
    end
    if vx.rebind_release_t > 0 then
        vx.rebind_release_t -= step
        hold_down = false
        hold_t = 0
        block_wheel_controls()
        local any_down = key_down("ENTER") or key_down("ESC") or key_down("BACKSPACE")
        if not any_down then
            for _, btn in ipairs(REBIND_PAD_BTNS) do
                if pad_down(btn) then
                    any_down = true
                    break
                end
            end
        end
        if not any_down or vx.rebind_release_t <= 0 then
            vx.rebind_release_t = 0.0
            pcall(vise.events.emit, "vi_emotes:pose", { cmd = "wheel_lock", hold = "0" })
            vx.set_weapon_wheel_lock(false)
        end
        return
    end
    if rebind_cooldown_t > 0 then
        rebind_cooldown_t -= step
        hold_down = false
        hold_t = 0
        return
    end

    -- quick Party Mode: Y / the Party key while an emote plays (or Party Mode is on), wheel closed
    local qp_y = not ui.wheel_open and settings.pad_button ~= "Y" and settings.pad_mod ~= "Y" and pad_down("Y")
    local qp_edge = qp_y and not vx.qp_y_prev
    vx.qp_y_prev = qp_y
    if not ui.wheel_open and settings.quick_party and (current ~= nil or sync_on or #guest_list > 0) then
        if (settings.wheel_key ~= settings.sync_key and key_pressed(settings.sync_key)) or qp_edge then
            enqueue({ kind = "sync" })
        end
    end
    -- Conga Line key / combo (its 1st key held, then the 2nd): in the wheel, and with the wheel closed when
    -- conga_anywhere is on. One edge per press, from the held state (works for pad and KB alike)
    local ck, ckm, cp, cpm = settings.conga_key, settings.conga_key_mod, settings.conga_pad, settings.conga_pad_mod
    local kb_ok = ck ~= settings.wheel_key and ck ~= settings.wheel_key_mod and key_down(ck) and (ckm == "" or key_down(ckm))
    local pad_ok = cp ~= settings.pad_button and cp ~= settings.pad_mod and pad_down(cp) and (cpm == "" or pad_down(cpm))
    local conga_down = kb_ok or pad_ok
    if conga_down and not vx.conga_prev and (ui.wheel_open or (settings.conga_anywhere and (current ~= nil or vx.conga_emote))) then
        enqueue({ kind = "conga" })
    end
    vx.conga_prev = conga_down

    if wheel_blocked_ctx then
        if ui.wheel_open then
            open_wheel(false)
            block_grace_t = 0
            vx.wait_release = false
        end
        if vx.wheel_release_wait then
            vx.wheel_release_wait = false
            pcall(vise.events.emit, "vi_emotes:pose", { cmd = "wheel_lock", hold = "0" })
        end
        vx.set_weapon_wheel_lock(false)
        local kb_blk = key_down(settings.wheel_key) and (settings.wheel_key_mod == "" or key_down(settings.wheel_key_mod))
        local pad_blk = pad_down(settings.pad_button) and (settings.pad_mod == "" or pad_down(settings.pad_mod))
        local down_blk = kb_blk or pad_blk
        if down_blk and vx.last_blk_log ~= block_reason then
            vx.last_blk_log = block_reason
            vise.log(TAG .. "wheel blocked: " .. tostring(block_reason))
        elseif not down_blk then
            vx.last_blk_log = nil
        end
        hold_down = false
        hold_t = 0
        wheel_cancelled = false
    else
        vx.last_blk_log = nil
        -- To OPEN: require both primary + optional combo modifier.
        -- Once ARMED/OPEN: holding EITHER button of a combo keeps the wheel active (e.g. press
        -- D-Pad Left + R3 together, then release R3 immediately to aim the Right Stick while still
        -- holding D-Pad Left — or vice versa).
        local kb_keep = ui.wheel_open or (hold_down and vx.wheel_src == "kb" and not wheel_cancelled)
        local pad_keep = ui.wheel_open or (hold_down and vx.wheel_src == "pad" and not wheel_cancelled)
        local kb_down = if kb_keep then
            key_down(settings.wheel_key) or (settings.wheel_key_mod ~= "" and key_down(settings.wheel_key_mod))
        else
            key_down(settings.wheel_key) and (settings.wheel_key_mod == "" or key_down(settings.wheel_key_mod))
        local pad_d = if pad_keep then
            pad_down(settings.pad_button) or (settings.pad_mod ~= "" and pad_down(settings.pad_mod))
        else
            pad_down(settings.pad_button) and (settings.pad_mod == "" or pad_down(settings.pad_mod))
        local down = kb_down or pad_d
        if ui.wheel_open and vx.wheel_toggle then
            -- Fortnite tap-to-toggle mode on KB+Mouse: wheel stays open after tapping the wheel key;
            -- move mouse + Left Click to play, Right Click / ESC to cancel, or press wheel key again.
            if down and not hold_down then
                hold_down = true
                local page = pages[ui.page]
                local emote = if page and ui.slot then page.emotes[ui.slot] else nil
                open_wheel(false)
                wheel_cancelled = true
                if emote then
                    walk_asked = false
                    enqueue({ kind = "play", emote = emote })
                end
            else
                if not down then
                    hold_down = false
                end
                wheel_input()
            end
        elseif down then
            vx.pad_rel_t = 0
            if not hold_down then
                hold_down = true
                hold_t = 0
                vx.wheel_src = if kb_down then "kb" else "pad"
                -- When using single-button pad mode, do not hijack L1+Left (VISE Menu) / R1+Left (Kerosene) combos
                local pad_combo = settings.pad_mod == "" and settings.pad_button ~= "LB" and settings.pad_button ~= "RB"
                    and pad_down(settings.pad_button) and (pad_down("LB") or pad_down("RB"))
                wheel_cancelled = pad_combo
            end
            hold_t += step
            if not ui.wheel_open and not wheel_cancelled then
                local has_combo = (kb_down and settings.wheel_key_mod ~= "") or (pad_d and settings.pad_mod ~= "")
                if settings.pad_mod == "" and settings.pad_button ~= "LB" and settings.pad_button ~= "RB"
                    and pad_down(settings.pad_button) and (pad_down("LB") or pad_down("RB")) then
                    wheel_cancelled = true
                elseif has_combo or (kb_down and not settings.quick_tap) or hold_t >= HOLD_OPEN_S then
                    -- Any 2-button combo (and KB with quick_tap=false) opens immediately (0ms)
                    -- so releasing either button right after pressing both keeps the wheel active.
                    open_wheel(true)
                    ui.slot = nil
                end
            end
            if ui.wheel_open then
                wheel_input()
                block_wheel_controls() -- also on the tick a button closes the wheel
            end
        elseif hold_down then
            -- Fallback PAD:: debounce: when hw_pad_has is false (no SDL3/HID/XInput bridge),
            -- ignore brief 1-2 frame PAD:: dropouts so the wheel never flickers shut while held.
            if ui.wheel_open and vx.wheel_src == "pad" and not vx.hw_pad_has then
                vx.pad_rel_t = (vx.pad_rel_t or 0) + step
                if vx.pad_rel_t < 0.12 then
                    wheel_input()
                    return
                end
            end
            vx.pad_rel_t = 0
            hold_down = false
            if ui.wheel_open then
                if vx.wheel_src == "kb" and not settings.quick_tap and hold_t < 0.28 and ui.slot == nil then
                    -- Quick tap on KB wheel key: stay open in Fortnite mouse-cursor toggle mode
                    vx.wheel_toggle = true
                else
                    open_wheel(false)
                    local page = pages[ui.page]
                    local emote = if page and ui.slot then page.emotes[ui.slot] else nil
                    if emote then
                        walk_asked = false
                        enqueue({ kind = "play", emote = emote })
                    end
                end
            elseif not wheel_cancelled and hold_t < HOLD_OPEN_S and settings.quick_tap then
                if current then
                    enqueue({ kind = "stop", everyone = false })
                elseif last_emote then
                    walk_asked = false
                    enqueue({ kind = "play", emote = last_emote })
                end
            end
        end
    end

    if not current then
        walk_asked = false
    elseif not ui.wheel_open and current.id == "mikumikubeam" then
        -- Local change (2026-12-20, player's request), Miku Miku Beam only: its turn is unreliable
        -- while walking, so no walking, movement is held still, and only jump ends it.
        local jump = key_down("SPACE")
        if not jump and vise.native.available() then
            local ok, down = call("PAD::IS_CONTROL_PRESSED", "i32,u32->b", 0, 0xD9D0E1C0) -- the game's jump
            jump = ok and down == true
        end
        if jump then
            move_t = 0.12 -- a quick tap is enough
            ask_stop(step)
        else
            move_t = 0
        end
        if walk_asked then
            walk_asked = false
            enqueue({ kind = "walk", on = false })
        end
        if vise.native.available() then
            for _, h in ipairs(vx.move_block) do
                call("PAD::DISABLE_CONTROL_ACTION", "i32,u32,b->", 0, h, false)
            end
            call("PAD::DISABLE_CONTROL_ACTION", "i32,u32,b->", 0, 0x8FFC75D6, false) -- sprint
            -- Local change (2026-12-20, ported from the MW3 version): the left stick aims the beam. She turns to face
            -- where the stick points, any way round from the camera's view (down = towards the camera), at 150 degrees a
            -- second, and keeps that facing when it is let go. GTA VI's headings and camera angles are in RADIANS.
            local lx, ly = pad_axis("LX"), pad_axis("LY")
            local me = player_ped()
            if me and lx * lx + ly * ly > 0.09 then
                local okr, _, _, cz = call("CAMERA::GET_FINAL_RENDERED_CAM_ROT", "i32->v3", 2)
                if okr and type(cz) == "number" then
                    local from = vx.heading_lock or heading(me)
                    local turn = math.pi * 2
                    local d = (cz + math.atan2(-lx, ly) - from + math.pi) % turn - math.pi
                    local most = math.rad(150) * step
                    vx.heading_lock = (from + math.clamp(d, -most, most) + math.pi) % turn - math.pi
                    vx.heading_ped = me
                    call("ENTITY::SET_ENTITY_HEADING", "h,f32->", me, vx.heading_lock)
                end
            end
        end
    elseif not ui.wheel_open then
        local fwd, other, jump = move_keys()
        local can_walk = current.walk and current_posed
        if jump then
            ask_stop(step)
        elseif other and (not can_walk or current.forward_only) then
            ask_stop(step)
        elseif fwd and not can_walk and settings.cancel_on_move then
            ask_stop(step)
        elseif (fwd or other) and can_walk then
            move_t = 0
            still_t = 0
            if not walk_asked then
                walk_asked = true
                enqueue({ kind = "walk", on = true })
            end
        else
            move_t = 0
            if walk_asked then
                still_t += step
                if still_t > 0.07 then
                    still_t = 0
                    walk_asked = false
                    enqueue({ kind = "walk", on = false })
                end
            end
        end
    end
end)

-- ---------------------------------------------------------------------------
-- Worker tick (runs natives, may wait)
-- ---------------------------------------------------------------------------

-- Dedicated non-yielding music tick (script thread only):
-- When vi-emotes-pose.asi v1.0.4+ is loaded, its OS-level pause watcher reads GTA VI's live
-- engine & audio pause flags directly so BOTH XAudio2 music and animations freeze instantly even
-- while the game's script VM is suspended during the Pause Menu.
vise.on_tick(function(dt: number)
    if not vise.native.available() then
        return
    end
    if not pose.ready then
        local ok_pf, pf = call("MISC::_GET_PAUSE_STATE_FLAGS", "->i32")
        local ok_ft, ft = call("MISC::GET_FRAME_TIME", "->f32")
        local paused_now = (ok_pf and type(pf) == "number" and pf ~= 0)
            or (ok_ft and type(ft) == "number" and ft <= 0.0001)
        if paused_now ~= game_paused then
            set_pause_state(paused_now)
        end
    elseif game_paused then
        set_pause_state(false)
    end
    if not is_game_paused() then
        music_tick(player_ped(), if dt > 0 and dt < 0.5 then dt else 1 / 60)
    end
end)

local check_t = 0.0

vise.on_tick(function(dt: number)
    if not vise.native.available() then
        jobs = {}
        return
    end
    local step = if dt > 0 and dt < 0.5 then dt else 1 / 60
    -- REAL time since this handler last ran: a recruit pass (end of this handler) yields for many frames
    -- inside one run of the coroutine while dt covers one frame, so with a big party sync_clock /
    -- current_t crawled (a one-shot emote never ended for the NPCs: they stayed on its last frame)
    local okt, gt = call("MISC::GET_GAME_TIMER", "->i32")
    if okt and type(gt) == "number" then
        if vx.gt_prev and gt > vx.gt_prev then
            step = math.max(step, math.min(0.5, (gt - vx.gt_prev) / 1000))
        end
        vx.gt_prev = gt
    end

    -- ask the plugin whether it is there (it answers vi_emotes:pose_status "ready")
    if not pose.ready and pose.hellos < 10 then
        pose.hello_t -= step
        if pose.hello_t <= 0 then
            pose.hello_t = 2.0
            pose.hellos += 1
            pcall(vise.events.emit, "vi_emotes:pose", { cmd = "hello" })
            if pose.hellos == 10 then
                vise.log(TAG .. "vi-emotes-pose plugin not found: GTA dances instead of the RDR2 animations")
            end
        end
    end

    local processed = 0
    while #jobs > 0 do
        local job = table.remove(jobs, 1)
        -- one failing job must never stop this worker handler (VISE retires a handler on any
        -- runtime error, after which Y / wheel / reset would silently do nothing)
        vx.guarded("job " .. tostring(job.kind), function()
        if job.kind == "play" then
            do_play(job.emote)
        elseif job.kind == "stop" then
            do_stop(job.everyone == true)
        elseif job.kind == "reset" then
            do_reset()
        elseif job.kind == "sync" then
            do_sync()
        elseif job.kind == "conga" then
            vx.conga_toggle(player_ped(), sync_on or #guest_list > 0, end_sync, toast)
        elseif job.kind == "walk" then
            do_walk(job.on == true)
        elseif job.kind == "fallback" then
            do_fallback(job.ped, job.clip, job.reason)
        elseif job.kind == "time" then
            time_scale(job.scale)
        elseif job.kind == "music_off" then
            music_stop()
        elseif job.kind == "music_fallback" then
            local em = music.emote or current
            local p = player_ped()
            if em and p and not music.plugin then
                local x, y, z = coords(p)
                if x then
                    music_start(em, x, y :: number, z :: number)
                end
            end
        end
        end)
        processed += 1
        if processed % 40 == 0 and #jobs > 0 then
            yield_tick()
        end
    end

    local ped = player_ped()
    prop_tick(step)
    if is_game_paused() then
        vx.gt_prev = nil
        return
    end

    if vx.idle_cfg_ped and not (current and current_posed and ped == vx.idle_cfg_ped) then
        vx.idle_cfg_restore()
    end
    if (vx.rot_task_ped or vx.heading_lock) and not (current and current_posed) then
        -- emote over: drop the stand-still task (a GTA-dance emote replaced it already: keep that)
        vx.release_rotation(current == nil)
    end
    if next(vx.stale_pending) ~= nil then
        -- Diagnostics only: vi-emotes-pose re-arms stale NPC slots itself (1.0.23). Touching the
        -- transform / unfreezing did not help (tested), and PED::FORCE_PED_AI_AND_ANIMATION_UPDATE must
        -- NOT be used: it crashes the game on reduced-LOD peds (null anim component, write at +0xE5A).
        local px, py, pz = nil, nil, nil
        if ped then
            px, py, pz = coords(ped)
        end
        for h in pairs(vx.stale_pending) do
            local g = guests[h]
            if g and g.posed then
                vx.stale_stats.forced += 1
                if flag("ENTITY::IS_ENTITY_ON_SCREEN", h) then
                    vx.stale_stats.on_screen += 1
                end
                local gx, gy, gz = coords(h)
                if gx and px then
                    local dx, dy, dz = gx - px, (gy :: number) - (py :: number), (gz :: number) - (pz :: number)
                    local d = math.sqrt(dx * dx + dy * dy + dz * dz)
                    if d < 30 then
                        vx.stale_stats.near += 1
                    elseif d < 100 then
                        vx.stale_stats.mid += 1
                    else
                        vx.stale_stats.far += 1
                    end
                end
            end
        end
        table.clear(vx.stale_pending)
    end
    if sync_on or #guest_list > 0 then
        vx.guest_diag_t += step
        if vx.guest_diag_t >= 5.0 then
            vx.guest_diag_t = 0
            local posed, gta, retry = 0, 0, 0
            for _, gh in ipairs(guest_list) do
                local gs = guests[gh]
                if gs then
                    if gs.posed then
                        posed += 1
                    else
                        gta += 1
                    end
                    if gs.retry_pose then
                        retry += 1
                    end
                end
            end
            local fbs = ""
            for k, v in pairs(vx.fallback_counts) do
                fbs ..= ` {k}={v}`
            end
            table.clear(vx.fallback_counts)
            if fbs == "" then
                fbs = " none"
            end
            vise.log(TAG .. `guests {#guest_list}: custom pose {posed}, gta dance {gta} (retry {retry}); fallbacks last 5 s:{fbs}`)
            vise.log(TAG .. `frozen guests last 5 s: {vx.stale_stats.forced} (on screen {vx.stale_stats.on_screen}; <30 m {vx.stale_stats.near}, 30-100 m {vx.stale_stats.mid}, >100 m {vx.stale_stats.far})`)
            vx.stale_stats.forced, vx.stale_stats.on_screen, vx.stale_stats.near, vx.stale_stats.mid, vx.stale_stats.far = 0, 0, 0, 0, 0
        end
    end

    if current and vx.current_ped and ped and ped ~= vx.current_ped then
        -- Player switched character (e.g. Jason <-> Lucia) mid-emote: release the old ped cleanly
        do_stop(false)
    end
    if current and ped then
        current_t += step
        -- no phone while YOU dance (taking it out breaks the emote); Party Mode with you not dancing: current
        -- is nil, so the phone is free there
        call("PAD::DISABLE_CONTROL_ACTION", "i32,u32,b->", 0, 0x4CF871D0, false)
        if current_posed then
            set_ik_enabled(ped, false)
            vx.hold_idle_block(ped)
            vx.idle_cfg_hold(ped)
            local mv_fwd, mv_other = move_keys()
            if current.id == "mikumikubeam" then
                mv_fwd, mv_other = false, false -- Miku Miku Beam: facing stays locked (no walking)
            end
            vx.hold_rotation(ped, mv_fwd or mv_other)
        end
        if current.walk and current_posed then
            tick_walk(ped, current, walking)
        end
        vx.conga_tick()
        if vx.partner_emote and #vx.partner_list > 0 then
            vx.guarded("touch", vx.touch_tick, ped, step)
            if vx.group_moving or sync_clock < vx.group_settle_until then
                vx.guarded("group_move", vx.group_move_tick, ped, step)
            end
        end
        -- one-shot emotes (RDR2 mod: loops=0) end with their intro (or one pass of the loop)
        local one_shot = if current.intro_s > 0 then current.intro_s else current.loop_s
        if not current.loop and current.kind == "rdr" and current_t > one_shot + 0.1 and vx.group_waiting ~= current then
            do_stop(false)
        end
    end

    -- Party Mode + a one-shot emote (loops=0): it ends for the NPCs too. Before, do_stop(false) only
    -- stopped the player and the guests stayed in TASK_STAND_STILL on the clip's last frame for good.
    -- Party Mode itself (Y) stays on: the next emote gathers them again.
    local se = sync_emote
    if se and #guest_list > 0 and not se.loop and se.kind == "rdr" and not se.group then
        local se_len = if se.intro_s > 0 then se.intro_s else se.loop_s
        if sync_clock - (vx.sync_started or sync_clock) > se_len + 0.15 and current ~= se then
            local keep_on = sync_on
            local n = #guest_list
            end_sync(true)
            sync_on = keep_on
            if not current then
                music_stop()
            end
            vise.log(TAG .. `party: one-shot {se.id} over, {n} NPC(s) released`)
        end
    end

    if sync_emote and #guest_list > 0 then
        vx.guarded("fast_impact", vx.fast_guest_impact_check, ped)
    end

    check_t += step
    if check_t >= 0.15 then
        check_t = 0
        if current and ped then
            if current_posed then
                set_player_anim_lock(ped, true)
            end
            local hp = health(ped)
            local hurt = hp ~= nil and start_health ~= nil and hp < (start_health :: number)
                and current.id ~= "mikumikubeam" -- being hurt does not stop the beam, as in MW3
            if not can_emote(ped) or busy(ped) or hurt then
                -- got hit, fell, entered a car, started a fight...
                do_stop(false)
            end
        end
        if sync_emote and #guest_list > 0 then
            vx.guarded("watch_guests", watch_guests, ped)
        end
        if #vx.partner_list > 0 then
            vx.guarded("group_watch", vx.group_watch, ped)
        end
        if ped and vx.partner_emote then
            vx.guarded("group_fill", vx.group_fill, ped)
        end
        if ped and vx.group_waiting then
            vx.guarded("group_wait", vx.group_wait_tick, ped)
        end
    end
    sync_clock += step
    recruit_t += step
    if recruit_t >= RESCAN_INTERVAL then
        recruit_t = 0
        if ped and sync_emote and (current or sync_on or #guest_list > 0) then
            vx.guarded("recruit", recruit, ped) -- full-area rescan: newly spawned / arrived / unbusy NPCs join in sync
        end
    end
end)

-- ---------------------------------------------------------------------------
-- HUD
-- ---------------------------------------------------------------------------

local fonts = {}
for _, font in ipairs({ "vi_emotes/fortnite/Fortnite.ttf", "vi_emotes/font.ttf" }) do
    pcall(function()
        fonts.title = vise.ui.load_font(font, 34)
        fonts.label = vise.ui.load_font(font, 22)
        fonts.small = vise.ui.load_font(font, 18)
        fonts.badge = vise.ui.load_font(font, 13)
    end)
    if fonts.title then
        break
    end
end

local function with_font(f, fn)
    local pushed = false
    if f then
        local ok, r = pcall(vise.ui.push_font, f)
        pushed = ok and r == true
    end
    fn()
    if pushed then
        vise.ui.pop_font()
    end
end

local function text_centered(x: number, y: number, s: string, r: number, g: number, b: number, a: number)
    local w, h = vise.ui.measure_text(s)
    vise.ui.draw_text(x - w / 2 + 1.5, y - h / 2 + 1.5, s, 0, 0, 0, a * 0.7)
    vise.ui.draw_text(x - w / 2, y - h / 2, s, r, g, b, a)
end

-- splits a label into at most two lines that fit max_w
local function wrap2(s: string, max_w: number): { string }
    local w = vise.ui.measure_text(s)
    if w <= max_w then
        return { s }
    end
    local words = string.split(s, " ")
    local best = { s }
    for cut = 1, #words - 1 do
        local a = table.concat(words, " ", 1, cut)
        local b = table.concat(words, " ", cut + 1)
        local wa = vise.ui.measure_text(a)
        local wb = vise.ui.measure_text(b)
        if wa <= max_w and wb <= max_w then
            return { a, b }
        end
        best = { a, b }
    end
    return best
end

-- The RDR2 mod's wheel: 512 px images, hub radius ~100, icons on the ring at radius 178.
local function draw_emote_icon(emote, x, y, size, alpha)
    local region = if has_icons then ICON_ATLAS.icons[emote.id] else nil
    if region and vise.ui.push_clip_rect and vise.ui.pop_clip_rect then
        local scale = size / ICON_ATLAS.tile
        vise.ui.push_clip_rect(x, y, size, size)
        local drawn = vise.ui.draw_image(region[1], x - region[2] * scale, y - region[3] * scale,
            region[4] * scale, region[5] * scale, 1, 1, 1, alpha)
        vise.ui.pop_clip_rect()
        if drawn then return true end
    end
    return emote.icon ~= nil and vise.ui.draw_image(emote.icon, x, y, size, size, 1, 1, 1, alpha)
end

-- Official Fortnite wheel assets & animation state (grouped inside vx.fw to respect Luau's 200-local limit)
vx.fw = {
    dir = UI_DIR .. "fn/",
    fonts = {},
    open = false,
    open_t = 0.0,     -- 0..1 (Intro 0.250s / Outro 0.050s, exact Fortnite WidgetAnimation timings)
    seg_t = 1.0,      -- 0..1 (UpdateSegment 0.150s)
    page_t = 1.0,     -- 0..1 (TabNext/TabLast 0.150s)
    page_dir = 1,     -- +1 next (+30px -> 0), -1 prev (-30px -> 0)
    last_slot = nil,
    last_clock = 0.0,
    slot_a = { 0, 0, 0, 0, 0, 0, 0, 0 }, -- EntryActive per-slot blend 0..1 (0.150s)
}
function vx.fw.load_fonts()
    if vx.fw.fonts_done or (vx.fw.font_tries or 0) >= 3 then
        return
    end
    vx.fw.font_tries = (vx.fw.font_tries or 0) + 1
    pcall(function()
        local fd = vx.fw.dir .. "fonts/"
        vx.fw.fonts.title = vise.ui.load_font(fd .. "HeadingNow_86BoldItalic.otf", 38)
        vx.fw.fonts.title_sm = vise.ui.load_font(fd .. "HeadingNow_86BoldItalic.otf", 28)
        vx.fw.fonts.tab = vise.ui.load_font(fd .. "HeadingNow_76BoldItalic.otf", 22)
        vx.fw.fonts.sub = vise.ui.load_font(fd .. "HeadingNow_76BoldItalic.otf", 17)
        vx.fw.fonts.badge = vise.ui.load_font(fd .. "BurbankBigCondensed-Black.ttf", 15)
        vx.fw.fonts.key = vise.ui.load_font(fd .. "burbanksmall-bold.ttf", 14)
        vx.fw.fonts.hint = vise.ui.load_font(fd .. "burbanksmall-bold.ttf", 15)
        vx.fw.fonts.toast = vise.ui.load_font(fd .. "HeadingNow_76BoldItalic.otf", 22)
        -- center tag under the emote name (TRAVERSAL / LOOPING / GROUP...): bigger than the ring badges
        vx.fw.fonts.tag = vise.ui.load_font(fd .. "BurbankBigCondensed-Black.ttf", 23)
    end)
    if vx.fw.fonts.title ~= nil then
        vx.fw.fonts_done = true
    end
end

function vx.fw.ease_out(t: number): number
    local u = 1.0 - math.clamp(t, 0.0, 1.0)
    return 1.0 - u * u * u
end

function vx.fw.ease_out_back(t: number): number
    local x = math.clamp(t, 0.0, 1.0)
    local c1 = 1.45
    local c3 = c1 + 1.0
    local u = x - 1.0
    return 1.0 + c3 * u * u * u + c1 * u * u
end

function vx.fw.on_open(is_open: boolean)
    vx.fw.open = is_open
    vx.fw.last_clock = sync_clock
    if is_open then
        vx.fw.last_slot = ui.slot
        vx.fw.seg_t = 0.0
        vx.fw.page_t = 1.0
        for i = 1, SLOTS do
            vx.fw.slot_a[i] = if ui.slot == i then 1.0 else 0.0
        end
    end
end

function vx.fw.on_page(delta: number)
    vx.fw.page_t = 0.0
    vx.fw.page_dir = if delta >= 0 then 1 else -1
    vx.fw.seg_t = 0.0
end

function vx.fw.tick_anim(): number
    local now = sync_clock
    local dt = math.clamp(now - vx.fw.last_clock, 0.0, 0.05)
    if dt <= 0.0 then
        dt = 1.0 / 60.0
    end
    vx.fw.last_clock = now
    if ui.wheel_open then
        vx.fw.open_t = math.min(1.0, vx.fw.open_t + dt / 0.25)   -- Intro: 0.250s (WBP_EmotePicker_Screen)
    else
        vx.fw.open_t = math.max(0.0, vx.fw.open_t - dt / 0.05)   -- Outro: 0.050s (WBP_EmotePicker_Screen)
    end
    if ui.slot ~= vx.fw.last_slot then
        vx.fw.last_slot = ui.slot
        vx.fw.seg_t = 0.0                                         -- UpdateSegment: 0.150s
    else
        vx.fw.seg_t = math.min(1.0, vx.fw.seg_t + dt / 0.15)
    end
    vx.fw.page_t = math.min(1.0, vx.fw.page_t + dt / 0.15)        -- TabNext/TabLast: 0.150s
    for i = 1, SLOTS do
        local target = if ui.slot == i then 1.0 else 0.0
        local cur = vx.fw.slot_a[i]
        if cur < target then
            vx.fw.slot_a[i] = math.min(target, cur + dt / 0.15)   -- EntryActive: 0.150s
        elseif cur > target then
            vx.fw.slot_a[i] = math.max(target, cur - dt / 0.12)
        end
    end
    return vx.fw.open_t
end

function vx.fw.pill(x: number, y: number, label: string, bg_r: number, bg_g: number, bg_b: number, bg_a: number, fg_r: number, fg_g: number, fg_b: number, fg_a: number, pad_x: number, pad_y: number, rnd: number, outline_a: number?)
    local tw, th = vise.ui.measure_text(label)
    local pw, ph = tw + pad_x * 2, th + pad_y * 2
    vise.ui.draw_rect(x - pw / 2, y - ph / 2, pw, ph, bg_r, bg_g, bg_b, bg_a, rnd)
    if outline_a and outline_a > 0.01 then
        vise.ui.draw_rect_outline(x - pw / 2, y - ph / 2, pw, ph, 1, 1, 1, outline_a, rnd, 1.2)
    end
    vise.ui.draw_text(x - tw / 2, y - th / 2, label, fg_r, fg_g, fg_b, fg_a)
    return pw, ph
end

function vx.fw.draw_classic(vw: number, vh: number)
    local size = math.min(vw, vh) * 0.62
    local scale = size / 512
    local cx, cy = vw / 2, vh / 2
    local x0, y0 = cx - size / 2, cy - size / 2
    local page = pages[ui.page]

    vise.ui.draw_rect(0, 0, vw, vh, 0, 0, 0, 0.25)
    if not vise.ui.draw_image(RDR_DIR .. "wheel_bg.png", x0, y0, size, size, 1, 1, 1, 0.96) then
        vise.ui.draw_rect(x0, y0, size, size, 0.15, 0.16, 0.24, 0.92, size / 2)
    end
    if ui.slot then
        vise.ui.draw_image(RDR_DIR .. `wheel_sel{ui.slot - 1}.png`, x0, y0, size, size, 1, 1, 1, 1)
    end

    local icon = 104 * scale
    local ring = 178 * scale
    if page then
        for i = 1, SLOTS do
            local emote = page.emotes[i]
            if emote then
                local a = (i - 1) * (2 * math.pi / SLOTS)
                local x = cx + math.sin(a) * ring
                local y = cy - math.cos(a) * ring
                local sel = ui.slot == i
                local s = if sel then icon * 1.12 else icon
                local alpha = if sel then 1 else 0.72
                local drawn = draw_emote_icon(emote, x - s / 2, y - s / 2, s, alpha)
                if not drawn then
                    with_font(fonts.small, function()
                        local lines = wrap2(string.upper(emote.label), 120 * scale)
                        local _, lh = vise.ui.measure_text("A")
                        for k, line in ipairs(lines) do
                            text_centered(x, y + (k - (#lines + 1) / 2) * lh * 1.05, line, 1, 1, 1, alpha)
                        end
                    end)
                end
                if emote.walk then
                    with_font(fonts.small, function()
                        text_centered(x + s * 0.42, y + s * 0.40, "W", 1, 0.85, 0.3, alpha)
                    end)
                end
                if emote.group then
                    with_font(fonts.small, function()
                        text_centered(x - s * 0.40, y + s * 0.40, `{#emote.group + 1}P`, 0.45, 0.85, 1.0, alpha)
                    end)
                end
                if emote.is_experimental then
                    with_font(fonts.badge or fonts.small, function()
                        vx.fw.pill(x, y - s * 0.46, "EXP", 1.0, 0.45, 0.14, alpha * 0.96, 0.06, 0.07, 0.12, alpha, 5 * scale, 2 * scale, 4 * scale)
                    end)
                elseif emote.is_new then
                    with_font(fonts.badge or fonts.small, function()
                        vx.fw.pill(x, y - s * 0.46, "NEW", 1.0, 0.84, 0.12, alpha * 0.96, 0.06, 0.07, 0.12, alpha, 5 * scale, 2 * scale, 4 * scale)
                    end)
                end
            end
        end
    end

    local sel_emote = if page and ui.slot then page.emotes[ui.slot] else nil
    local name = if sel_emote then string.upper(sel_emote.label) else ""
    with_font(fonts.title, function()
        local lines = wrap2(name, 170 * scale)
        local _, lh = vise.ui.measure_text("A")
        for k, line in ipairs(lines) do
            text_centered(cx, cy - 14 * scale - (#lines - k) * lh, line, 1, 1, 1, 1)
        end
    end)
    with_font(fonts.small, function()
        if sel_emote and sel_emote.group then
            text_centered(cx, cy + 12 * scale, `GROUP EMOTE ({#sel_emote.group + 1} PEOPLE)`, 0.45, 0.85, 1.0, 0.98)
            local title = if page then page.title else "-"
            text_centered(cx, cy + 32 * scale, `{title}  {ui.page}/{#pages}`, 0.75, 0.78, 0.9, 0.95)
        elseif sel_emote and sel_emote.is_experimental then
            text_centered(cx, cy + 12 * scale, "EXPERIMENTAL PROP", 1.0, 0.56, 0.22, 0.98)
            local title = if page then page.title else "-"
            text_centered(cx, cy + 32 * scale, `{title}  {ui.page}/{#pages}`, 0.75, 0.78, 0.9, 0.95)
        else
            local title = if page then page.title else "-"
            text_centered(cx, cy + 24 * scale, `{title}  {ui.page}/{#pages}`, 0.75, 0.78, 0.9, 0.95)
        end
    end)

    if ui.wheel_open and vx.m_active and not settings.hide_wheel_cursor then
        local map_r = size * 0.32
        local px_c = cx + (vx.m_x / 150.0) * map_r
        local py_c = cy + (vx.m_y / 150.0) * map_r
        local outer = 16 * scale
        local inner = 9 * scale
        vise.ui.draw_rect(px_c - outer / 2, py_c - outer / 2, outer, outer, 0.04, 0.06, 0.12, 0.72, outer / 2)
        vise.ui.draw_rect_outline(px_c - outer / 2, py_c - outer / 2, outer, outer, 1, 1, 1, 0.92, outer / 2, 1.8 * scale)
        vise.ui.draw_rect(px_c - inner / 2, py_c - inner / 2, inner, inner, 0.28, 0.86, 1.0, 0.98, inner / 2)
    end

    with_font(fonts.small, function()
        local sync = if sync_on then "NPC SYNC ON" else "NPC SYNC"
        local page_pad = if settings.pad_page_mode == "BUMPERS" then "L1-R1" else "L2-R2"
        text_centered(cx, y0 + size + 22,
            `MOUSE / 1-8 / R-STICK  SELECT     LMB  PLAY     SCROLL / {page_pad}  PAGE     RMB / CIRCLE  CANCEL`,
            0.85, 0.85, 0.9, 0.95)
        text_centered(cx, y0 + size + 44,
            `{sync} ({settings.sync_key} / TRIANGLE)     CONGA ({vx.rb_kstr(vx.RBK_CONGA)})     RESET / UNSTUCK (R / SQUARE)`,
            0.95, 0.86, 0.55, 0.95)
    end)
end

-- Modern Fortnite Emote Wheel (exact MI_UI_EmoteWheel_Slots geometry, HeadingNow + Burbank fonts,
-- WidgetAnimation curves: Intro 0.25s, Outro 0.05s, UpdateSegment 0.15s, EntryActive 0.15s, TabNext/Last 0.15s).
local function draw_wheel(vw: number, vh: number)
    if settings.wheel_style == "CLASSIC" then
        vx.fw.draw_classic(vw, vh)
        return
    end
    local open_a = vx.fw.open_t
    if open_a <= 0.005 then
        return
    end
    local ease_open = if ui.wheel_open then vx.fw.ease_out_back(open_a) else (0.94 + 0.06 * open_a)
    local alpha_all = math.clamp(if ui.wheel_open then vx.fw.ease_out(open_a) else open_a, 0.0, 1.0)
    local seg_e = vx.fw.ease_out(vx.fw.seg_t)
    local sub_op = 0.20 + 0.80 * seg_e               -- UpdateSegment SubSegmentOpacity 0.20 -> 1.00
    local page_e = vx.fw.ease_out(vx.fw.page_t)
    local slide_x = (1.0 - page_e) * 30.0 * vx.fw.page_dir -- TabNext/TabLast ±30px -> 0
    local page_a = alpha_all * (0.15 + 0.85 * page_e)

    local base_size = math.min(vw, vh) * 0.68
    local size = base_size * (0.86 + 0.14 * ease_open)
    local sc = size / 1024
    local cx, cy = vw / 2, vh / 2
    local x0, y0 = cx - size / 2, cy - size / 2
    local page = pages[ui.page]
    local fn_dir = vx.fw.dir
    local ff = vx.fw.fonts

    -- Soft radial backdrop darkening (MI_UI_EmoteScreen_Background)
    vise.ui.draw_rect(0, 0, vw, vh, 0.02, 0.03, 0.06, 0.34 * alpha_all)
    vise.ui.draw_image(fn_dir .. "fn_vignette.png", cx - size * 0.72, cy - size * 0.72, size * 1.44, size * 1.44, 1, 1, 1, 0.88 * alpha_all)

    -- 8 dark frosted glass wedges + inner sub-ring track
    if not vise.ui.draw_image(fn_dir .. "fn_wheel_base.png", x0, y0, size, size, 1, 1, 1, alpha_all) then
        vise.ui.draw_rect(x0, y0, size, size, 0.05, 0.06, 0.09, 0.82 * alpha_all, size / 2)
    end

    -- Selected wedge gradient + crisp white rim + inner white glowing indicator arc (UpdateSegment)
    if ui.slot then
        local idx = ui.slot - 1
        vise.ui.draw_image(fn_dir .. `fn_sel_{idx}.png`, x0, y0, size, size, 1, 1, 1, alpha_all * (0.45 + 0.55 * sub_op))
        vise.ui.draw_image(fn_dir .. `fn_arc_{idx}.png`, x0, y0, size, size, 1, 1, 1, alpha_all * sub_op)
    end

    -- Icons & badges on the exact mid-radius of the Fortnite donut ring ( (0.520 + 0.900) / 2 = 0.710 )
    local ring_r = 0.708 * (size * 0.5)
    local key_r = 0.825 * (size * 0.5)
    local key_ang_off = 0.24 -- +13.8 deg off wedge centerline so keycap 1-8 never overlaps NEW/EXP/2P/WALK badges
    local icon_base = 156 * sc
    if page then
        for i = 1, SLOTS do
            local emote = page.emotes[i]
            local a = (i - 1) * (2 * math.pi / SLOTS)
            local sa_dir = math.sin(a)
            local ca_dir = math.cos(a)
            local ix = cx + sa_dir * ring_r + slide_x
            local iy = cy - ca_dir * ring_r
            if emote then
                local ea = vx.fw.slot_a[i]
                local icon_s = icon_base * (0.94 + 0.15 * ea)
                local ia = page_a * (0.68 + 0.32 * ea) -- EntryActive alpha 0.70 -> 1.00

                -- Soft tinted accent glow behind the selected slot icon
                if ea > 0.02 then
                    local gr, gg, gb = 1.0, 1.0, 1.0
                    if emote.group then
                        gr, gg, gb = 0.25, 0.78, 1.0
                    elseif emote.is_experimental then
                        gr, gg, gb = 1.0, 0.52, 0.15
                    elseif emote.walk then
                        gr, gg, gb = 0.28, 0.95, 0.62
                    elseif emote.is_new then
                        gr, gg, gb = 1.0, 0.86, 0.20
                    end
                    local gs = icon_s * 1.42
                    vise.ui.draw_image(fn_dir .. "fn_glow.png", ix - gs / 2, iy - gs / 2, gs, gs, gr, gg, gb, 0.28 * ea * page_a)
                end

                local drawn = draw_emote_icon(emote, ix - icon_s / 2, iy - icon_s / 2, icon_s, ia)
                if not drawn then
                    with_font(ff.sub or fonts.small, function()
                        local lines = wrap2(string.upper(emote.label), 150 * sc)
                        local _, lh = vise.ui.measure_text("A")
                        for k, line in ipairs(lines) do
                            text_centered(ix, iy + (k - (#lines + 1) / 2) * lh * 1.05, line, 1, 1, 1, ia)
                        end
                    end)
                end

                -- Top pill badge (NEW / EXP)
                if emote.is_experimental then
                    with_font(ff.badge or fonts.badge or fonts.small, function()
                        vx.fw.pill(ix, iy - icon_s * 0.50, "EXP", 1.0, 0.46, 0.12, page_a * 0.96, 0.05, 0.06, 0.10, page_a, 8 * sc, 2.5 * sc, 5 * sc)
                    end)
                elseif emote.is_new then
                    with_font(ff.badge or fonts.badge or fonts.small, function()
                        vx.fw.pill(ix, iy - icon_s * 0.50, "NEW", 1.0, 0.84, 0.12, page_a * 0.96, 0.05, 0.06, 0.10, page_a, 8 * sc, 2.5 * sc, 5 * sc)
                    end)
                end

                -- Bottom micro tags (GROUP 2P / WALK)
                if emote.group then
                    with_font(ff.badge or fonts.badge or fonts.small, function()
                        vx.fw.pill(ix, iy + icon_s * 0.50, `{#emote.group + 1}P`, 0.10, 0.62, 1.0, page_a * 0.94, 1, 1, 1, page_a, 8 * sc, 2 * sc, 5 * sc)
                    end)
                elseif emote.walk then
                    with_font(ff.badge or fonts.badge or fonts.small, function()
                        vx.fw.pill(ix, iy + icon_s * 0.50, "WALK", 0.12, 0.82, 0.48, page_a * 0.92, 0.04, 0.08, 0.06, page_a, 7 * sc, 2 * sc, 5 * sc)
                    end)
                end
            end

            -- Discrete keycap 1-8 placed in the wedge's outer-right corner (never collides with top/bottom badges)
            if emote then
                local ka = a + key_ang_off
                local kx = cx + math.sin(ka) * key_r + slide_x * 0.35
                local ky = cy - math.cos(ka) * key_r
                local sel = ui.slot == i
                with_font(ff.key or fonts.small, function()
                    vx.fw.pill(kx, ky, tostring(i),
                        if sel then 1.0 else 0.05, if sel then 1.0 else 0.06, if sel then 1.0 else 0.10,
                        alpha_all * (if sel then 0.96 else 0.62),
                        if sel then 0.05 else 0.88, if sel then 0.06 else 0.90, if sel then 0.10 else 0.96,
                        alpha_all, 6 * sc, 2 * sc, 5 * sc, if sel then 0.0 else 0.16 * alpha_all)
                end)
            end
        end
    end

    -- Top category / page bar (Fortnite tab pill + dots + shoulder button prompts)
    local page_pad = if settings.pad_page_mode == "BUMPERS" then "L1/R1" else "L2/R2"
    local top_y = cy - base_size * 0.535
    local tab_title = if page then page.title else "EMOTES"
    with_font(ff.tab or fonts.label, function()
        local tw, th = vise.ui.measure_text(tab_title)
        local bw = math.max(210 * sc, tw + 74 * sc)
        local bh = th + 18 * sc
        vise.ui.draw_rect(cx - bw / 2, top_y - bh / 2, bw, bh, 0.05, 0.07, 0.12, 0.80 * alpha_all, bh * 0.5)
        vise.ui.draw_rect_outline(cx - bw / 2, top_y - bh / 2, bw, bh, 1, 1, 1, 0.22 * alpha_all, bh * 0.5, 1.2)
        text_centered(cx + slide_x * 0.5, top_y, tab_title, 1, 1, 1, page_a)
        -- Arrows left/right
        local lbtn = if settings.pad_page_mode == "BUMPERS" then "L1" else "L2"
        local rbtn = if settings.pad_page_mode == "BUMPERS" then "R1" else "R2"
        with_font(ff.key or fonts.small, function()
            vx.fw.pill(cx - bw / 2 - 26 * sc, top_y, lbtn, 0.06, 0.08, 0.14, 0.80 * alpha_all, 0.90, 0.93, 1.0, alpha_all, 8 * sc, 4 * sc, 6 * sc, 0.20 * alpha_all)
            vx.fw.pill(cx + bw / 2 + 26 * sc, top_y, rbtn, 0.06, 0.08, 0.14, 0.80 * alpha_all, 0.90, 0.93, 1.0, alpha_all, 8 * sc, 4 * sc, 6 * sc, 0.20 * alpha_all)
        end)
    end)

    -- Page indicator dots bar directly under the tab pill (exact cumulative spacing so active pill never overlaps neighbors)
    if #pages > 1 then
        local dot_y = top_y + 30 * sc
        local n_p = #pages
        local max_dots = math.min(n_p, 20)
        local active_w = 20 * sc
        local idle_w = 6 * sc
        local dh = 5.5 * sc
        local dot_gap = 7 * sc
        -- each dot eases between idle and active (TabNext/TabLast 0.15 s): the active one stretches and lights up,
        -- the one left shrinks and the others slide along with it
        local dk = vx.fw.dot_k or {}
        vx.fw.dot_k = dk
        local now = sync_clock
        local ddt = math.clamp(now - (vx.fw.dot_clock or now), 0.0, 0.05)
        vx.fw.dot_clock = now
        local ease_k = 1.0 - math.exp(-ddt / 0.05)
        local total_w = (max_dots - 1) * dot_gap
        for d = 1, max_dots do
            local k = dk[d] or (if d == ui.page then 1.0 else 0.0)
            k += ((if d == ui.page then 1.0 else 0.0) - k) * ease_k
            dk[d] = k
            local e = k * k * (3.0 - 2.0 * k)
            total_w += idle_w + (active_w - idle_w) * e
        end
        local cur_x = cx - total_w * 0.5
        for d = 1, max_dots do
            local e = dk[d] * dk[d] * (3.0 - 2.0 * dk[d])
            local dw = idle_w + (active_w - idle_w) * e
            local hh = dh * (1.0 + 0.12 * e)
            vise.ui.draw_rect(cur_x, dot_y - hh / 2, dw, hh, 0.72 + 0.28 * e, 0.78 + 0.22 * e, 0.90 + 0.10 * e,
                alpha_all * (0.36 + 0.60 * e), hh * 0.5)
            cur_x += dw + dot_gap
        end
    end

    -- Hub center: clean Fortnite typography (HeadingNow_86BoldItalic) + colored status pill
    local sel_emote = if page and ui.slot then page.emotes[ui.slot] else nil
    local name = if sel_emote then string.upper(sel_emote.label) else "SELECT EMOTE"
    local title_font = if #name > 16 then (ff.title_sm or ff.title or fonts.title) else (ff.title or fonts.title)
    local title_bottom = cy
    with_font(title_font, function()
        local lines = wrap2(name, 340 * sc)
        local _, lh = vise.ui.measure_text("A")
        local base_y = cy - 16 * sc - (#lines - 1) * lh * 0.45
        for k, line in ipairs(lines) do
            text_centered(cx, base_y + (k - 1) * lh * 0.98, line, 1, 1, 1, alpha_all * (if sel_emote then 1.0 else 0.55))
        end
        title_bottom = base_y + (#lines - 1) * lh * 0.98 + lh * 0.5
    end)

    -- Center tag pill (GROUP / EXPERIMENTAL PROP / TRAVERSAL / NEW / LOOP): its own bigger font and
    -- box, placed under the name (also a two-line name) so the two never overlap
    local page_y = cy + 72 * sc
    if sel_emote then
        with_font(ff.tag or ff.badge or fonts.small, function()
            local px, py, rnd = 18 * sc, 6.5 * sc, 11 * sc
            local _, th = vise.ui.measure_text("A")
            local ph = th + py * 2
            local tag_y = math.max(cy + 40 * sc, title_bottom + 7 * sc + ph / 2)
            page_y = math.max(cy + 84 * sc, tag_y + ph / 2 + 18 * sc)
            if sel_emote.group then
                vx.fw.pill(cx, tag_y, `GROUP EMOTE  |  {#sel_emote.group + 1} PLAYERS`,
                    0.08, 0.56, 0.96, 0.92 * alpha_all, 1, 1, 1, alpha_all, px, py, rnd)
            elseif sel_emote.is_experimental then
                vx.fw.pill(cx, tag_y, "EXPERIMENTAL PROP",
                    0.98, 0.44, 0.12, 0.92 * alpha_all, 0.05, 0.05, 0.08, alpha_all, px, py, rnd)
            elseif sel_emote.walk then
                vx.fw.pill(cx, tag_y, "TRAVERSAL EMOTE",
                    0.12, 0.80, 0.48, 0.92 * alpha_all, 0.04, 0.08, 0.06, alpha_all, px, py, rnd)
            elseif sel_emote.is_new then
                vx.fw.pill(cx, tag_y, "NEW EMOTE",
                    1.0, 0.84, 0.12, 0.94 * alpha_all, 0.05, 0.06, 0.10, alpha_all, px, py, rnd)
            elseif sel_emote.loop then
                vx.fw.pill(cx, tag_y, "LOOPING",
                    1.0, 1.0, 1.0, 0.16 * alpha_all, 0.92, 0.95, 1.0, 0.92 * alpha_all, px * 0.92, py * 0.9, rnd, 0.18 * alpha_all)
            end
        end)
    end
    with_font(ff.sub or fonts.small, function()
        text_centered(cx, page_y, `{ui.page} / {#pages}`, 0.78, 0.84, 0.96, 0.90 * alpha_all)
    end)

    -- Live radial mouse cursor dot (Fortnite PC style, mapped 1:1 from raw mouse deltas)
    if ui.wheel_open and vx.m_active and not settings.hide_wheel_cursor then
        local map_r = ring_r * 0.92
        local px_c = cx + (vx.m_x / 150.0) * map_r
        local py_c = cy + (vx.m_y / 150.0) * map_r
        local outer = 18 * sc
        local inner = 9 * sc
        vise.ui.draw_rect(px_c - outer / 2, py_c - outer / 2, outer, outer, 0.04, 0.06, 0.12, 0.72 * alpha_all, outer / 2)
        vise.ui.draw_rect_outline(px_c - outer / 2, py_c - outer / 2, outer, outer, 1, 1, 1, 0.95 * alpha_all, outer / 2, 2.0 * sc)
        vise.ui.draw_rect(px_c - inner / 2, py_c - inner / 2, inner, inner, 0.25, 0.86, 1.0, 0.98 * alpha_all, inner / 2)
    end

    -- Bottom frosted hint bar (exact Fortnite dark pill style)
    local sync_txt = if sync_on then "NPC SYNC: ON" else "NPC SYNC"
    local bar_y = cy + base_size * 0.545
    with_font(ff.hint or fonts.small, function()
        local line1 = `MOUSE / 1-8 / R-STICK  SELECT    |    LMB  PLAY    |    SCROLL / {page_pad}  PAGE    |    RMB / CIRCLE  CANCEL`
        vx.fw.pill(cx, bar_y, line1, 0.04, 0.06, 0.11, 0.76 * alpha_all, 0.90, 0.93, 0.99, alpha_all, 16 * sc, 6 * sc, 10 * sc, 0.15 * alpha_all)
        local conga_txt = if vx.conga_emote then "CONGA LINE: ON" else "CONGA LINE"
        local line2 = `{sync_txt} ({settings.sync_key} / TRIANGLE)    |    {conga_txt} ({vx.rb_kstr(vx.RBK_CONGA)} / {string.upper(vx.rb_pstr(vx.RBK_CONGA))})    |    RESET (R / SQUARE)`
        vx.fw.pill(cx, bar_y + 34 * sc, line2,
            if sync_on then 0.08 else 0.04, if sync_on then 0.36 else 0.06, if sync_on then 0.58 else 0.11,
            0.78 * alpha_all,
            if sync_on then 0.70 else 0.98, if sync_on then 0.94 else 0.88, if sync_on then 1.0 else 0.54,
            alpha_all, 16 * sc, 5 * sc, 10 * sc, if sync_on then 0.36 * alpha_all else 0.12 * alpha_all)
    end)
end

-- Pre-warm wheel background, selection wedges, indicator arcs, and emote icons in the background (2 per HUD frame
-- at alpha 0) so opening or scrolling across wheel pages never decodes PNGs synchronously on the render thread.
local prewarm_list: { string } = {}
local prewarm_idx = 1
;(function() -- own frame: keeps these temporaries out of the main chunk's 200 registers
    local seen_tex: { [string]: boolean } = {}
    local function push_tex(p: string?)
        if type(p) == "string" and p ~= "" and not seen_tex[p] then
            seen_tex[p] = true
            table.insert(prewarm_list, p)
        end
    end
    local fd = vx.fw.dir
    push_tex(fd .. "fn_vignette.png")
    push_tex(fd .. "fn_glow.png")
    push_tex(fd .. "fn_wheel_base.png")
    for i = 0, SLOTS - 1 do
        push_tex(fd .. `fn_sel_{i}.png`)
        push_tex(fd .. `fn_arc_{i}.png`)
    end
    push_tex(RDR_DIR .. "wheel_bg.png")
    for i = 0, SLOTS - 1 do
        push_tex(RDR_DIR .. `wheel_sel{i}.png`)
    end
    for _, e in ipairs(rdr_emotes) do
        local region = if has_icons then ICON_ATLAS.icons[e.id] else nil
        push_tex(if region then region[1] else e.icon)
    end
end)()

vise.ui.on_hud(function()
    if not vx.fw.fonts_done then
        vx.fw.load_fonts()
    end
    local ok, vw, vh = pcall(vise.ui.viewport_size)
    if not ok or not vw or vw <= 0 or vh <= 0 then
        return
    end
    local open_a = vx.fw.tick_anim()
    if not ui.wheel_open and open_a <= 0.005 and prewarm_idx <= #prewarm_list then
        vx.prewarm_skip = not vx.prewarm_skip
        if not vx.prewarm_skip then
            pcall(vise.ui.draw_image, prewarm_list[prewarm_idx], 0, 0, 1, 1, 1, 1, 1, 0)
            prewarm_idx += 1
        end
    end
    if ui.wheel_open or (settings.wheel_style ~= "CLASSIC" and open_a > 0.005) then
        draw_wheel(vw, vh)
    end
    with_font(if settings.wheel_style == "CLASSIC" then fonts.label else (vx.fw.fonts.toast or fonts.label), function()
        local lines = {}
        if settings.show_hud then
            if ui.playing then
                local note = if ui.music_on then "   |   MUSIC" else ""
                local walk = if ui.walking then "   |   TRAVERSAL" else ""
                table.insert(lines, `{string.upper(ui.playing)}{note}{walk}`)
            end
            if ui.sync_count > 0 then
                local hint = if sync_on then `  ({settings.sync_key} TO STOP)` else ""
                table.insert(lines, `NPC SYNC: {ui.sync_count} DANCING{hint}`)
            end
        end
        if rebind_mode ~= nil then
            local msg = ""
            if vx.rebind_wait_release then
                msg = "RELEASE BUTTONS..."
            elseif rebind_mode == "pad" then
                if vx.rebind_first then
                    local bname = PAD_BTN_LABELS[vx.rebind_first] or vx.rebind_first
                    msg = `HOLDING {string.upper(bname)}  |  PRESS 2ND BUTTON FOR COMBO (OR RELEASE FOR SINGLE)`
                else
                    msg = "PRESS PAD BUTTON (OR HOLD 1ST + PRESS 2ND FOR COMBO)  |  ESC CANCEL"
                end
            elseif rebind_mode == "pad_mod" then
                msg = "PRESS 2ND PAD BUTTON FOR COMBO  |  ESC CANCEL  |  BACKSPACE NONE"
            elseif rebind_mode == "kb" then
                if vx.rebind_first then
                    msg = `HOLDING {vx.rebind_first}  |  PRESS 2ND KEY FOR COMBO (OR RELEASE FOR SINGLE)`
                else
                    msg = "PRESS KEY (OR HOLD 1ST + PRESS 2ND FOR COMBO)  |  ESC CANCEL"
                end
            else
                msg = "PRESS 2ND KEY FOR COMBO  |  ESC CANCEL  |  BACKSPACE NONE"
            end
            table.insert(lines, msg)
        elseif ui.toast_t > 0 and ui.toast ~= "" then
            table.insert(lines, ui.toast)
        end
        local y = vh * 0.80
        for _, s in ipairs(lines) do
            local w, h = vise.ui.measure_text(s)
            vise.ui.draw_rect(vw / 2 - w / 2 - 18, y - 6, w + 36, h + 12, 0.04, 0.06, 0.11, 0.82, 8)
            vise.ui.draw_rect_outline(vw / 2 - w / 2 - 18, y - 6, w + 36, h + 12, 1, 1, 1, 0.16, 8, 1.0)
            vise.ui.draw_rect(vw / 2 - w / 2 - 18, y - 6, 4.5, h + 12, 0.20, 0.72, 1.0, 1, 2)
            vise.ui.draw_text(vw / 2 - w / 2, y, s, 1, 1, 1, 1)
            y += h + 16
        end
    end)
end)

-- ---------------------------------------------------------------------------
-- Cleanup on reload / removal
-- ---------------------------------------------------------------------------

vise.on_unload(function(reason: string)
    if reason == "shutdown" then
        return
    end
    set_pause_state(false)
    vx.group_release()
    vx.group_waiting = nil
    vx.idle_cfg_restore()
    vx.release_rotation(true)
    prop_stop_all()
    music_stop()
    pose_stop(nil)
    if ui.wheel_open or rebind_mode ~= nil or vx.rebind_release_t > 0 then
        pcall(vise.events.emit, "vi_emotes:pose", { cmd = "wheel", open = "0", hold = "0" })
        pcall(vise.events.emit, "vi_emotes:pose", { cmd = "wheel_lock", hold = "0" })
        if ui.wheel_open and settings.slow_wheel then
            time_scale(1.0)
        end
    end
    if vx.set_weapon_wheel_lock then
        vx.set_weapon_wheel_lock(false)
    end
    local ped = vx.current_ped or player_ped()
    vx.current_ped = nil
    vx.hand_ik_clear(ped)
    if ped and current and exists(ped) then
        if current_posed then
            set_ik_enabled(ped, true)
            set_player_anim_lock(ped, false)
        end
        if walking or walk_mbr ~= nil then
            clear_walk(ped)
        end
        if not current_posed then
            clear_tasks(ped, false)
        end
    end
    for _, h in ipairs(guest_list) do
        release_guest(h)
    end
end)

vise.log(TAG .. `ready: hold {vx.kb_combo_str()} (or {vx.pad_combo_str()}) for the emote wheel, {settings.sync_key} for NPC sync`)
