#!lua binary64
local terrain = require("dillen_weather_map")
local marine = require("dillen_marine")
local random = require("dillen_random")
local areas = require("dillen_ai_invasion_areas")
local ranking = require("dillen_ai_invasion_rank")
local planner = require("dillen_ai_invasion_plan")
local landing = require("dillen_ai_invasion_tick")
local floor = math.floor
local inland, black = {}, {}
for _, id in ipairs(terrain.mediterranean) do inland[id] = true end
for _, id in ipairs(terrain.black_sea) do inland[id], black[id] = true, true end

local function tags(first, second)
    local result = {}
    for _, tag in ipairs(first) do result[tag] = true end
    for _, tag in ipairs(second or {}) do result[tag] = true end
    return result
end

local function participants(frame)
    local actor, peers, countries, selected = frame.actor, {}, script.list(), {}
    local allies, fellows = tags(frame.allies)
    for _, entry in ipairs(frame.peers) do
        local tag = entry.tag
        countries[#countries + 1] = tag
        if tag == actor then fellows = tags(entry.fellows, entry.partners) end
        local enemies = tags(entry.attackers, entry.defenders)
        local atWar = next(enemies) ~= nil
        if tag ~= "REB" then enemies.REB = true end
        peers[tag] = {
            tag = tag, position = entry.position, enemies = enemies, war = atWar, owns = entry.owns,
            master = entry.masters[1], faction = entry.factions[1], leader = entry.leader, exile = entry.exile,
            capital = entry.capital[1] or 0, legal = entry.legal[1] or 0,
            cowar = tags(entry.fellows, entry.partners),
            ic = floor(entry.ic), prunes = entry.major or (entry.base[1] or 0) > 100,
            manpower = entry.manpower[1], surrender = entry.surrender[1] and floor(entry.surrender[1] * 10 + 0.5)
        }
    end
    table.sort(countries, function(first, second)
        local left, right = peers[first].position, peers[second].position
        if left ~= right then return left < right end
        return first < second
    end)
    local own = assert(peers[actor])
    for _, tag in ipairs(countries) do
        local peer = peers[tag]
        local same = tag == actor or own.master == tag or peer.master == actor
            or own.master and own.master == peer.master
        peer.together = fellows[tag] == true and not own.enemies[tag]
        peer.enemy = own.enemies[tag] == true
        peer.friendly = tag ~= "REB" and (same or peer.together)
        peer.friend = peer.friendly or own.faction and own.faction == peer.faction or allies[tag] == true
        if tag ~= "REB" and (peer.friend or peer.enemy) then selected[tag] = true end
    end
    local priority, seen, preparing = script.list(), {}, false
    if own.war and own.faction then
        for _, request in ipairs(frame.asked) do
            local asker = peers[request.tag]
            if asker and asker ~= own and asker.war and asker.faction == own.faction and not seen[request.id] then
                priority[#priority + 1], seen[request.id] = request.id, true
            end
        end
    end
    for _, preparation in ipairs(frame.preparing) do
        local peer = peers[preparation.tag]
        if peer and peer.owns > 0 and not peer.exile then preparing = true end
    end
    return {actor = actor, peers = peers, countries = countries, selected = selected, priority = priority,
        preparing = preparing, at_war = own.war, major = own.prunes}
end

local function sector(frame)
    local groups = areas.groups(frame.territory, frame.capital[1])
    local detail, ports = {}, script.list()
    for key, site in pairs(frame.territory) do
        local id = tonumber(key)
        if site.naval_raw then ports[#ports + 1] = id end
        if site.owner ~= frame.tag or site.naval_raw or site.fort_raw or site.vp or site.strategic then
            detail[key] = {owner = site.owner, naval = site.naval_raw,
                outlet = site.outlet, points = site.vp, strategic = site.strategic,
                fort = site.fort_raw, crossings = site.crossings}
        end
    end
    for _, id in ipairs(frame.resources or {}) do
        local key = tostring(id)
        detail[key] = detail[key] or {owner = frame.tag}
        detail[key].resource = true
    end
    for _, port in ipairs(frame.harbours or {}) do
        local cell = detail[tostring(port.id)]
        if cell then
            cell.level = port.level
            cell.capacity = floor(port.capacity * 1000 + 0.5)
        end
    end
    table.sort(ports)
    local forces = {}
    for key, units in pairs(frame.roster) do
        forces[key] = {brigades = units.brigades, formations = units.formations, defence = units.defence,
            fighting_brigades = units.fighting_brigades}
    end
    local conflicts = {}
    for _, row in ipairs(frame.regions) do
        for _, war in ipairs(frame.undeclared) do
            for _, region in ipairs(row.regions) do
                if war.region == region then
                    local key = tostring(row.id)
                    local pairsAt = conflicts[key] or {}
                    pairsAt[war.attacker .. ":" .. war.defender] = true
                    conflicts[key] = pairsAt
                end
            end
        end
    end
    local lent = script.list()
    for _, unit in ipairs(frame.lent) do
        if #unit.locations == 1 then
            local cost = 0
            for _, value in ipairs(unit.values) do cost = cost + floor(value * 1000 + 0.5) end
            lent[#lent + 1] = {location = unit.locations[1], supply = cost}
        end
    end
    return {tag = frame.tag, groups = groups, ports = ports, detail = detail, forces = forces,
        conflicts = conflicts, lent = lent}
end

local function batches(frame)
    local starts, ends, origin, target, focus = script.list(), script.list(), {}, {}, {}
    local coalitions, actor = frame.participants, frame.participants.actor
    local function add(id, set, list)
        if not set[id] and (marine.ports[id] or marine.waters[id]) then
            set[id], list[#list + 1] = true, id
        end
    end
    if frame.rank then
        for _, fleet in ipairs(frame.roster.fleets) do
            if fleet.fit then add(fleet.location, origin, starts) end
        end
    else
        for _, plan in ipairs(frame.prior.plans or {}) do focus[plan.objective] = true end
    end
    for _, sector in ipairs(frame.sectors) do
        local holder = coalitions.peers[sector.tag]
        if holder.friend then
            for _, id in ipairs(sector.ports) do add(id, origin, starts) end
        end
        if frame.rank then
            if holder.enemy or holder.together or holder.friendly then
                for _, id in ipairs(sector.ports) do add(id, target, ends) end
            end
        else
            for _, group in ipairs(sector.groups) do
                local active
                for _, id in ipairs(group.ids) do
                    if focus[id] then active = true break end
                end
                if active then
                    for _, id in ipairs(group.ids) do
                        local detail = sector.detail[tostring(id)]
                        if detail and detail.naval then add(id, target, ends) end
                    end
                end
            end
        end
    end
    if #starts == 0 or #ends == 0 then return script.list() end
    if #starts > #ends then starts, ends = ends, starts end
    local origins = script.list()
    for _, id in ipairs(starts) do origins[#origins + 1] = {id = id, limit = 65535} end
    return marine.batches(origins, ends)
end

local function routeRow(frame)
    local paths, costs = marine.distances(frame.id, frame.limit), {}
    for index, port in ipairs(frame.targets) do
        local distance = paths[port]
        costs[index] = distance and string.format("%04x", distance) or "----"
    end
    return table.concat(costs)
end

local function navigation(model, charts)
    local map, cells, peers = {}, model.cells, model.peers
    for _, group in ipairs(charts) do
        local offsets = {}
        for index, port in ipairs(group.targets) do offsets[port] = (index - 1) * 4 + 1 end
        for key, row in pairs(group.routes) do
            assert(#row == #group.targets * 4, "inconsistent invasion route width")
            map[tonumber(key)] = {offsets = offsets, costs = row}
        end
    end
    local function cost(row, port)
        local start = row and row.offsets[port]
        if start then return tonumber(row.costs:sub(start, start + 3), 16) end
    end
    model.distance = function(first, second)
        if first == second then return 0 end
        return cost(map[first], second) or cost(map[second], first) or -1
    end
    local function held(id)
        local cell = cells[id]
        return cell and peers[cell.tag] and peers[cell.tag].enemy or false
    end
    local rules = defines and defines.map or {}
    local sealed = held(rules.GIBRALTAR_BLOCKER) and held(rules.SUEZ_BLOCKER)
    local blocked = held(rules.BLACKSEA_BLOCKER)
    local function sea(id)
        local cell = cells[id]
        return cell and cell.outlet and cell.outlet > 0 and cell.outlet or id
    end
    model.open = function(first, second)
        if not model.at_war then return true end
        local left, right = sea(first), sea(second)
        return (not sealed or inland[left] == inland[right]) and (not blocked or black[left] == black[right])
    end
    model.route = function(first, second)
        if not model.at_war or first == second then return true end
        for _, left in ipairs(model.areas[first].ports) do
            for _, right in ipairs(model.areas[second].ports) do
                if model.open(left, right) then return true end
            end
        end
        return false
    end
    model.enter = function(fleet, id)
        if fleet.location <= 0 or not cells[id] then return false end
        for target in terrain.sites[id]:gmatch("(%d+):%d+") do
            local water = tonumber(target)
            if marine.waters[water] and model.open(fleet.location, water) then return true end
        end
        return false
    end
    model.canMarch = function(unit, id)
        local origin, target = cells[unit.location], cells[id]
        if not origin or not target or not peers[target.tag].friend then return false end
        local here, there = model.areas[origin.area], model.areas[target.area]
        return here and there and here.group == there.group
    end
    local pending = {}
    model.canCarry = function(fleet, unit)
        if fleet.moving or not fleet.capacity or not unit.weight then return false end
        local used = pending[fleet.key]
        if not used then
            used = 0
            for _, key in ipairs(fleet.cargo or {}) do
                local passenger = model.units[key]
                if not passenger or not passenger.weight then return false end
                used = used + passenger.weight
            end
        end
        if used + unit.weight > fleet.capacity then return false end
        pending[fleet.key] = used + unit.weight
        return true
    end
    model.pick = function(area, plan) return landing.pick(model, area, plan) end
end

local function assemble(frame, charts)
    local model = frame.participants
    local cells, active, ordered, forces, conflicts = {}, {}, {}, {}, {}
    model.cells, model.areas, model.ordered = cells, active, ordered
    model.player, model.year, model.naval = frame.player, frame.year, true
    model.divisions, model.fleets = frame.roster.divisions, frame.roster.fleets
    model.lift, model.infantry = frame.roster.lift, frame.roster.infantry
    model.units, model.taken, model.failed, model.lent = {}, {}, {}, {}
    model.plans, model.ranked = frame.prior.plans or script.list(), frame.prior.ranked or script.list()
    local seed = (script.mul32(frame.seed % 4294967296, 2654435761) + frame.hour % 4294967296 * 40503
        + floor(frame.hour / 4294967296) + script.mul32(frame.position + 1, 2246822519)
        + script.mul32(0x554E4954, 0x9E3779B9)) % 4294967296
    model.next = random.source(seed)
    for _, unit in ipairs(model.divisions) do model.units[unit.key] = unit end
    for _, fleet in ipairs(model.fleets) do model.units[fleet.key] = fleet end
    for _, plan in ipairs(model.plans) do
        for _, key in ipairs(plan.land) do model.taken[key] = plan end
        for _, key in ipairs(plan.fleets) do model.taken[key] = plan end
    end
    for _, sector in ipairs(frame.sectors) do
        local holder = model.peers[sector.tag]
        local stationed = {}
        forces[sector.tag], model.lent[sector.tag] = stationed, sector.lent
        for key, value in pairs(sector.forces) do stationed[tonumber(key)] = value end
        for key, value in pairs(sector.conflicts) do conflicts[tonumber(key)] = value end
        for _, group in ipairs(sector.groups) do
            local area = group.id
            if area > 0 then
                assert(not active[area], "duplicate supply area controller")
                active[area] = {id = area, tag = sector.tag, ids = group.ids, ports = {}, need = {}}
                ordered[#ordered + 1] = area
            end
            local interior = {area = area, tag = sector.tag, points = 0, naval = 0, owner = sector.tag}
            for _, id in ipairs(group.ids) do
                local cell = sector.detail[tostring(id)]
                if cell then
                    cell.id, cell.area, cell.tag = id, area, sector.tag
                    cell.points, cell.naval, cell.capacity = cell.points or 0, cell.naval or 0, cell.capacity or 0
                    if cell.crossings then
                        local crossings = {}
                        for key in pairs(cell.crossings) do crossings[tonumber(key)] = true end
                        cell.crossings = crossings
                    end
                    if area > 0 and cell.naval > 0 then
                        local ports = active[area].ports
                        ports[#ports + 1] = id
                    end
                end
                cells[id] = cell or interior
                if holder.capital == id then holder.home = area end
            end
        end
    end
    for _, id in ipairs(frame.rebels) do
        if not cells[id] then cells[id] = {id = id, tag = "REB", owner = "", points = 0, area = 0, naval = 0} end
    end
    for _, head in ipairs(frame.heads) do
        for _, row in ipairs(head.lift.regions or {}) do
            if active[row.id] then active[row.id].need[head.key] = row.need end
        end
    end
    model.enemyIn = function(first, second, id)
        if first == second then return false end
        if first == "REB" or second == "REB" or model.peers[first].enemies[second] then return true end
        local entries = conflicts[id]
        return entries and (entries[first .. ":" .. second] or entries[second .. ":" .. first]) or false
    end
    for key, owner in pairs(frame.prior.failed or {}) do
        local area = active[tonumber(key)]
        if area and area.tag == owner then model.failed[area.id] = true end
    end
    table.sort(ordered)
    areas.build(model, forces)
    navigation(model, charts)
    return model
end

local function orders(input)
    local frame = input.frame
    local model = assemble(frame, input.charts)
    local commands, replan, marches, departures = script.list(), false, {}, {}
    if frame.rank then
        model.ranked = ranking.rank(model)
        planner.plan(model, model.ranked)
    else
        local result = landing.tick(model)
        commands, replan = result.orders, result.replan
        marches, departures = result.marches, result.departures
    end
    local failed, taken = {}, {}
    for seed in pairs(model.failed) do failed[tostring(seed)] = model.areas[seed].tag end
    for _, plan in ipairs(model.plans) do
        for _, key in ipairs(plan.land) do taken[key] = true end
        for _, key in ipairs(plan.fleets) do taken[key] = true end
    end
    local prior = frame.prior.taken or {}
    for key in pairs(taken) do
        if not prior[key] then replan = true break end
    end
    for key in pairs(prior) do
        if not taken[key] then replan = true break end
    end
    local state = {plans = model.plans, taken = taken, ranked = model.ranked, failed = failed,
        active = #model.plans > 0, has_failed = next(failed) ~= nil, replan = replan, last_units = frame.hour}
    return {state = state, orders = commands, marches = marches, departures = departures}
end

return {invasion_participants = participants, invasion_sector = sector, invasion_batches = batches,
    invasion_route_row = routeRow, invasion_orders = orders, invasion_departures = landing.departures}
