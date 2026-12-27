local T = require("vise_test")

local SCEN = "TASK::TASK_START_SCENARIO_IN_PLACE_HASH"
local SCEN_SIG = "h,u32,i32,b,u32,f32,b"
local RATE = "PED::SET_PED_MOVE_RATE_OVERRIDE"
local TIME = "MISC::SET_TIME_SCALE"

-- what the mod sends the vi-emotes-pose plugin
local sent = {}
vise.events.on("vi_emotes:pose", function(msg: any)
    table.insert(sent, msg)
end)

local function last(cmd: string): any
    for i = #sent, 1, -1 do
        if sent[i].cmd == cmd then
            return sent[i]
        end
    end
    return nil
end

local function count(cmd: string, clip: string?): number
    local n = 0
    for _, m in ipairs(sent) do
        if m.cmd == cmd and (clip == nil or m.clip == clip) then
            n += 1
        end
    end
    return n
end

local function hex(h: string): string
    return (string.gsub(h, ".", function(c)
        return string.format("%02x", string.byte(c))
    end))
end

local function pick(key: string, page_keys: { string }?)
    T.hold("B")
    T.wait(300)
    for _, k in ipairs(page_keys or {}) do
        T.press(k)
        T.wait(50)
    end
    T.press(key)
    T.wait(50)
    T.release("B")
    T.wait(150)
end

T.test("loads the RDR2 catalog", function()
    T.fake("PLAYER::PLAYER_PED_ID", "h", 1)
    T.fake("ENTITY::DOES_ENTITY_EXIST", "b", true)
    T.fake("ENTITY::GET_ENTITY_COORDS", "v3", 10, 20, 30)
    T.fake("ENTITY::GET_ENTITY_HEADING", "f32", 1.5)
    T.fake("ENTITY::GET_ENTITY_HEALTH", "i32", 200)
    T.logged("128 emotes in 16 wheel pages")
    T.logged("ready: hold B")
end)

T.test("asks for the pose plugin, which answers ready", function()
    T.wait(2500)
    T.truthy(count("hello") >= 1, "no hello sent")
    vise.events.emit("vi_emotes:pose_status", { cmd = "ready", version = "0.2.0" })
    T.wait(50)
    T.logged("body animations: vi-emotes-pose 0.2.0")
end)

T.test("a tap with no emote played yet does nothing", function()
    T.press("B")
    T.wait(100)
    T.equal(count("play"), 0)
end)

