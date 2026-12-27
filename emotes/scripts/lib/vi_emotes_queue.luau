-- VI Emotes: moving group emotes (Toony Stride and its queue), split out of vi_emotes.luau (VISE loads a script
-- file up to 256 KiB). vi_emotes.luau calls it once with its shared table vx and the helpers / state it needs:
--   require("vi_emotes_queue")(vx, { call, coords, heading, flag, pose_play, TAG, current(), walking(), clock() })
return function(vx, E)
    local call, coords, heading, flag, pose_play, TAG = E.call, E.coords, E.heading, E.flag, E.pose_play, E.TAG

    -- Moving group emotes (Toony Stride: Fortnite's followers walk along with the leader). While you walk, every
    -- partner plays its role clip's _move version on your clock and is carried along: single-file roles (trail)
    -- on your own path, the others on their spot around you. Height: the ground under it plus the root height the
    -- game's physics keeps that ped at (p.rh, measured when it stood still; yours, vx.player_rh, until then), so
    -- feet neither sink nor float. When you stop they glide the last few cm onto their spots for a moment
    -- (vx.group_settle_until), then dance on the spot again and are frozen there.
    vx.group_moving = false
    vx.group_settle_until = 0
    vx.player_rh = nil
    vx.MOVE_TAU = 0.12 -- s: how closely the partners follow their moving spots
    vx.TRAIL_STEP = 0.08 -- m between trail points
    vx.TRAIL_MAX = 900 -- points: 72 m of path, enough for a 50-person Toony Stride queue
    vx.QUEUE_K = 0.97 -- queue (trail) spacing scale: Fortnite metres -> GTA, the same for every place in the line
    vx.ANKLE_REF = 0.095 -- m: a GTA ankle bone above the ground when standing, when a ped's own is unknown

    -- the lower of a ped's two ankle bones (world z); bone indices kept on p
    function vx.foot_min_z(h: string, p): number?
        local bl, br = if p then p.bi_l else nil, if p then p.bi_r else nil
        if not bl then
            local ok1, a = call("PED::GET_PED_BONE_INDEX", "h,u32->i32", h, vise.joaat("SKEL_L_Foot"))
            local ok2, b = call("PED::GET_PED_BONE_INDEX", "h,u32->i32", h, vise.joaat("SKEL_R_Foot"))
            if not ok1 or not ok2 or type(a) ~= "number" or type(b) ~= "number" or a < 0 or b < 0 then
                return nil
            end
            bl, br = a, b
            if p then
                p.bi_l, p.bi_r = a, b
            end
        end
        local oka, _, _, za = call("ENTITY::GET_WORLD_POSITION_OF_ENTITY_BONE", "h,i32->v3", h, bl)
        local okb, _, _, zb = call("ENTITY::GET_WORLD_POSITION_OF_ENTITY_BONE", "h,i32->v3", h, br)
        if not oka or not okb or type(za) ~= "number" or type(zb) ~= "number" or za == 0 or zb == 0 then
            return nil
        end
        return math.min(za, zb)
    end

    -- the point `dist` metres back along the trail from (px, py), and the way the path runs there (people joining
    -- a standing queue take their place in it, not a spot straight behind you)
    function vx.trail_point(px: number, py: number, dist: number): (number, number, number, number)
        local tr = vx.trail :: any
        local ax, ay = px, py
        local left = dist
        local lfx, lfy = 0.0, 1.0
        for i = 1, #tr do
            local b = tr[i]
            local sx, sy = b.x - ax, b.y - ay
            local sl = math.sqrt(sx * sx + sy * sy)
            if sl > 1e-4 then
                lfx, lfy = -sx / sl, -sy / sl
                if sl >= left then
                    local u = left / sl
                    return ax + sx * u, ay + sy * u, lfx, lfy
                end
                left -= sl
            end
            ax, ay = b.x, b.y
        end
        return ax - lfx * left, ay - lfy * left, lfx, lfy
    end

    -- the ground under (x, y), looking down from a metre above z (nil when the game finds none)
    function vx.ground_z(x: number, y: number, z: number): number?
        local zbuf, nbuf = buffer.create(4), buffer.create(16)
        local ok, hit = call("MISC::GET_GROUND_Z_AND_NORMAL_FOR_3D_COORD", "v3,buf,buf->b", x, y, z + 1.0, zbuf, nbuf)
        if ok and hit == true then
            local g = buffer.readf32(zbuf, 0)
            if g == g and math.abs(g - z) < 3.0 then
                return g
            end
        end
        return nil
    end

    -- the trail at the start of a walk: from you back through the partners where they stand (role order), then
    -- straight on, so nobody jumps onto a line it is not on
    function vx.trail_seed(px: number, py: number, pz: number, fx: number, fy: number)
        local tr = { { x = px, y = py, z = pz } }
        local emote = vx.partner_emote
        local order = {}
        for _, h in ipairs(vx.partner_list) do
            local p = vx.partners[h]
            local role = if p and emote then emote.group[p.role] else nil
            if p and role and role.trail then
                table.insert(order, { d = -(tonumber(role.y) or 0), p = p })
            end
        end
        table.sort(order, function(u, v)
            return u.d < v.d
        end)
        local lx, ly, dx, dy = px, py, -fx, -fy
        for _, o in ipairs(order) do
            local sx, sy = o.p.tx - lx, o.p.ty - ly
            local sl = math.sqrt(sx * sx + sy * sy)
            if sl > 0.05 then
                table.insert(tr, { x = o.p.tx, y = o.p.ty, z = pz })
                lx, ly, dx, dy = o.p.tx, o.p.ty, sx / sl, sy / sl
            end
        end
        for i = 1, 30 do
            table.insert(tr, { x = lx + dx * i * 0.1, y = ly + dy * i * 0.1, z = pz })
        end
        vx.trail = tr
    end

    function vx.group_move_set(ped: string, on: boolean)
        local emote = vx.partner_emote
        if on and (not emote or E.current() ~= emote or not emote.walk or #vx.partner_list == 0) then
            return
        end
        if on == vx.group_moving then
            if not on and emote and E.current() == emote and emote.walk and vx.group_fr then
                -- walked with nobody along yet: people who join now take spots around where you stopped
                vx.group_fr = vx.group_frame(ped) or vx.group_fr
            end
            return
        end
        vx.group_moving = on
        if not emote then
            return
        end
        if on then
            vx.trail = nil -- seeded from where everyone stands on the first step
            vx.group_settle_until = 0
            vx.my_fs, vx.ft_n, vx.me_bones = {}, 0, nil -- feet samples: walking ones only
            for _, h in ipairs(vx.partner_list) do
                local p = vx.partners[h]
                if p then
                    p.fs = nil
                end
            end
        else
            vx.group_settle_until = E.clock() + 0.7
        end
        for _, h in ipairs(vx.partner_list) do
            local p = vx.partners[h]
            local role = if p then emote.group[p.role] else nil
            if p and role then
                local clip = tostring(role.clip)
                if on then
                    -- stays frozen while carried (group_move_tick moves it): an unfrozen ped moved every frame
                    -- goes into GTA's in-air state (fall pose under the clip: feet up, toes pointing up)
                    p.frozen = false
                    p.mv_t = 0.0
                    p.freeze_at = math.huge
                    call("ENTITY::FREEZE_ENTITY_POSITION", "h,b->", h, true)
                    pose_play(h, clip .. "_move", { sync = "1", sync_clip = emote.pose .. "_move", fixed_facing = "1", blend = vx.WALK_BLEND })
                else
                    pose_play(h, clip, { sync = "1", sync_clip = emote.pose, fixed_facing = "1", blend = vx.WALK_BLEND })
                    -- frozen once it has glided onto its spot (group_move_tick keeps carrying it until then)
                    p.freeze_at = vx.group_settle_until + 0.05
                end
            end
        end
        if not on then
            -- the formation now stands where you stopped (people who join later take spots around here)
            local nfr = vx.group_frame(ped)
            if nfr then
                vx.group_fr = nfr
            end
        end
        vise.log(TAG .. string.format("group %s: %d partner(s) %s", tostring(emote.pose), #vx.partner_list,
            if on then "walk with you" else "stop with you"))
    end

    function vx.group_move_tick(ped: string, step: number)
        local emote = vx.partner_emote
        local settling = not vx.group_moving and E.clock() < vx.group_settle_until
        if not emote or E.current() ~= emote or not ((vx.group_moving and E.walking()) or settling) then
            return
        end
        local px, py, pz = coords(ped)
        local fr = vx.group_fr
        if not px or not fr then
            return
        end
        local hd = heading(ped)
        local fx, fy, rx, ry = vx.ped_basis(ped, -math.sin(hd), math.cos(hd))
        local ease = 1.0 - math.exp(-step / vx.MOVE_TAU)
        -- your own root height above the ground, as physics keeps it (10x a second)
        vx.player_rh_t = (vx.player_rh_t or 0.0) - step
        if vx.player_rh_t <= 0 then
            vx.player_rh_t = 0.1
            local g = vx.ground_z(px, py :: number, pz :: number)
            if g and (pz :: number) - g > 0.6 and (pz :: number) - g < 1.4 then
                vx.player_rh = (pz :: number) - g
            end
        end
        -- single-file roles (trail = true) walk on your path: the trail is where you were, newest first
        if not vx.trail then
            vx.trail_seed(px, py :: number, pz :: number, fx, fy)
        end
        local tr = vx.trail :: any
        if (px - tr[1].x) ^ 2 + ((py :: number) - tr[1].y) ^ 2 > vx.TRAIL_STEP * vx.TRAIL_STEP then
            table.insert(tr, 1, { x = px, y = py :: number, z = pz :: number })
            if #tr > vx.TRAIL_MAX then
                table.remove(tr)
            end
        end
        -- every queue spot on the trail in ONE walk along it (a 50-person line would walk it 50 times)
        local want = {}
        for _, h in ipairs(vx.partner_list) do
            local p = vx.partners[h]
            local role = if p then emote.group[p.role] else nil
            if p and role and role.trail and not p.frozen then
                -- one spacing for the whole line (each partner's own size would let neighbours overlap)
                table.insert(want, { p = p, d = math.max(0.3, -(tonumber(role.y) or 0) * vx.QUEUE_K) })
            end
        end
        if #want > 0 then
            table.sort(want, function(u, v)
                return u.d < v.d
            end)
            local ax, ay, az = px, py :: number, pz :: number
            local walked, wi = 0.0, 1
            local lfx, lfy = fx, fy
            for i = 1, #tr do
                local b = tr[i]
                local sx, sy = b.x - ax, b.y - ay
                local sl = math.sqrt(sx * sx + sy * sy)
                if sl > 1e-4 then
                    lfx, lfy = -sx / sl, -sy / sl
                    while wi <= #want and want[wi].d <= walked + sl do
                        local u = (want[wi].d - walked) / sl
                        want[wi].p.tw = { ax + sx * u, ay + sy * u, az + (b.z - az) * u, lfx, lfy }
                        wi += 1
                    end
                    walked += sl
                end
                ax, ay, az = b.x, b.y, b.z
                if wi > #want then
                    break
                end
            end
            -- past the end of the trail: on along its last direction
            while wi <= #want do
                local extra = want[wi].d - walked
                want[wi].p.tw = { ax - lfx * extra, ay - lfy * extra, az, lfx, lfy }
                wi += 1
            end
        end
        local my_rh = vx.player_rh or 1.0
        -- feet samples: you and every partner at the same moments, 10x a second; a window is 12 of them (1.2 s)
        local function low_mean(t): number?
            if not t or #t < 6 then
                return nil
            end
            local s = table.clone(t)
            table.sort(s)
            local k = math.max(1, #s // 4)
            local sum = 0.0
            for i = 1, k do
                sum += s[i]
            end
            return sum / k
        end
        vx.ft_t = (vx.ft_t or 0.1) - step
        local ft_sample = vx.ft_t <= 0
        local ft_window = false
        local my_low = nil
        if ft_sample then
            vx.ft_t = 0.1
            vx.ft_n = (vx.ft_n or 0) + 1
            ft_window = vx.ft_n % 12 == 0
            vx.me_bones = vx.me_bones or {}
            local fz = vx.foot_min_z(ped, vx.me_bones)
            if fz and vx.player_rh then
                local fs = vx.my_fs or {}
                vx.my_fs = fs
                table.insert(fs, fz - ((pz :: number) - vx.player_rh))
                if #fs > 12 then
                    table.remove(fs, 1)
                end
            end
            if ft_window then
                my_low = low_mean(vx.my_fs)
            end
        end
        local adj_ease = 1.0 - math.exp(-step / 0.8)
        for _, h in ipairs(vx.partner_list) do
            local p = vx.partners[h]
            local role = if p then emote.group[p.role] else nil
            if p and role and not p.frozen then
                local x = (tonumber(role.x) or 0) * p.k
                local y = (tonumber(role.y) or 0) * p.k
                local wx = px + rx * x + fx * y
                local wy = (py :: number) + ry * x + fy * y
                local wz0 = pz :: number
                local tfx, tfy = fx, fy
                if role.trail and p.tw then
                    wx, wy, wz0, tfx, tfy = p.tw[1], p.tw[2], p.tw[3], p.tw[4], p.tw[5]
                end
                -- feet on the ground, as yours are: 10x a second its lower foot's height above its ground is noted
                -- (at the same moments as yours); every 1.2 s the planted level (the mean of the lowest quarter) is
                -- compared with yours, each against its own standing ankle height. Half the difference goes into
                -- rh_adj, and the height follows rh_adj slowly (rh_adj_s, 0.8 s): a sudden 1-3 cm correction every
                -- window, from a minimum of only six samples, made the partners hop.
                if p.gz and ft_sample then
                    local fz = vx.foot_min_z(h, p)
                    if fz then
                        local fs = p.fs or {}
                        p.fs = fs
                        table.insert(fs, fz - p.gz)
                        if #fs > 12 then
                            table.remove(fs, 1)
                        end
                    end
                    if ft_window and my_low and vx.group_moving then
                        local theirs = low_mean(p.fs)
                        if theirs then
                            local err = (theirs - (p.ankle0 or vx.ANKLE_REF)) - (my_low - vx.ANKLE_REF)
                            if math.abs(err) > 0.01 then
                                p.rh_adj = math.clamp((p.rh_adj or 0.0) - err * 0.5, -0.15, 0.15)
                            end
                        end
                    end
                end
                p.rh_adj_s = (p.rh_adj_s or p.rh_adj or 0.0) + ((p.rh_adj or 0.0) - (p.rh_adj_s or p.rh_adj or 0.0)) * adj_ease
                local rh = (p.rh or my_rh) + p.rh_adj_s
                -- the ground under the spot (10x a second); until it is known, your ground level
                p.mv_t = (p.mv_t or 0.0) - step
                if p.mv_t <= 0 then
                    p.mv_t = 0.1
                    local g = vx.ground_z(wx, wy, wz0 - my_rh + rh)
                    if g and math.abs(g - (wz0 - my_rh)) <= 0.8 then
                        p.gz = g
                    elseif not g then
                        p.gz = wz0 - my_rh
                    end
                end
                local wz = (p.gz or (wz0 - my_rh)) + rh
                local far = (wx - p.tx) ^ 2 + (wy - p.ty) ^ 2 > 2.5 * 2.5
                local a = if far then 1.0 else ease
                p.tx += (wx - p.tx) * a
                p.ty += (wy - p.ty) * a
                p.tz += (wz - p.tz) * (if far then 1.0 else ease)
                local th
                if role.trail then
                    -- face along the path: heading from its forward vector, in the game's own turning sense
                    th = (if fr.ys > 0 then math.atan2(-tfx, tfy) else math.atan2(tfx, tfy)) % (2 * math.pi)
                    p.fx, p.fy = tfx, tfy
                else
                    th = (hd + fr.ys * math.rad(tonumber(role.yaw) or 0)) % (2 * math.pi)
                    local ryaw = fr.ys * math.rad(tonumber(role.yaw) or 0)
                    p.fx = fx * math.cos(ryaw) - fy * math.sin(ryaw)
                    p.fy = fx * math.sin(ryaw) + fy * math.cos(ryaw)
                end
                local dh = (th - p.heading + 3 * math.pi) % (2 * math.pi) - math.pi
                p.heading = (p.heading + dh * a) % (2 * math.pi)
                p.tx_base, p.ty_base = p.tx, p.ty
                -- moved while frozen (no physics: never "in the air"); if the game refuses to move a frozen ped,
                -- it is let go for the move and frozen again
                if p.mv_unfreeze then
                    call("ENTITY::FREEZE_ENTITY_POSITION", "h,b->", h, false)
                elseif not p.mv_held then
                    call("ENTITY::FREEZE_ENTITY_POSITION", "h,b->", h, true)
                    p.mv_held = true
                end
                call("ENTITY::SET_ENTITY_COORDS_NO_OFFSET", "h,v3,b,b,b,f32->", h, p.tx, p.ty, p.tz, false, false, false, 0.0)
                call("ENTITY::SET_ENTITY_HEADING", "h,f32->", h, p.heading)
                if p.mv_unfreeze then
                    call("ENTITY::FREEZE_ENTITY_POSITION", "h,b->", h, true)
                end
                p.mv_chk = (p.mv_chk or 0.5) - step
                if p.mv_chk <= 0 then
                    p.mv_chk = 0.5
                    local cx, cy = coords(h)
                    if cx and not p.mv_unfreeze and (cx - p.tx) ^ 2 + ((cy :: number) - p.ty) ^ 2 > 0.3 * 0.3 then
                        p.mv_unfreeze = true
                        vise.log(TAG .. string.format("group move: partner %d did not move while frozen (%.2f m off): unfreeze per step", p.role,
                            math.sqrt((cx - p.tx) ^ 2 + ((cy :: number) - p.ty) ^ 2)))
                    end
                end
            end
        end
        -- every 3 s while walking: how high the feet are above the ground (you and each partner), for the log
        vx.mv_diag_t = (vx.mv_diag_t or 0.0) + step
        if vx.group_moving and vx.mv_diag_t >= 3.0 then
            vx.mv_diag_t = 0.0
            local function feet(h: string): string
                local _, _, lz = vx.bone_at(h, "SKEL_L_Foot")
                local _, _, rz = vx.bone_at(h, "SKEL_R_Foot")
                local x, y, z = coords(h)
                if not lz or not rz or not x then
                    return "?"
                end
                local g = vx.ground_z(x, y :: number, z :: number)
                if not g then
                    return "?"
                end
                return string.format("feet %+.2f root %.2f%s", math.min(lz :: number, rz :: number) - g, (z :: number) - g,
                    if flag("ENTITY::IS_ENTITY_IN_AIR", h) then " IN AIR" else "")
            end
            local parts = { "you " .. feet(ped) }
            for i, h in ipairs(vx.partner_list) do
                local p = vx.partners[h]
                if p and i <= 6 then
                    table.insert(parts, string.format("#%d %s (rh %s adj %+.3f ankle %s)", p.role, feet(h),
                        if p.rh then string.format("%.2f", p.rh) else "-", p.rh_adj or 0.0,
                        if p.ankle0 then string.format("%.3f", p.ankle0) else "-"))
                end
            end
            if #vx.partner_list > 6 then
                table.insert(parts, `+{#vx.partner_list - 6} more`)
            end
            vise.log(TAG .. "group move: " .. table.concat(parts, ", "))
        end
    end

    -- Conga Line (the wheel's Conga key): with a moving emote on (the ones marked W), the people nearby line up
    -- single file behind you and do the same emote, walking your path like Toony Stride's queue. It borrows the
    -- group emote machinery: while it is on, the emote carries CONGA_N single-file roles (emote.group); they
    -- go again when you turn it off or play something else (vx.conga_tick).
    vx.CONGA_N = 50
    vx.conga_emote = nil
    function vx.conga_roles(emote)
        if not emote.conga_roles then
            local r = {}
            for i = 1, vx.CONGA_N do
                r[i] = { clip = emote.pose, x = 0.0, y = -1.1 * i, yaw = 0.0, trail = true }
            end
            emote.conga_roles = r
        end
        return emote.conga_roles
    end
    local function conga_end()
        local em = vx.conga_emote
        vx.conga_emote = nil
        if em then
            em.group = nil
            if vx.partner_emote == em then
                vx.group_release()
            end
        end
    end
    -- toggled from the wheel (job "conga"): party_on / end_party / toast come from vi_emotes.luau
    function vx.conga_toggle(ped: string?, party_on: boolean, end_party, toast)
        if vx.conga_emote then
            conga_end()
            toast("Conga Line off")
            vise.log(TAG .. "conga line off")
            return
        end
        local em = E.current()
        if not ped or not em or not em.walk or em.kind ~= "rdr" then
            toast("Conga Line: play a moving emote (W) first")
            return
        end
        if em.group then
            toast(`{em.label} is already a group emote`)
            return
        end
        if party_on then
            end_party(false)
        end
        em.group = vx.conga_roles(em)
        vx.conga_emote = em
        vx.group_start(ped, em)
        if E.walking() and #vx.partner_list > 0 then
            vx.group_move_set(ped, true)
        end
        toast(`Conga Line: people nearby join behind you ({em.label})`)
        vise.log(TAG .. `conga line on: {em.pose}, {#vx.partner_list} joined at once`)
    end
    -- the conga emote stopped or another one was played: the line breaks up
    function vx.conga_tick()
        if vx.conga_emote and E.current() ~= vx.conga_emote then
            conga_end()
            vise.log(TAG .. "conga line off (emote changed)")
        end
    end
end
