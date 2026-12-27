-- The party music comes from the people who are dancing, and their weapons are out of sight.
local T = require("vise_test")

local sent = {}
local party = false -- ped 7 is around

local function hex(h: string): string
    return (string.gsub(h, ".", function(c)
        return string.format("%02x", string.byte(c))
    end))
end

vise.events.on("vi_emotes:pose", function(msg: any)
    table.insert(sent, msg)
    if msg.cmd == "scan_peds" and party then
        local list = hex(T.handle(7))
        vise.events.emit("vi_emotes:pose_status", { cmd = "peds", first = "1", last = "1", count = "1", list = list })
    end
end)

local function last_mix(): any
    for i = #sent, 1, -1 do
        if sent[i].cmd == "music_vol" then
            return sent[i]
        end
    end
    return nil
end

-- S ends your own emote; the guests go on
local function stop_dancing()
    local me, before = hex(T.handle(1)), 0
    local function stops(): number
        local n = 0
        for _, m in ipairs(sent) do
            if m.cmd == "stop" and m.ped == me then
                n += 1
            end
        end
        return n
    end
    before = stops()
    T.hold("S")
    T.wait(400)
    T.release("S")
    T.wait(300)
    T.truthy(stops() > before, "still dancing")
end

local WEAPON = "WEAPON::SET_PED_CURRENT_WEAPON_VISIBLE"

-- every ped of the fake game stands at 0, 0, 0; the camera is what moves here
local function camera(x: number, y: number, heading: number)
    T.fake("CAMERA::GET_FINAL_RENDERED_CAM_COORD", "v3", x, y, 0)
    T.fake("CAMERA::GET_FINAL_RENDERED_CAM_ROT", "v3", 0, 0, heading)
end

T.test("setup: one emote, one guest", function()
    T.fake("PLAYER::PLAYER_PED_ID", "h", 1)
    T.fake("ENTITY::DOES_ENTITY_EXIST", "b", true)
    T.fake("ENTITY::GET_ENTITY_COORDS", "v3", 0, 0, 0)
    T.fake("ENTITY::GET_ENTITY_HEALTH", "i32", 200)
    T.fake("PED::IS_PED_HUMAN", "b", true)
    camera(0, -4, 0)
    T.wait(2500)
    vise.events.emit("vi_emotes:pose_status", { cmd = "ready", version = "test", music = "1" })
    T.wait(500)
    T.hold("B")
    T.wait(300)
    T.press("1")
    T.wait(50)
    T.release("B")
    T.wait(200)
    T.equal(T.log_count("music: "), 1)
end)

T.test("alone, your music keeps its full stereo wherever the camera is", function()
    camera(10, 0, 0) -- you are straight to the left of the camera
    T.wait(200)
    local m = last_mix() -- sent because the volume went down
    T.near(tonumber(m.left), 1, 0.01)
    T.near(tonumber(m.right), 1, 0.01)
    T.near(tonumber(m.spread), 1, 0.01)
    camera(0, -4, 0)
    T.wait(200)
end)

T.test("a guest joins and the weapon goes out of sight", function()
    party = true
    T.press("Y")
    T.wait(2500)
    local calls = T.calls(WEAPON, "h,b,b,b")
    T.truthy(#calls > 0)
    T.equal(calls[1][1], 7)
    T.equal(calls[1][2], false)
end)

T.test("you stop: the music stays with the guest, in the right direction, and fades with distance", function()
    stop_dancing()
    T.wait(1000)
    camera(10, 0, 0) -- the guest is 10 m to the left
    T.wait(800)
    local m = last_mix()
    T.truthy(tonumber(m.left) > tonumber(m.right) + 0.2)
    T.truthy(tonumber(m.right) > 0.1) -- never one ear only
    local at10 = tonumber(m.vol)
    camera(-10, 0, 0) -- ... to the right
    T.wait(800)
    m = last_mix()
    T.truthy(tonumber(m.right) > tonumber(m.left) + 0.2)
    camera(-30, 0, 0)
    T.wait(800)
    T.truthy(tonumber(last_mix().vol) < at10)
    camera(-100, 0, 0)
    T.wait(1500)
    T.equal(tonumber(last_mix().vol), 0) -- silent, still playing
    camera(-3, 0, 0)
    T.wait(1500)
    T.truthy(tonumber(last_mix().vol) > at10)
end)

T.test("walls are ignored unless switched on", function()
    local open = last_mix()
    T.equal(T.call_count("ENTITY::HAS_ENTITY_CLEAR_LOS_TO_ENTITY"), 0)
    T.truthy(tonumber(open.cut) > 10000)
end)

T.test("sync off: the weapon is back", function()
    T.press("Y")
    T.wait(300)
    local calls = T.calls(WEAPON, "h,b,b,b")
    T.equal(calls[#calls][2], true)
end)

T.test("walls, when switched on: quieter and duller behind one", function()
    local LOS = "ENTITY::HAS_ENTITY_CLEAR_LOS_TO_ENTITY"
    T.storage_seed("vi_emotes", { settings = { music_walls = true, version = 10 } })
    T.reload("vi_emotes")
    T.wait(2500)
    vise.events.emit("vi_emotes:pose_status", { cmd = "ready", version = "test", music = "1" })
    T.wait(500)
    T.hold("B")
    T.wait(300)
    T.press("1")
    T.wait(50)
    T.release("B")
    T.wait(200)
    camera(-6, 0, 0)
    T.press("Y")
    T.wait(1500)
    stop_dancing() -- only the guest dances now
    T.wait(1500)
    local blocked_from_the_start = tonumber(last_mix().vol)
    T.truthy(T.call_count(LOS) > 0)
    T.fake(LOS, "b", true)
    T.wait(1500)
    -- a test that has never said "clear" is not believed
    T.near(tonumber(last_mix().vol), blocked_from_the_start, 0.02)
    local cut = tonumber(last_mix().cut)
    T.fake(LOS, "b", false)
    T.wait(1500)
    T.truthy(tonumber(last_mix().vol) < blocked_from_the_start * 0.5)
    T.truthy(tonumber(last_mix().cut) < cut * 0.5)
end)