T.test("hold B, press 8, release: Reanimated with its body animation and its music", function()
    local scen = #T.calls(SCEN, SCEN_SIG)
    pick("8")
    local m = last("play")
    T.truthy(m, "no pose play")
    T.equal(m.clip, "technozombie")
    T.equal(m.ped, hex(T.handle(1)))
    T.equal(#T.calls(SCEN, SCEN_SIG), scen) -- no GTA dance
    T.logged("pose: technozombie")
    T.logged("music: vi_emotes/rdr/technozombie/loop.wav") -- Reanimated has no intro
end)

T.test("the wheel does not slow down time by default", function()
    local calls = T.calls(TIME, "f32")
    T.equal(#calls, 0)
end)

T.test("a tap stops it, another tap plays it again", function()
    local stops = count("stop")
    T.press("B")
    T.wait(150)
    T.equal(count("stop"), stops + 1)
    T.equal(last("stop").ped, hex(T.handle(1)))
    local plays = count("play", "technozombie")
    T.press("B")
    T.wait(150)
    T.equal(count("play", "technozombie"), plays + 1)
end)

T.test("an emote with an intro plays the intro music first", function()
    pick("1") -- BIRDBRAIN (NEW)
    T.equal(last("play").clip, "birdbrain")
    T.logged("music: vi_emotes/rdr/birdbrain/intro.wav")
end)

T.test("when the plugin cannot pose the player, a GTA dance stands in", function()
    local scen = #T.calls(SCEN, SCEN_SIG)
    vise.events.emit("vi_emotes:pose_status", { cmd = "prepared", ok = "0", ped = hex(T.handle(1)), clip = "birdbrain" })
    T.wait(150)
    T.equal(#T.calls(SCEN, SCEN_SIG), scen + 1)
    T.press("B") -- stop
    T.wait(150)
end)

T.test("walking emote: W walks with the walking animation, release goes back", function()
    pick("3") -- Peko Rap (NEW, walks)
    T.equal(last("play").clip, "pekorap")
    T.hold("W")
    T.wait(300)
    T.equal(last("play").clip, "pekorap_move")
    local rates = T.calls(RATE, "h,f32")
    T.truthy(#rates > 0, "no move rate")
    T.near(rates[#rates][2], 1.218 / 1.4, 0.01)
    T.release("W")
    T.wait(400)
    local m = last("play")
    T.equal(m.clip, "pekorap")
    T.equal(m.loop, "1")
    rates = T.calls(RATE, "h,f32")
    T.near(rates[#rates][2], 1.0)
end)

T.test("walking emote: S (not forward) ends it", function()
    local stops = count("stop")
    T.hold("S")
    T.wait(400)
    T.release("S")
    T.wait(100)
    T.equal(count("stop"), stops + 1)
end)

T.test("W ends an emote that does not walk", function()
    pick("2") -- Miku Miku ni Shite Ageru (NEW)
    local stops = count("stop")
    T.hold("W")
    T.wait(400)
    T.release("W")
    T.wait(100)
    T.equal(count("stop"), stops + 1)
end)

T.test("a one-shot emote ends by itself after its intro", function()
    pick("5", { "PERIOD", "PERIOD" }) -- page 3 slot 5: Doot Doot (6 7)
    T.equal(last("play").clip, "dootdoot")
    T.logged("music: vi_emotes/rdr/dootdoot/intro.wav")
    local stops = count("stop")
    T.wait(2500)
    T.equal(count("stop"), stops)
    T.wait(1500)
    T.equal(count("stop"), stops + 1)
end)

T.test("COMMA goes back a page, 0 clears the slot", function()
    local plays = count("play")
    T.hold("B")
    T.wait(300)
    T.press("COMMA")
    T.wait(50)
    T.press("2")
    T.wait(50)
    T.press("0")
    T.wait(50)
    T.release("B")
    T.wait(150)
    T.equal(count("play"), plays)
    pick("1") -- the wheel stays on page 2: slot 1 is Floss
    T.equal(last("play").clip, "floss")
end)

T.test("Y: NPC sync restarts your emote so everyone is in time, Y again stops it", function()
    local plays = count("play", "floss")
    T.press("Y")
    T.wait(150)
    T.equal(count("play", "floss"), plays + 1)
    T.press("Y")
    T.wait(150)
    T.press("B") -- stop
    T.wait(150)
end)

T.test("controller: hold D-pad left, right stick right, release plays slot 3", function()
    T.pad_hold("DPAD_LEFT")
    T.wait(300)
    T.pad_axis("RX", 1.0)
    T.wait(50)
    T.pad_axis("RX", 0.0)
    T.pad_release("DPAD_LEFT")
    T.wait(150)
    T.equal(last("play").clip, "shootdance") -- the wheel is still on page 2
end)

T.test("no emote while in a vehicle", function()
    T.press("B") -- stop
    T.wait(150)
    T.fake("PED::IS_PED_IN_ANY_VEHICLE", "b", true)
    local plays = count("play")
    T.press("B")
    T.wait(150)
    T.equal(count("play"), plays)
    T.unfake("PED::IS_PED_IN_ANY_VEHICLE")
end)

T.test("getting hurt ends the emote", function()
    pick("6")
    local stops = count("stop")
    T.fake("ENTITY::GET_ENTITY_HEALTH", "i32", 150)
    T.wait(400)
    T.equal(count("stop"), stops + 1)
    T.fake("ENTITY::GET_ENTITY_HEALTH", "i32", 200)
end)

T.test("J and P do nothing (VODKA and vise-mnk use them)", function()
    local plays = count("play")
    T.hold("J")
    T.wait(300)
    T.press("3")
    T.release("J")
    T.wait(100)
    T.press("P")
    T.wait(100)
    T.equal(count("play"), plays)
end)

T.test("mouse wheel changes wheel pages like Fortnite and is ignored when closed", function()
    -- wheel starts on page 2 from earlier tests; scrolling while closed does nothing
    vise.events.emit("vi_emotes:pose_status", { cmd = "wheel", delta = "-1" })
    T.wait(50)
    T.hold("B")
    T.wait(300)
    -- scroll down (-1) -> page 3, slot 5 = Doot Doot
    vise.events.emit("vi_emotes:pose_status", { cmd = "wheel", delta = "-1" })
    T.wait(50)
    T.press("5")
    T.wait(50)
    T.release("B")
    T.wait(150)
    T.equal(last("play").clip, "dootdoot")
    -- scroll up (+1) -> back to page 2, slot 1 = Floss
    T.hold("B")
    T.wait(300)
    vise.events.emit("vi_emotes:pose_status", { cmd = "wheel", delta = "1" })
    T.wait(50)
    T.press("1")
    T.wait(50)
    T.release("B")
    T.wait(150)
    T.equal(last("play").clip, "floss")
    T.press("B") -- stop
    T.wait(150)
end)

T.test("the music listener follows the camera", function()
    T.truthy(#T.calls("CAMERA::GET_FINAL_RENDERED_CAM_COORD", "") > 0)
end)
