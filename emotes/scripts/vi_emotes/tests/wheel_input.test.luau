-- While the emote wheel is open the game gets none of its controls, and nothing still held leaks out after it.
local T = require("vise_test")

local DISABLE = "PAD::DISABLE_CONTROL_ACTION"
local ATTACK, AIM, LOOK, SPRINT, MOVE = 0x07CE1E61, 0xF84FA74F, 0xA987235F, 0x8FFC75D6, 0x4D8FB4C1

-- The recorder keeps the last 64 calls, so a made-up control marks the start of what a test looks at.
local mark = 0
local function start()
    mark += 1
    vise.native.call(DISABLE, "i32,u32,b->", 0, mark, false)
end

-- which controls were blocked since start()
local function blocked(): { [number]: boolean }
    local out: { [number]: boolean } = {}
    for _, c in ipairs(T.calls(DISABLE, "i32,u32,b")) do
        if c[2] == mark then
            out = {}
        elseif c[2] > 1000 then
            out[c[2]] = true
        end
    end
    return out
end

local function during(ms: number): { [number]: boolean }
    start()
    T.wait(ms)
    return blocked()
end

T.test("setup", function()
    T.fake("PLAYER::PLAYER_PED_ID", "h", 1)
    T.fake("ENTITY::DOES_ENTITY_EXIST", "b", true)
    T.fake("ENTITY::GET_ENTITY_COORDS", "v3", 0, 0, 0)
    T.fake("ENTITY::GET_ENTITY_HEALTH", "i32", 200)
    T.fake("PED::IS_PED_HUMAN", "b", true)
    T.fake("PAD::IS_CONTROL_PRESSED", "b", false)
    T.fake("PAD::GET_CONTROL_UNBOUND_NORMAL", "f32", 0)
    T.fake("PAD::GET_CONTROL_NORMAL", "f32", 0)
    T.wait(2500)
    vise.events.emit("vi_emotes:pose_status", { cmd = "ready", version = "test", music = "1" })
    T.wait(500)
    T.equal(next(during(200)), nil) -- nothing is blocked with the wheel closed
end)

T.test("open: combat, camera, sprint and movement are blocked", function()
    T.hold("B")
    T.wait(400)
    local b = during(100)
    for _, h in ipairs({ ATTACK, AIM, LOOK, SPRINT, MOVE }) do
        T.truthy(b[h], string.format("0x%08X got through", h))
    end
    T.release("B")
    T.wait(600)
    T.equal(next(during(200)), nil)
end)

T.test("a button still held when the wheel closes stays blocked until it is let go", function()
    T.hold("B")
    T.wait(400)
    T.hold("RMB")
    T.wait(50)
    T.release("B")
    T.wait(800)
    local b = during(200)
    T.truthy(b[AIM], "aim leaked")
    T.equal(b[MOVE], nil) -- walking is yours again
    T.release("RMB")
    T.wait(200)
    T.equal(next(during(200)), nil)
end)

T.test("cancelling with R leaves no gap", function()
    T.hold("B")
    T.wait(400)
    start()
    T.press("R")
    T.wait(100)
    T.truthy(blocked()[ATTACK])
    T.release("B")
    T.wait(600)
    T.equal(next(during(200)), nil)
end)
