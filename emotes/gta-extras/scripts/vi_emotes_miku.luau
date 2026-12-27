-- VI Emotes: Miku Miku Beam, ported from the MW3 version (MW32011NCP's vi_emotes plugin, 2026-12-20).
-- While the emote plays: a "1, 2, 3" countdown on the beat, an equalizer sweeping round her, then the beam
-- from her hands up to the first wall, with a burst, rings of light on the floor, spotlights, stars and
-- blocks of equalizer bars round her, and a ring of bars at the close. The beam hits like a gun (FIRE_RATE,
-- HIT_DAMAGE) and pushes like a water cannon, on people and vehicles, never the player or anyone dancing.
--
-- Times are seconds into the emote's clip, from the frames of the original, read from the pose plugin's
-- own clock. Sizes come from the MW3 version, whose units are inches. Sprites in vi_emotes/miku/ are
-- rendered from the MW3 version's shaders. Drawn on the HUD, so the effects are not hidden behind walls.

local Clock = require("vi_emotes_fx_clock")

local TAG = "[VI Miku] "
local CLIP_TAG = "2167660057" -- a bone every clip has: asks the pose plugin for the clip's clock
local FIRE_RATE = 1000 -- hits a minute (a PPSh is about 1000)
local HIT_DAMAGE = 100 -- health per hit
local CAR_DAMAGE = HIT_DAMAGE / 1000 -- GTA VI's vehicle health runs from 1 down to 0
local ARMOUR = 0.8 -- how much of the damage she takes is undone while the emote plays (0 to 1)
-- The beam pushes like a water cannon: a steady pressure along it, up to a top speed. Metres and seconds.
-- Top speeds stay at 150: older games in this engine refuse faster ones. The log says what is really reached.
local PUSH_PED, TOP_PED, LIFT_PED = 1125, 150, 14.0
local PUSH_CAR, TOP_CAR, LIFT_CAR = 400, 150, 9.0
local BLAST, BLAST_SIZE, BLAST_CLEAR = 0, 1.5, 8 -- a wrecked vehicle blows up (0 = grenade), unless this close to the dancer
local IN = 0.0254 -- the MW3 version's inches, in metres

local GATHER, FIRE, FADING, OVER = 4.75, 5.40, 9.70, 9.90
local COUNT = { 0.20, 1.30, 2.60 }
local RADIUS, REACH, RANGE = 17 * IN, 24 * IN, 1500 -- metres
local TEAL, PINK, WHITE = { 0.10, 0.95, 0.85 }, { 1.00, 0.25, 0.62 }, { 1, 1, 1 }
local SPRITES = "vi_emotes/miku/"

local function call(n, s, ...)
	return pcall(vise.native.call, n, s, ...)
end
local function ramp(t, a, b)
	local x = math.clamp((t - a) / (b - a), 0, 1)
	return x * x * (3 - 2 * x)
end
local function bump(t, a, b, c)
	return ramp(t, a, b) * (1 - ramp(t, b, c))
end
local function hash(x)
	local v = math.sin(x * 91.7) * 43758.55
	return v - math.floor(v)
end
local function add(a, b) return { a[1] + b[1], a[2] + b[2], a[3] + b[3] } end
local function sub(a, b) return { a[1] - b[1], a[2] - b[2], a[3] - b[3] } end
local function mul(a, s) return { a[1] * s, a[2] * s, a[3] * s } end
local function dot(a, b) return a[1] * b[1] + a[2] * b[2] + a[3] * b[3] end
local function len(a) return math.sqrt(dot(a, a)) end
local function norm(a)
	local l = len(a)
	return if l > 1e-6 then mul(a, 1 / l) else { 0, 0, 0 }
end
local function to_hex(h)
	return (h:gsub(".", function(c) return string.format("%02x", string.byte(c)) end))
end
local function from_hex(hex)
	if type(hex) ~= "string" or #hex ~= 32 or hex:find("[^%x]") then return nil end
	return (hex:gsub("..", function(s) return string.char(tonumber(s, 16)) end))
end

-- ---- state ----------------------------------------------------------------------------------------------------------

local now, paused = 0, false
local st = nil -- the player's beam: { ped, hex, clip, reference, reference_at, requested, bones, mark, digit, owed }
local dancing = {} -- peds the emotes are posing (hex), never hurt
local cam = nil
local view = nil -- what to draw this frame
local targets, cars, targets_at = {}, {}, -1
local logged_car = false
local logged_hit = false
local build_frame -- set below the drawing helpers: turns this frame's state into screen lines and sprites
local prims = { lines = {}, images = {} } -- projected in the game's frame, drawn on the HUD
local aspect = 16 / 9 -- the viewport's, as the HUD last saw it

local limp = {} -- people the beam is throwing (hex): when it first touched them, and when they were last asked
-- Ends the beam's state, and gives her back her normal balance. Every way out goes through here.
local function finish()
	if st and st.steady then call("PED::SET_PED_CAN_RAGDOLL", "h,b->", st.ped, true) end
	st = nil
	table.clear(limp)
end

local function player_hex()
	local ok, ped = call("PLAYER::PLAYER_PED_ID", "->h")
	if ok and type(ped) == "string" and #ped == 16 then return to_hex(ped), ped end
	return nil, nil
end

vise.events.on("vi_emotes:pose", function(msg)
	if type(msg) ~= "table" then return end
	if msg.cmd == "stop" then
		if msg.ped then dancing[msg.ped] = nil else table.clear(dancing) end
		if not msg.ped or (st and st.hex == msg.ped) then finish() end
	elseif msg.cmd == "play" and type(msg.ped) == "string" then
		dancing[msg.ped] = true
		local id = if type(msg.clip) == "string" then msg.clip:match("([^/\\]+)$") else nil
		if id then id = id:gsub("%.vian$", "") end
		local me = player_hex()
		if id == "mikumikubeam" and msg.ped == me then
			local ped = from_hex(msg.ped)
			if ped then
				finish()
				st = { ped = ped, hex = msg.ped, clip = msg.clip, requested = -1, bones = {}, owed = 0 }
				vise.log(TAG .. "Miku Miku Beam started")
			end
		elseif st and st.hex == msg.ped then
			finish()
		end
	end
end)

vise.events.on("vi_emotes:pose_status", function(msg)
	if type(msg) ~= "table" then return end
	if msg.cmd == "paused" then paused = msg.value == "1"; return end
	if msg.cmd ~= "prop_reference" or not st or msg.ped ~= st.hex or msg.clip ~= st.clip or msg.tag ~= CLIP_TAG then return end
	local r = Clock.reference(msg)
	if r then st.reference, st.reference_at = r, now end
end)

-- ---- the game ---------------------------------------------------------------------------------------------------------

local function bone(name)
	local index = st.bones[name]
	if index == nil then
		local ok, n = call("PED::GET_PED_BONE_INDEX", "h,u32->i32", st.ped, vise.joaat(name))
		if not ok or type(n) ~= "number" or n < 0 then return nil end
		st.bones[name] = n
		index = n
	end
	local ok, x, y, z = call("ENTITY::GET_WORLD_POSITION_OF_ENTITY_BONE", "h,i32->v3", st.ped, index)
	return if ok and type(x) == "number" then { x, y, z } else nil
end

-- The first thing in the way. GET_SHAPE_TEST_RESULT writes a script vector; its layout is checked by
-- looking for the point that lies on the line, so either packing works.
local function first_hit(from, to)
	local ok, test = call("SHAPETEST::START_EXPENSIVE_SYNCHRONOUS_SHAPE_TEST_LOS_PROBE", "v3,v3,i32,h,i32->i32",
		from[1], from[2], from[3], to[1], to[2], to[3], 1 + 16, st.ped, 7)
	if not ok or type(test) ~= "number" then return nil end
	local hit, at, normal, entity = buffer.create(16), buffer.create(32), buffer.create(32), buffer.create(32)
	local got = call("SHAPETEST::GET_SHAPE_TEST_RESULT", "i32,buf,buf,buf,buf->i32", test, hit, at, normal, entity)
	if not got or buffer.readu32(hit, 0) == 0 then return nil end
	local way, full = norm(sub(to, from)), len(sub(to, from))
	for _, stride in { 4, 8 } do
		local p = { buffer.readf32(at, 0), buffer.readf32(at, stride), buffer.readf32(at, 2 * stride) }
		local d = sub(p, from)
		local along = dot(d, way)
		if along == along and along > 0 and along <= full + 0.5 and len(sub(d, mul(way, along))) < 0.25 then return along end
	end
	return nil
end

-- Peds near the player, from the game's managed array (+0x10 count, +0x28 the 16-byte handles).
local function nearby(native, of)
	local out = {}
	local cell = buffer.create(64)
	if not call(native, "h,buf,i32->", of or st.ped, cell, -1) then return out end
	local addr = buffer.readu32(cell, 4) * 4294967296 + buffer.readu32(cell, 0)
	if addr < 0x10000 then return out end
	local header = vise.memory.read(addr, 0x30)
	if not header then return out end
	local count = buffer.readu32(header, 0x10)
	if buffer.readu32(header, 0x14) ~= 0 or count == 0 or count > 512 then return out end
	local items = vise.memory.read(addr + 0x28, count * 16)
	if not items then return out end
	for i = 0, count - 1 do
		out[#out + 1] = buffer.readstring(items, i * 16, 16)
	end
	return out
end

local logged_push = {}
local fastest = {}

-- Pressure along the beam on one entity; `lift` gets it off the ground so it tumbles instead of sliding.
local function push(h, what, way, dt, force, top, lift)
	local ok, vx, vy, vz = call("ENTITY::GET_ENTITY_VELOCITY", "h,i32->v3", h, -1) -- -1: the whole body, not a bone
	if not ok or type(vx) ~= "number" then return end
	local speed = vx * way[1] + vy * way[2]
	if speed > (fastest[what] or 0) + 20 then
		fastest[what] = speed
		vise.log(string.format(TAG .. "fastest %s so far: %.0f m/s", what, speed))
	end
	if speed >= top then return end
	local more = math.min(force * dt, top - speed)
	local done = call("ENTITY::SET_ENTITY_VELOCITY", "h,v3->", h, vx + way[1] * more, vy + way[2] * more, math.max(vz, if speed < top * 0.5 then lift else vz))
	if not logged_push[what] then
		logged_push[what] = true
		vise.log(string.format(TAG .. "beam pushed a %s: %.1f -> %.1f m/s%s", what, speed, speed + more, if done then "" else " (call failed)"))
	end
end

-- Makes somebody go limp. Read from the game's own code: the request is a type (the name's hash), a shortest and a
-- longest time in milliseconds; "relax" uses nothing else. True once they are limp, or when it has had its chance.
local logged_limp = false
local relax = buffer.create(0x100)
buffer.writeu32(relax, 0, vise.joaat("relax"))
buffer.writei32(relax, 4, 2500)
buffer.writei32(relax, 8, 6000)
local function ragdoll(h, hex)
	local l = limp[hex]
	if not l or now - l.seen > 2 then
		l = { since = now, asked = -1, seen = now }
		limp[hex] = l
		call("PED::SET_PED_CAN_RAGDOLL", "h,b->", h, true)
	end
	l.seen = now
	local ok, down = call("PED::IS_PED_RAGDOLL", "h->b", h)
	if ok and down == true then return true end
	if now - l.asked > 0.4 then
		l.asked = now
		local sent, taken = call("PED::_REQUEST_RAGDOLL_FOR_PED", "h,buf->b", h, relax)
		if not logged_limp then
			logged_limp = true
			vise.log(TAG .. "ragdoll asked for: " .. (if not sent then "call failed, " .. tostring(taken) elseif taken == true then "accepted" else "refused"))
		end
	end
	return now - l.since > 0.3
end

-- The game only lists who is near one ped, so step outwards: ask the furthest person down the beam who is near them.
local farthest = 0
local function look_along(beam)
	local people, vehicles, seen = {}, {}, {}
	local asker, reached = st.ped, 0
	for _ = 1, 8 do
		for list, native in { [people] = "PED::GET_PED_NEARBY_PEDS", [vehicles] = "PED::GET_PED_NEARBY_VEHICLES" } do
			for _, h in nearby(native, asker) do
				local hex = to_hex(h)
				if not seen[hex] and vise.native.handle_valid(h) then
					seen[hex] = true
					list[#list + 1] = h
				end
			end
		end
		local best, best_at = nil, reached + 5 -- somebody further on, not far off the beam's line
		for _, h in people do
			local ok, x, y, z = call("ENTITY::GET_ENTITY_COORDS", "h,b->v3", h, false)
			if not ok or type(x) ~= "number" then continue end
			local d = sub({ x, y, z }, beam.from)
			local along = dot(d, beam.way)
			if along > best_at and along < beam.length + 20 and len(sub(d, mul(beam.way, along))) < 40 then best, best_at = h, along end
		end
		if not best then break end
		asker, reached = best, best_at
	end
	if reached > farthest + 25 then
		farthest = reached
		vise.log(string.format(TAG .. "people found up to %.0f m down the beam (%d people, %d vehicles)", reached, #people, #vehicles))
	end
	return people, vehicles
end

-- Everyone inside the beam is pushed along it every frame (bodies too), and takes the hits owed since the last one.
local function hurt(beam, hits, dt)
	if now - targets_at > 0.25 then
		targets, cars = look_along(beam)
		targets_at = now
	end
	local damage = hits * HIT_DAMAGE
	for _, h in targets do
		local hex = to_hex(h)
		if hex == st.hex or dancing[hex] or not vise.native.handle_valid(h) then continue end
		local okc, x, y, z = call("ENTITY::GET_ENTITY_COORDS", "h,b->v3", h, false)
		if not okc or type(x) ~= "number" then continue end
		local d = sub({ x, y, z }, beam.from)
		local along = dot(d, beam.way)
		if along < 0 or along > beam.length or len(sub(d, mul(beam.way, along))) > REACH + 0.35 then continue end
		local okd, dead = call("ENTITY::IS_ENTITY_DEAD", "h->b", h)
		local gone = okd and dead == true
		local okf, foot = call("PED::IS_PED_ON_FOOT", "h->b", h)
		if gone or (okf and foot == true) then -- not somebody sitting in a car: the car is pushed instead
			-- Limp first, then thrown, then hurt: somebody killed standing up plays a death animation instead.
			local ready = gone or ragdoll(h, hex)
			push(h, "ped", beam.way, dt, PUSH_PED, TOP_PED, LIFT_PED)
			if not ready then continue end
		end
		if gone or damage <= 0 then continue end
		local okh, health = call("ENTITY::GET_ENTITY_HEALTH", "h->i32", h)
		if okh and type(health) == "number" and health > 0 then
			call("ENTITY::SET_ENTITY_HEALTH", "h,i32,i32,u32->", h, math.max(0, health - damage), 0, 0)
			if not logged_hit then
				logged_hit = true
				vise.log(string.format(TAG .. "beam hit a ped: health %d -> %d", health, math.max(0, health - damage)))
			end
		end
	end
end

-- Vehicles are pushed too, lose engine, body and fuel tank health, and blow up once when the engine is gone.
local function hurt_cars(beam, hits, dt)
	local damage = hits * CAR_DAMAGE
	for _, h in cars do
		if not vise.native.handle_valid(h) then continue end
		local okc, x, y, z = call("ENTITY::GET_ENTITY_COORDS", "h,b->v3", h, false)
		if not okc or type(x) ~= "number" then continue end
		local d = sub({ x, y, z }, beam.from)
		local along = dot(d, beam.way)
		if along < 0 or along > beam.length + 2.5 or len(sub(d, mul(beam.way, along))) > REACH + 1.6 then continue end
		push(h, "vehicle", beam.way, dt, PUSH_CAR, TOP_CAR, LIFT_CAR)
		if damage <= 0 then continue end
		local died = false -- the engine gave out on this hit, so a vehicle blows up once
		for _, part in { "ENGINE", "BODY", "PETROL_TANK" } do
			local ok, health = call("VEHICLE::GET_VEHICLE_" .. part .. "_HEALTH", "h->f32", h)
			if not ok or type(health) ~= "number" then continue end
			if part == "ENGINE" then died = health > 0 and health - damage <= 0 end
			if health > 0 then
				call("VEHICLE::SET_VEHICLE_" .. part .. "_HEALTH", "h,f32->", h, math.max(0, health - damage))
				if not logged_car then
					logged_car = true
					vise.log(string.format(TAG .. "beam hit a vehicle: %s health %.2f -> %.2f", part, health, math.max(0, health - damage)))
				end
			end
		end
		if died and len(d) > BLAST_CLEAR then
			call("FIRE::ADD_EXPLOSION", "v3,i32,f32,b,b,f32->", x, y, z, BLAST, BLAST_SIZE, true, false, 0.5)
			vise.log(TAG .. "a vehicle blew up")
		end
	end
end

local function light(p, strength, range)
	call("GRAPHICS::DRAW_LIGHT_WITH_RANGE", "v3,i32,i32,i32,f32,f32->", p[1], p[2], p[3], 25, 242, 217, range, strength)
end

-- ---- each frame ------------------------------------------------------------------------------------------------------

-- While the emote plays she keeps her feet and takes only part of any damage: most of each loss is given back. A hit
-- big enough to kill outright still does.
local logged_armour = false
local function toughen()
	if not st.steady then
		st.steady = true
		call("PED::SET_PED_CAN_RAGDOLL", "h,b->", st.ped, false)
	end
	local ok, health = call("ENTITY::GET_ENTITY_HEALTH", "h->i32", st.ped)
	if not ok or type(health) ~= "number" or health <= 0 then return end
	if not st.health or health >= st.shown then -- the start, or healed
		if not st.health or health > st.shown then st.health = health end
		st.shown = health
		return
	end
	local lost = st.shown - health
	st.health = math.max(health, st.health - lost * (1 - ARMOUR)) -- kept with its fraction, so small hits add up
	st.shown = math.ceil(st.health)
	call("ENTITY::SET_ENTITY_HEALTH", "h,i32,i32,u32->", st.ped, st.shown, 0, 0)
	if not logged_armour then
		logged_armour = true
		vise.log(string.format(TAG .. "armour: lost %d health, put back to %d (was %d)", lost, st.shown, health + lost))
	end
end

vise.on_tick(function(dt)
	view, cam = nil, nil
	table.clear(prims.lines)
	table.clear(prims.images)
	if paused or not st then return end
	now += math.clamp(dt, 0, 0.1)
	if not vise.native.handle_valid(st.ped) then st = nil; return end
	if now - st.requested >= 0.25 then
		st.requested = now
		vise.events.emit("vi_emotes:pose", { cmd = "prop_reference", ped = st.hex, clip = st.clip, tag = CLIP_TAG })
	end
	local r = st.reference
	if not r or now - st.reference_at > 1 then
		if r and now - st.reference_at > 3 then finish() end -- the emote is gone without a word
		return
	end
	toughen()
	local t = Clock.phase(r, now - st.reference_at, { { time = 0, length = r.frames / r.fps } })

	local okp, px, py, pz = call("ENTITY::GET_ENTITY_COORDS", "h,b->v3", st.ped, false)
	if not okp or type(px) ~= "number" then return end
	local okh, facing = call("ENTITY::GET_ENTITY_HEADING", "h->f32", st.ped)
	local okg, above = call("ENTITY::GET_ENTITY_HEIGHT_ABOVE_GROUND", "h->f32", st.ped)
	local feet = { px, py, pz - (if okg and type(above) == "number" and above > 0 and above < 3 then above else 1) }
	local chest = bone("SKEL_Spine3") or { px, py, pz + 0.3 }
	local v = { t = t, feet = feet, chest = chest, facing = if okh and type(facing) == "number" then facing else 0 }

	-- The countdown: each number hangs where it popped in, over the raised hand ("1") or the head.
	local digit, age = 0, 0
	for i, at in COUNT do
		if t >= at and t < at + 1 then digit, age = i, t - at end
	end
	if digit ~= (st.digit or 0) and digit > 0 then
		local l, rr, head = bone("SKEL_L_Hand"), bone("SKEL_R_Hand"), bone("SKEL_Head")
		if digit == 1 and l and rr then st.mark = add(if l[3] > rr[3] then l else rr, { 0, 0, 7 * IN })
		elseif head then st.mark = add(head, { 0, 0, 20 * IN }) end
	end
	st.digit = digit
	if digit > 0 and st.mark then v.digit, v.age, v.mark = digit, age, st.mark end

	-- The beam: level, along the forearms, from between the hands to the first wall.
	if t > GATHER and t < OVER then
		local l, rr, lf, rf = bone("SKEL_L_Hand"), bone("SKEL_R_Hand"), bone("SKEL_L_Forearm"), bone("SKEL_R_Forearm")
		if l and rr and lf and rf then
			local way = add(norm(sub(l, lf)), norm(sub(rr, rf)))
			way[3] = 0
			if len(way) > 0.2 then
				way = norm(way)
				local b = { way = way, charge = ramp(t, GATHER, FIRE) * (1 - ramp(t, FIRE, FIRE + 0.25)),
					power = ramp(t, FIRE, FIRE + 0.12) * (1 - ramp(t, FADING, OVER)), time = t - FIRE, length = RANGE, wall = false }
				b.from = add(mul(add(l, rr), 0.5), mul(way, if b.power > 0 then 5 * IN else 0))
				if b.power > 0 then
					local hit = first_hit(sub(b.from, mul(way, 0.6)), add(b.from, mul(way, RANGE)))
					if hit then b.length, b.wall = math.max(0.05, hit - 0.6), true end
				end
				v.beam = b
				-- Real light on the surroundings, and the damage.
				if b.charge > 0.02 then light(b.from, 6 * b.charge, 2) end
				if b.power > 0.05 then
					local n = math.min(6, math.floor(b.length / 4) + 1)
					for i = 0, n - 1 do light(add(b.from, mul(way, math.min(b.length, i * 4 + 0.5))), 5 * b.power, 4) end
					if b.wall then light(add(b.from, mul(way, b.length - 0.3)), 10 * b.power, 5) end
				end
				if b.power >= 0.5 then
					st.owed += math.clamp(dt, 0, 0.2) * FIRE_RATE / 60
					local hits = math.floor(st.owed)
					st.owed -= hits
					local step = math.clamp(dt, 0, 0.1)
					hurt(b, hits, step)
					hurt_cars(b, hits, step)
				else
					st.owed = 0
				end
			end
		end
	end

	build_frame(v)
end)

-- ---- drawing ---------------------------------------------------------------------------------------------------------

-- Where things land on screen comes from the game itself: GET_SCREEN_COORD_FROM_WORLD_COORD (what the other
-- effect script uses). Projecting every point that way costs a native call each, so each frame the camera's own
-- position and rotation are checked against it: three points (ahead, above, to the right) tell which reading of
-- the rotation is right, the focal length and which way is right. When no reading matches, every point goes
-- through the game's projection instead.
local sx, sy = buffer.create(4), buffer.create(4)
local function game_screen(p)
	buffer.writef32(sx, 0, -1)
	buffer.writef32(sy, 0, -1)
	local ok, seen = call("GRAPHICS::GET_SCREEN_COORD_FROM_WORLD_COORD", "v3,buf,buf->b", p[1], p[2], p[3], sx, sy)
	if not ok or seen ~= true then return nil end
	local x, y = buffer.readf32(sx, 0), buffer.readf32(sy, 0)
	if x ~= x or y ~= y or math.abs(x) > 4 or math.abs(y) > 4 then return nil end
	return x, y
end
local function basis(rx, ry, rz, unit)
	local yaw, pitch, roll = rz * unit, rx * unit, ry * unit
	local cyw, syw, cp, sp = math.cos(yaw), math.sin(yaw), math.cos(pitch), math.sin(pitch)
	local right, fwd, up = { cyw, syw, 0 }, { -syw * cp, cyw * cp, sp }, { syw * sp, -cyw * sp, cp }
	local cr, sr = math.cos(roll), math.sin(roll)
	return fwd, sub(mul(right, cr), mul(up, sr)), add(mul(up, cr), mul(right, sr))
end
local logged_mode = nil
local before = nil -- the camera a frame ago
local lens = nil -- how the last matched frame read the rotation, and its focal length against the camera's own FOV
local function calibrate()
	local okc, cx, cy, cz = call("CAMERA::GET_FINAL_RENDERED_CAM_COORD", "->v3")
	local okr, rx, ry, rz = call("CAMERA::GET_FINAL_RENDERED_CAM_ROT", "i32->v3", 2)
	local okf, fov = call("CAMERA::GET_FINAL_RENDERED_CAM_FOV", "->f32")
	if not okc or type(cx) ~= "number" then return nil end
	local pos = { cx, cy, cz }
	local fallback = 0.5 / math.tan(math.rad(if okf and type(fov) == "number" and fov > 1 and fov < 179 then fov else 50) * 0.5)
	if okr and type(rx) == "number" then
		for _, unit in { math.pi / 180, 1 } do
			local fwd, right, up = basis(rx, ry, rz, unit)
			local ax, ay = game_screen(add(pos, mul(fwd, 10)))
			if ax and math.abs(ax - 0.5) < 0.03 and math.abs(ay - 0.5) < 0.03 then
				local _, uy = game_screen(add(add(pos, mul(fwd, 10)), up))
				local rxs = game_screen(add(add(pos, mul(fwd, 10)), right))
				if uy and rxs then
					local f = (0.5 - uy) * 10 -- focal length, in screen heights
					if f < 0 then up, f = mul(up, -1), -f end
					local across = (rxs - 0.5) * 10
					if across < 0 then right, across = mul(right, -1), -across end
					if f > 0.05 and across > 0.01 then
						if logged_mode ~= "math" then logged_mode = "math"; vise.log(TAG .. "projection: camera rotation read in " .. (if unit == 1 then "radians" else "degrees")) end
						lens = { unit = unit, fy = f / fallback, fx = across / fallback }
						return { mode = "math", pos = pos, fwd = fwd, right = right, up = up, fy = f, fx = across }
					end
				end
			end
		end
	end
	-- While the camera turns fast the game's projection is a frame ahead of the rotation and the check above misses:
	-- keep the reading that worked, so the effects do not jump between two ways of placing them.
	if lens and okr and type(rx) == "number" then
		local fwd, right, up = basis(rx, ry, rz, lens.unit)
		return { mode = "math", pos = pos, fwd = fwd, right = right, up = up, fy = lens.fy * fallback, fx = lens.fx * fallback }
	end
	if logged_mode ~= "native" then logged_mode = "native"; vise.log(TAG .. "projection: through the game for every point") end
	return { mode = "native", pos = pos, fy = fallback, fx = fallback / aspect }
end

-- Screen position (0..1 of width and height) and distance of a world point.
local function project(p)
	local d = sub(p, cam.pos)
	if cam.mode == "math" then
		local z = dot(d, cam.fwd)
		if z < 0.2 then return nil end
		return 0.5 + dot(d, cam.right) * cam.fx / z, 0.5 - dot(d, cam.up) * cam.fy / z, z
	end
	local x, y = game_screen(p)
	if not x then return nil end
	return x, y, math.max(0.2, len(d))
end
-- A world line, `width` metres wide (cut at the camera's near plane when the camera's axes are known).
local function line(a, b, width, color, alpha)
	if alpha <= 0.003 then return end
	if cam.mode == "math" then
		local za, zb = dot(sub(a, cam.pos), cam.fwd), dot(sub(b, cam.pos), cam.fwd)
		if za < 0.2 and zb < 0.2 then return end
		if za < 0.2 then a = add(a, mul(sub(b, a), (0.2 - za) / (zb - za))) end
		if zb < 0.2 then b = add(b, mul(sub(a, b), (0.2 - zb) / (za - zb))) end
	end
	local x1, y1, z1 = project(a)
	local x2, y2, z2 = project(b)
	if not x1 or not x2 then return end
	local n = #prims.lines
	prims.lines[n + 1] = { x1, y1, x2, y2, width * cam.fy * 2 / (z1 + z2), color, math.clamp(alpha, 0, 1) }
end
-- A camera-facing sprite `size` metres across.
local function sprite(name, p, size, alpha)
	if alpha <= 0.003 then return end
	local x, y, z = project(p)
	if not x then return end
	local n = #prims.images
	prims.images[n + 1] = { name, x, y, size * cam.fy / z, math.clamp(alpha, 0, 1) }
end
local function ahead() return cam.fwd or norm(sub(view and view.chest or cam.pos, cam.pos)) end
local function around(v, degrees, radius)
	local h = v.facing + math.rad(degrees) -- GTA VI's headings are in radians
	return add(v.feet, { -math.sin(h) * radius, math.cos(h) * radius, 0 })
end
local function ring(center, radius, width, color, alpha)
	local last = nil
	for i = 0, 40 do
		local a = i / 40 * math.pi * 2
		local p = add(center, { math.cos(a) * radius, math.sin(a) * radius, 0.03 })
		if last then line(last, p, width, color, alpha) end
		last = p
	end
end
-- A block of equalizer bars standing on the floor, across `side`.
local function bars(base, side, half, height, t, block, alpha)
	for i = 0, 15 do
		local h = 0.3 + 0.65 * math.abs(math.sin(t * (2 + hash(i + block * 16) * 5) + hash(i + block * 16 + 3) * 6.28))
		local p = add(base, mul(side, (i / 15 * 2 - 1) * half))
		line(p, add(p, { 0, 0, h * height }), half * 0.09, TEAL, alpha * 0.85)
		line(add(p, { 0, 0, h * height - 0.03 }), add(p, { 0, 0, h * height }), half * 0.11, WHITE, alpha * 0.6)
	end
end

local function draw_stage(v)
	local t = v.t
	local show = ramp(t, 5.3, 5.6) * (1 - ramp(t, 9.5, 9.8))
	local burst = bump(t, 5.2, 5.3, 5.65)
	-- Rings of light on the floor.
	if show > 0 then
		ring(v.feet, 30 * IN, 0.05, TEAL, show * 0.45)
		ring(v.feet, 42 * IN, 0.07, TEAL, show * 0.8)
		ring(v.feet, 50 * IN, 0.05, TEAL, show * 0.55)
	end
	if burst > 0 then
		local r = (10 + math.max(0, t - 5.25) * 180) * IN
		ring(v.feet, r, 0.18, TEAL, burst * 0.6)
		ring(v.feet, r, 0.06, PINK, burst * 0.5)
	end
	-- Spotlights on the floor round her, swivelling.
	local spots = ramp(t, 5.25, 5.45) * (1 - ramp(t, 9.5, 9.8))
	if spots > 0 then
		for i, a in { -130, -70, -20, 20, 70, 130 } do
			local base = around(v, a, 80 * IN)
			local inward = norm(sub(v.feet, base))
			local side = { -inward[2], inward[1], 0 }
			local dir = norm(add(add({ 0, 0, 1 }, mul(inward, 0.35 + 0.2 * math.sin(t * 0.9 + i))), mul(side, 0.35 * math.sin(t * 1.3 + i * 1.7))))
			local top = add(base, mul(dir, 260 * IN))
			line(base, top, 0.9, TEAL, spots * 0.10)
			line(base, add(base, mul(dir, 140 * IN)), 0.45, TEAL, spots * 0.14)
			line(base, add(base, mul(dir, 60 * IN)), 0.12, WHITE, spots * 0.35)
			sprite("flash", base, 0.5, spots * 0.7)
		end
	end
	-- Equalizer: one block sweeping round her before the beam, then blocks standing round her.
	local sweep = bump(t, 3.9, 4.1, 5.2)
	if sweep > 0 then
		local a = 70 - 270 * ramp(t, 3.9, 5.2)
		local base = around(v, a, 35 * IN)
		local h = v.facing + math.rad(a)
		bars(base, { math.cos(h), math.sin(h), 0 }, 26 * IN, 40 * IN, t, 0, sweep)
	end
	if show > 0 then
		for i, a in { -150, -110, -60, 60, 110, 150 } do
			local h = v.facing + math.rad(a)
			bars(around(v, a, 55 * IN), { math.cos(h), math.sin(h), 0 }, 14 * IN, 24 * IN, t, i, show)
		end
	end
	-- The big star behind her, the small ones round her.
	local big = ramp(t, 5.55, 5.8) * (1 - ramp(t, 8.2, 8.45))
	if big > 0 then sprite("star_big", add(add(v.chest, { 0, 0, 12 * IN }), mul(ahead(), 25 * IN)), 96 * IN, big * 0.55) end
	local little = ramp(t, 5.6, 5.9) * (1 - ramp(t, 9.4, 9.7))
	if little > 0 then
		local place = { { -40, 55, 70 }, { -75, 62, 40 }, { -120, 50, 85 }, { -160, 58, 55 }, { 160, 60, 75 },
			{ 120, 52, 45 }, { 75, 66, 88 }, { 35, 58, 60 }, { -15, 70, 95 }, { 15, 64, 30 } }
		for i, p in place do
			local pop = ramp(t, 5.6 + (i - 1) * 0.04, 5.8 + (i - 1) * 0.04) * little
			local size = (8.5 + ((i - 1) % 3) * 2) * 2 * IN
			sprite("star_small", add(around(v, p[1], p[2] * IN), { 0, 0, (p[3] + math.sin(t * 3 + i) * 3) * IN }), size, pop)
		end
	end
	-- The burst when it fires, and the ring of bars round her chest at the close.
	local rays = bump(t, 5.25, 5.4, 6.0) + 0.6 * bump(t, 8.2, 8.5, 9.7)
	local close = bump(t, 8.2, 8.4, 9.6)
	local spin = (t * 2) % (math.pi * 2)
	if rays > 0 then sprite(string.format("rays_%02d", math.floor(spin / (math.pi * 2) * 16) % 16), v.chest, 140 * IN, math.min(1, rays)) end
	if close > 0 then sprite(string.format("ring_%02d", math.floor(((t * 2) % 2) / 2 * 16) % 16), v.chest, 140 * IN, close) end
	if burst > 0 then sprite("flash", v.chest, 80 * IN, burst) end
end

-- Colour across the beam, as in the MW3 version's shader: x = 0 in the middle, 1 at the edge, beyond that its glow.
local function smooth(a, b, x)
	local t = math.clamp((x - a) / (b - a), 0, 1)
	return t * t * (3 - 2 * t)
end
local function profile(x)
	local core, edge = 1 - smooth(0.36, 0.62, x), smooth(0.68, 0.84, x)
	local out = {}
	for i = 1, 3 do
		local v = TEAL[i] + (1 - TEAL[i]) * core
		out[i] = v + (PINK[i] - v) * edge
	end
	if x <= 1 then return out, 1 end
	local far = math.clamp((x - 1.1) / 0.9, 0, 1) -- the glow goes from pink to teal
	for i = 1, 3 do out[i] = PINK[i] + (TEAL[i] - PINK[i]) * far end
	return out, 0.62 * math.exp(-(x - 1) * 2.3)
end
-- The beam as thin strands side by side, each its own colour, so there are no steps along it or bands across it.
local ACROSS, ALONG, GLOW = 64, 14, 2.6
local across = {}
for i = 0, ACROSS - 1 do
	local x = ((i + 0.5) / ACROSS * 2 - 1) * GLOW
	local color, alpha = profile(math.abs(x))
	across[#across + 1] = { x, color, alpha }
end
table.sort(across, function(p, q) return math.abs(p[1]) > math.abs(q[1]) end) -- the middle goes on top
local function strands(b)
	local from, to = b.from, add(b.from, mul(b.way, b.length))
	if cam.mode == "math" then -- cut at the camera's near plane
		local za, zb = dot(sub(from, cam.pos), cam.fwd), dot(sub(to, cam.pos), cam.fwd)
		if za < 0.25 and zb < 0.25 then return end
		if za < 0.25 then from = add(from, mul(sub(to, from), (0.25 - za) / (zb - za))) end
		if zb < 0.25 then to = add(to, mul(sub(from, to), (0.25 - zb) / (za - zb))) end
	end
	local x0, y0, z0 = project(from)
	local x1, y1, z1 = project(to)
	if not x0 or not x1 then return end
	local px, py = -(y1 - y0), (x1 - x0) * aspect -- square to the beam on screen
	local l = math.sqrt(px * px + py * py)
	if l < 1e-4 then px, py, l = 1, 0, 1 end
	px, py = px / l, py / l
	local start = dot(sub(from, b.from), b.way)
	local part = len(sub(to, from))
	local points = {}
	for k = 0, ALONG do -- evenly spaced on screen
		local u = k / ALONG
		local t = (u / z1) / ((1 - u) / z0 + u / z1)
		local s = start + part * t
		local z = z0 + (z1 - z0) * t
		local run = s / IN * 0.045 - b.time * 26
		local wave = 1 + math.sin(run) * 0.06 + math.sin(run * 2.7 + 1.3) * 0.05
		local half = RADIUS * b.power * (0.45 + 0.55 * math.clamp(s / IN / 45, 0, 1)) * wave * cam.fy / z
		points[k] = { x0 + (x1 - x0) * u, y0 + (y1 - y0) * u, half }
	end
	for _, strand in across do
		local x, color, alpha = strand[1], strand[2], strand[3] * b.power
		for k = 1, ALONG do
			local p, q = points[k - 1], points[k]
			local thick = (p[3] + q[3]) * GLOW / ACROSS * (if alpha > 0.9 then 1.5 else 1)
			local n = #prims.lines
			prims.lines[n + 1] = { p[1] + px * x * p[3] / aspect, p[2] + py * x * p[3], q[1] + px * x * q[3] / aspect, q[2] + py * x * q[3], thick, color, alpha }
		end
	end
end

local function draw_beam(b)
	if b.charge > 0.02 and b.power < 0.05 then sprite("flash", b.from, (6 + 18 * b.charge) * IN, b.charge) end
	if b.power <= 0.01 then return end
	strands(b)
	sprite("flash", b.from, (8 + 10 * b.power) * IN, b.power)
	if b.wall then sprite("flash", add(b.from, mul(b.way, b.length)), (60 + 12 * math.sin(b.time * 47)) * IN, b.power) end
end

local function draw_count(v)
	local frame = math.clamp(math.floor(v.age / 0.05), 0, 19)
	local pillar = bump(v.age, 0.78, 0.81, 0.87)
	if pillar > 0 then
		line(sub(v.mark, { 0, 0, 30 * IN }), add(v.mark, { 0, 0, 600 * IN }), 0.25, TEAL, pillar * 0.5)
		line(sub(v.mark, { 0, 0, 30 * IN }), add(v.mark, { 0, 0, 600 * IN }), 0.06, WHITE, pillar)
	end
	sprite(string.format("count_%d_%02d", v.digit, frame), v.mark, 64 * IN, 1)
end

-- The vi-miku-fx plugin draws all of this with real light at the screen's own resolution. It gets every frame's numbers and
-- answers while its picture is on screen; until it does, or without it, what follows here is drawn instead.
local drawn_at, announced = -10, false
vise.events.on("vi_emotes:miku_status", function(msg)
	if type(msg) ~= "table" or msg.drawn ~= true then return end
	drawn_at = now
	if not announced then
		announced = true
		vise.log(TAG .. "drawn by the vi-miku-fx plugin, " .. (if msg.world then "in the world" else "on top of the game"))
	end
end)
local function send(v, seen) -- inches from the camera, in the order the plugin reads them
	local n = {}
	local function put(...) for _, x in { ... } do n[#n + 1] = math.round(x * 10000) / 10000 end end
	local function place(p) local d = mul(sub(p or cam.pos, cam.pos), 1 / IN); put(d[1], d[2], d[3]) end
	local function axis(a) put(a[1], a[2], a[3]) end
	local b = v.beam
	axis(cam.right) axis(cam.up) axis(cam.fwd) axis(mul(cam.pos, 1 / IN))
	put(cam.fx, cam.fy, v.t, v.facing)
	place(v.feet) place(v.chest)
	put(if b then 1 else 0, if b and b.wall then 1 else 0, if b then b.charge else 0, if b then b.power else 0, if b then b.time else 0, if b then b.length / IN else 0)
	place(b and b.from) axis(if b then b.way else { 0, 1, 0 })
	put(v.digit or 0, v.age or 0)
	place(v.mark)
	-- The camera as the game last drew with it, and how near and far it sees.
	axis(seen.right) axis(seen.up) axis(seen.fwd) axis(mul(seen.pos, 1 / IN))
	local okn, near = call("CAMERA::GET_FINAL_RENDERED_CAM_NEAR_CLIP", "->f32")
	local okf, far = call("CAMERA::GET_FINAL_RENDERED_CAM_FAR_CLIP", "->f32")
	put(if okn and type(near) == "number" then near / IN else 0, if okf and type(far) == "number" then far / IN else 0)
	vise.events.emit("vi_emotes:miku", { v = n })
end

build_frame = function(v)
	table.clear(prims.lines)
	table.clear(prims.images)
	cam = calibrate()
	if not cam then return end
	-- The camera read here is the last frame's, and this is drawn over the next one: carry its movement on by a frame.
	local seen = { pos = cam.pos, fwd = cam.fwd, right = cam.right, up = cam.up }
	if cam.mode == "math" and before and len(sub(cam.pos, before.pos)) < 2 and dot(cam.fwd, before.fwd) > 0.9 then
		cam.pos = add(cam.pos, sub(cam.pos, before.pos))
		for _, k in { "fwd", "right", "up" } do cam[k] = norm(add(cam[k], sub(cam[k], before[k]))) end
	end
	before = if cam.mode == "math" then seen else nil
	view = v
	if cam.mode == "math" then
		send(v, seen)
		if now - drawn_at < 1 then return end
	end
	draw_stage(v)
	if v.beam then draw_beam(v.beam) end
	if v.digit then draw_count(v) end
end

vise.ui.on_hud(function()
	if paused or not st then return end
	local ok, w, h = pcall(vise.ui.viewport_size)
	if not ok or not w or w <= 0 or h <= 0 then return end
	aspect = w / h
	for _, l in prims.lines do
		local c = l[6]
		vise.ui.draw_line(l[1] * w, l[2] * h, l[3] * w, l[4] * h, c[1], c[2], c[3], l[7], math.clamp(l[5] * h, 1, h))
	end
	for _, m in prims.images do
		local size = m[4] * h
		if size >= 1 and size < h * 3 then
			vise.ui.draw_image(SPRITES .. m[1] .. ".png", m[2] * w - size * 0.5, m[3] * h - size * 0.5, size, size, 1, 1, 1, m[5])
		end
	end
end)

vise.on_unload(function()
	finish()
	view, cam = nil, nil
	table.clear(dancing)
end)

vise.log(TAG .. "ready: Miku Miku Beam countdown, show, beam and damage")
