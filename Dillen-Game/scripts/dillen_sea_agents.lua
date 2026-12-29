#!lua binary64
local geometry = require("dillen_weather_map")
local marine = require("dillen_marine")
local random = require("dillen_random")
local squared = require("dillen_map_distance").squared
local floor, min, max = math.floor, math.min, math.max
local baltic = {}
for _, id in ipairs(geometry.baltic) do baltic[id] = true end
local inland, black = {}, {}
for _, id in ipairs(geometry.mediterranean) do inland[id] = true end
for _, id in ipairs(geometry.black_sea) do inland[id], black[id] = true, true end

local function chart(frame)
    local limit = frame.convoy and 2999 or frame.patrol and 1999 or 999
    local result = {}
    for site, distance in pairs(marine.distances(frame.id, limit)) do
        if marine.ports[site] then result[tostring(site)] = distance end
    end
    return result
end

local function visitOrigins(frame, visit)
    for _, port in ipairs(frame.ports or {}) do
        for _, edge in ipairs(port.edges) do visit(edge, edge.id, 999) end
    end
    for _, records in ipairs(frame.raided or {}) do
        for _, record in ipairs(records) do visit(record, record.id, 1999) end
    end
    for _, nation in ipairs(frame.enemies) do
        for _, fleet in ipairs(nation.ships or nation.fleets) do visit(fleet, fleet.location, 2000) end
        for _, route in ipairs(nation.convoys or {}) do
            for _, step in ipairs(route.path) do visit(step, step.id, 2999) end
        end
    end
end

local function chartBatches(frame)
    local seen, required, origins, targets = {}, {}, script.list(), script.list()
    local function origin(_, id, limit)
        if not marine.ports[id] and not marine.waters[id] then return end
        if not seen[id] then
            seen[id] = {id = id, limit = limit}
            origins[#origins + 1] = seen[id]
        else
            seen[id].limit = max(limit, seen[id].limit)
        end
    end
    local function target(id)
        if marine.ports[id] and not required[id] then
            required[id] = true
            targets[#targets + 1] = id
        end
    end
    for _, head in ipairs(frame.heads or {}) do
        for _, port in ipairs(head.ports) do target(port.id) end
    end
    for _, port in ipairs(frame.ports or {}) do
        target(port.id)
    end
    for _, fleet in ipairs(frame.fleets or {}) do
        target(fleet.base)
        target(fleet.location)
    end
    visitOrigins(frame, origin)
    if #targets == 0 then return script.list() end
    if marine.reversible and #targets < #origins then
        local ports, sites, limit = script.list(), script.list(), 0
        for _, record in ipairs(origins) do
            sites[#sites + 1] = record.id
            limit = max(limit, record.limit)
        end
        for _, port in ipairs(targets) do ports[#ports + 1] = {id = port, limit = limit} end
        local batches = marine.batches(ports, sites)
        for _, batch in ipairs(batches) do batch.reverse = true end
        return batches
    end
    return marine.batches(origins, targets)
end

local function survey(input)
    if not input.survey then return input end
    local frame, routes, bands = input.survey, {}, {}
    for _, batch in ipairs(input.charts) do
        for key, route in pairs(batch) do
            if key:sub(1, 5) == "port:" then
                local port = key:sub(6)
                for source, distance in pairs(route) do
                    local id = tonumber(source)
                    local chart = routes[id]
                    if not chart then chart = {}; routes[id] = chart end
                    chart[port] = distance
                end
            else
                routes[tonumber(key)] = route
            end
        end
    end
    local function connect(row, id, limit)
        local band = bands[limit]
        if not band then band = {}; bands[limit] = band end
        local index = band[id]
        if not index then
            index = {}
            for key, distance in pairs(routes[id] or {}) do
                if distance <= limit then index[key] = distance end
            end
            band[id] = index
        end
        row.distances = index
    end
    visitOrigins(frame, connect)
    return frame
end

local function contacts(frame)
    frame = survey(frame)
    local reports = {}
    for _, head in ipairs(frame.heads) do
        head.ships = 0
        head.capital = head.seat == 1
        reports[head.key] = {}
    end
    for _, enemy in ipairs(frame.enemies) do
        for _, fleet in ipairs(enemy.fleets) do
            local chosen = marine.fleetOwner(frame.heads, fleet)
            if chosen then
                chosen.ships = chosen.ships + fleet.count
                local reportsHere = reports[chosen.key]
                local sightings = reportsHere[enemy.tag] or {}
                sightings[fleet.key] = true
                reportsHere[enemy.tag] = sightings
            end
        end
    end
    return reports
end

local function raw(value)
    return floor(value * 1000 + 0.5)
end

local function share(value, limit)
    if raw(limit) <= 0 then return 1000 end
    return floor(raw(value) * 1000 / raw(limit))
end

local function observe(fleet)
    if fleet.count ~= #fleet.ships or fleet.location <= 0 then return end
    local report = marine.census(fleet.ships)
    if not report then return end
    for _, ship in ipairs(fleet.ships) do
        if ship.full < 0 or ship.most < 0 then return end
        local strength = share(ship.strength, ship.full)
        local organisation = share(ship.organisation, ship.most)
        if strength < (ship.transport and 500 or 750) or not ship.transport and organisation < 500 then
            report.dock = true
        end
        if strength < (ship.transport and 500 or 900) or not ship.transport and organisation < 900 then
            report.resting = true
        end
        if strength < (ship.transport and 500 or 900) and ship.key then
            report.damaged = report.damaged or script.list()
            report.damaged[#report.damaged + 1] = ship.key
        end
        report.range = min(report.range or ship.range, ship.range)
    end
    return report
end

local function turnBack(fleet, war)
    if not fleet.enabled or fleet.phase ~= "cruise" then return false end
    if fleet.capacity.transports > 0 and fleet.cargo == 0 then return true end
    local mode = fleet.order
    if mode == "naval_intercept" and fleet.tracking then return false end
    if mode == "naval_transport" then return fleet.cargo == 0 end
    if mode == "naval_patrol" or mode == "convoy_raid" or mode == "convoy_escort" then
        if not war then return true end
    end
    if fleet.moving or fleet.location ~= fleet.base and mode ~= "naval_intercept" then return false end
    return mode ~= "naval_reserve" and mode ~= "naval_rebase" and mode ~= "convoy_escort"
        and mode ~= "naval_patrol" and mode ~= "invasion" and mode ~= "naval_transport"
end

local function order(orders, fleet, mode, point, duration, area)
    orders[fleet.key] = {kind = mode, province = point, hours = duration or 0, area = area or script.list()}
end

local function ready(orders, fleet, frame)
    if fleet.assigned and fleet.assigned > 0 then return false end
    if fleet.base <= 0 or fleet.withdrawing or fleet.fighting > 0 then return false end
    local report = observe(fleet)
    if not report then return false end
    fleet.capacity = report
    fleet.moving = fleet.status == "moving"
    local away = fleet.location ~= fleet.base
    if not fleet.enabled and not fleet.moving and fleet.mission == "none" and away then
        if report.transports == 0 or frame.embark <= 0 then order(orders, fleet, "return", fleet.base) end
        return false
    end
    if fleet.enabled and (fleet.phase ~= "cruise" or fleet.order == "invasion") then return false end
    if turnBack(fleet, frame.war) then
        order(orders, fleet, away and "return" or "stop", fleet.base)
        return false
    end
    if report.dock and away and fleet.cargo == 0 then
        order(orders, fleet, "return", fleet.base)
        return false
    end
    if fleet.moving or fleet.mission ~= "none" or fleet.cargo > 0 then return false end
    return not (report.resting and not fleet.enabled and not away)
end

local function detachments(fleet, embark)
    local counts, groups = fleet.capacity, script.list()
    if counts.resting then
        if counts.damaged and #counts.damaged < fleet.count then
            groups[1] = counts.damaged
        end
        return groups
    end
    local mixed = counts.heavy + counts.transports + counts.screens > 0
    for _, ship in ipairs(fleet.ships) do
        local group = marine.category(ship)
        local move
        if group == "capitals" then
            move = counts.capitals > 4
        elseif group == "transports" then
            move = embark and counts.screens > 4 or not embark and (counts.transports > 4 or counts.heavy > 0)
        elseif group == "subs" then
            move = counts.subs > 3 or mixed
        else
            move = counts.screens > 4
        end
        if move then
            counts[group] = counts[group] - 1
            counts.heavy = counts.capitals + counts.carriers
            local separate = script.list()
            separate[1] = ship.key
            groups[#groups + 1] = separate
        end
    end
    return groups
end

local function accepts(fleet, partner, routes)
    local mine, theirs = fleet.capacity, partner.capacity
    local subs = mine.subs + theirs.subs
    local heavy = mine.heavy + theirs.heavy
    local transports = mine.transports + theirs.transports
    local screens = mine.screens + theirs.screens
    if subs > 0 and (heavy + transports + screens > 0 or subs > 3 or
        fleet.ships[1].range ~= partner.ships[1].range) then return false end
    if heavy > 3 and mine.heavy > 0 then return false end
    if screens > 3 or screens > 0 and transports + heavy == 0 then return false end
    if transports > 0 and heavy > 0 then return false end
    if fleet.location == partner.location then return true end
    local radius = floor(mine.range)
    if radius <= 0 then return false end
    local chart = routes[fleet.location]
    if not chart or chart.radius < radius then
        chart = {radius = radius, ports = marine.distances(fleet.location, radius)}
        routes[fleet.location] = chart
    end
    local distance = chart.ports[partner.location]
    return distance ~= nil and distance <= radius
end

local function organise(orders, frame)
    local readyFleets, candidates, held, routes = {}, {}, {}, {}
    for _, fleet in ipairs(frame.fleets) do
        local available = ready(orders, fleet, frame)
        if available then readyFleets[#readyFleets + 1] = fleet end
        if frame.reorganize and fleet.capacity and not fleet.lent and not fleet.moving and
            fleet.location == fleet.base and not fleet.enabled and fleet.mission == "none" and
            fleet.cargo == 0 and fleet.ships[1].key then
            if fleet.capacity.resting then
                local groups = detachments(fleet, false)
                if #groups > 0 then
                    orders[fleet.key] = {kind = "regroup", province = fleet.location, groups = groups}
                end
            elseif available then
                candidates[#candidates + 1] = fleet
            end
        end
    end
    for _, fleet in ipairs(candidates) do
        if not held[fleet] then
            local groups = detachments(fleet, frame.embark ~= 0)
            local partner
            if fleet.capacity.transports == 0 and fleet.count < 6 then
                for _, other in ipairs(candidates) do
                    if other ~= fleet and not held[other] and accepts(fleet, other, routes) then
                        partner, held[other] = other.key, true
                        break
                    end
                end
            end
            if partner or #groups > 0 then
                held[fleet] = true
                orders[fleet.key] = {kind = "regroup", province = fleet.location, groups = groups, partner = partner}
            end
        end
    end
    local free, pending = {}, false
    for _, fleet in ipairs(readyFleets) do
        if not held[fleet] then
            free[#free + 1] = fleet
            if fleet.capacity.subs == fleet.count and not fleet.enabled then pending = true end
        end
    end
    return free, pending
end

local function detachmentKey(ordinal)
    return "regroup." .. tostring(ordinal)
end

local function chooseBase(orders, fleet, ports, calls, arriving, tons)
    if fleet.enabled or fleet.commander <= 0 then return false end
    local current = calls[fleet.base]
    if not tons and current then
        if fleet.capacity.subs > 0 then return false end
        if current.area == fleet.area and current.load + (arriving[fleet.base] or 0) <= current.level + 2 then
            return false
        end
    end
    local best, score = nil, tons and 0 or 1000000
    for _, port in ipairs(ports) do
        if tons and tons[port.id] or not tons and port.area > 0 and port.area == fleet.area then
            local home = port.id == fleet.base
            local load = port.load + (arriving[port.id] or 0) + (home and 0 or fleet.count)
            local extra = max(load - port.level, 0)
            if tons then
                local value = (tons[port.id] * 10000 - extra * 20000) * (home and 1.5 or 1)
                if value > score then score, best = value, port.id end
            else
                local value = (math.sqrt(squared(port.id, fleet.commander)) + 10 + extra * 2000) * (home and 0.75 or 1)
                if value < score then score, best = value, port.id end
            end
        end
    end
    if not best or best == fleet.base then return false end
    arriving[best] = (arriving[best] or 0) + fleet.count
    arriving[fleet.base] = (arriving[fleet.base] or 0) - fleet.count
    order(orders, fleet, "naval_rebase", best)
    return true
end

local function reachable(calls, chart)
    for key in pairs(chart) do
        if calls[tonumber(key)] then return true end
    end
    return false
end

local function recordConvoy(fronts, route)
    local middle = floor((#route.path + 2) / 2)
    for index, cell in ipairs(route.path) do
        local entry = fronts.byId[cell.id]
        if not entry then
            entry = {id = cell.id, distances = cell.distances, visits = 0, ships = 0,
                weight = route.ships * math.abs(index + 1 - middle)}
            fronts.byId[cell.id] = entry
            fronts.cells[#fronts.cells + 1] = entry
        end
        entry.ships = entry.ships + route.ships
        entry.visits = entry.visits + 1
    end
end

local function tonnage(fronts, radius, calls)
    local tons = fronts.tonnage[radius]
    if tons then return tons end
    tons = {}
    for _, cell in ipairs(fronts.cells) do
        for key, distance in pairs(cell.distances) do
            if distance < radius then
                local port = tonumber(key)
                if calls[port] then tons[port] = (tons[port] or 0) + cell.ships end
            end
        end
    end
    fronts.tonnage[radius] = tons
    return tons
end

local function raid(orders, fleet, fronts, ports, calls, arriving, blocked, draw)
    local candidates = {}
    local total, visited = 0, 0
    local radius = fleet.capacity.range
    if radius <= 0 then return false end
    local base = tostring(fleet.base)
    for _, cell in ipairs(fronts.cells) do
        local id = cell.id
        if (id < 10535 or id > 10538) and not blocked[id] then
            local cost = cell.distances[base]
            if marine.waters[id] and cost and cost <= radius then
                visited = visited + 1
                candidates[#candidates + 1] = cell
                total = total + cell.weight
            else
                visited = visited + cell.visits
            end
        end
    end
    if (#candidates == 0 or #candidates < floor(visited / 2))
        and chooseBase(orders, fleet, ports, calls, arriving, tonnage(fronts, radius, calls)) then return true end
    if total <= 0 then return false end
    local roll = draw() % total
    for _, choice in ipairs(candidates) do
        if roll <= 0 then break end
        roll = roll - choice.weight
        if roll <= 0 then
            order(orders, fleet, "convoy_raid", choice.id, 504)
            return true
        end
    end
    return false
end

local function remove(items, index)
    local value = items[index]
    items[index] = items[#items]
    items[#items] = nil
    return value
end

local function nearest(free, destination, selected, target)
    local best, least, missing
    for index, fleet in ipairs(free) do
        local counts = fleet.capacity
        local fits
        if target then
            fits = not selected[fleet.key] and counts.power > 0
                and (fleet.order ~= "naval_patrol" or target.cargo > 0)
                and (target.capacity.subs < target.count or counts.screens > 0)
        else
            fits = not fleet.enabled and counts.subs == 0 and counts.screens > 0
        end
        local length = destination.distances[tostring(fleet.location)]
        if fits and length and (not least or length < least) then
            best, least = index, length
        elseif fits and not length and (marine.waters[fleet.location] or marine.ports[fleet.location]) then
            missing = missing or {}
            missing[fleet.location] = missing[fleet.location] or index
        end
    end
    if missing and least ~= 0 then
        if least then
            for site in pairs(missing) do
                if marine.ports[site] then missing[site] = nil end
            end
        end
        if next(missing) then
            local _, candidate, distance = marine.distances(destination.id or destination.location, least or 65535, missing)
            if candidate and (not least or distance < least or distance == least and candidate < best) then return candidate end
        end
    end
    return best
end

local function patrol(orders, free, waters)
    local state = 1
    while #waters > 0 and #free > 0 do
        state = (state * 214013 + 2531011) % 4294967296
        local centre = remove(waters, 1 + floor(state / 65536) % 32768 % #waters)
        local area = script.list()
        area[1] = centre.id
        while #area < 5 and #waters > 0 do
            local closest, minimum
            for index, other in ipairs(waters) do
                local distance = floor(math.sqrt(squared(centre.id, other.id)))
                if not minimum or distance < minimum then closest, minimum = index, distance end
            end
            area[#area + 1] = remove(waters, closest).id
        end
        local chosen = nearest(free, centre)
        if not chosen then return end
        order(orders, remove(free, chosen), "naval_patrol", centre.id, 168, area)
    end
end

local function intercept(orders, free, survey, ours, theirs, stance, blocked)
    local advantage = stance == 1 and 2000 or 1500
    for _, target in ipairs(survey) do
        local landing = target.cargo > 0
        if marine.waters[target.location] and not blocked[target.location] and
            (landing or theirs * 1000 <= ours * advantage) then
            local need = target.capacity.power
            local gathered, chosen, selected = 0, {}, {}
            while gathered < need * 2 do
                local index = nearest(free, target, selected, target)
                if not index then break end
                local fleet = free[index]
                gathered = gathered + fleet.capacity.power
                selected[fleet.key] = true
                chosen[#chosen + 1] = fleet
            end
            if #chosen > 0 and gathered >= (landing and floor(need * 660 / 1000) or need) then
                for _, ship in ipairs(chosen) do
                    order(orders, ship, "naval_intercept", target.location)
                    orders[ship.key].target = target.key
                    orders[ship.key].owner = target.owner
                    orders[ship.key].lead = chosen[1].key
                    for position, other in ipairs(free) do
                        if other.key == ship.key then remove(free, position); break end
                    end
                    ours = ours - ship.capacity.power
                end
            end
        end
    end
end

local function raidedWaters(frame, ports, blocked)
    local watches, closed, seen = {}, {}, {}
    for _, site in ipairs(frame.obstacles or {}) do closed[site] = true end
    local rules = defines and defines.map or {}
    local sealed = closed[rules.GIBRALTAR_BLOCKER] and closed[rules.SUEZ_BLOCKER]
    for _, records in ipairs(frame.raided or {}) do
        for _, record in ipairs(records) do
            local site = record.id
            if not seen[site] and not blocked[site] and marine.waters[site] then
                for _, port in ipairs(ports) do
                    local outlet = port.sea and port.sea > 0 and port.sea or port.id
                    if record.distances[tostring(port.id)] and (not sealed or inland[site] == inland[outlet])
                        and (not closed[rules.BLACKSEA_BLOCKER] or black[site] == black[outlet]) then
                        watches[#watches + 1], seen[site] = record, true
                        break
                    end
                end
            end
        end
    end
    return watches
end

local function assignments(frame)
    frame = survey(frame)
    local orders = {}
    frame.war = frame.war == 1 or frame.war == true
    local readyFleets, pending = organise(orders, frame)
    if #readyFleets == 0 then return orders end
    local restricted = frame.british == 1 and frame.blocker == 1
    local blocked = restricted and baltic or {}
    local ports, calls, arriving, waters, sampled = {}, {}, {}, {}, {}
    for _, port in ipairs(frame.ports) do
        if marine.ports[port.id] then
            ports[#ports + 1], calls[port.id] = port, port
            for _, sea in ipairs(port.edges) do
                if not sampled[sea.id] and not blocked[sea.id] then
                    sampled[sea.id] = true
                    waters[#waters + 1] = sea
                end
            end
        end
    end
    local fleets, routes, hostile = {}, {byId = {}, cells = {}, tonnage = {}}, 0
    for _, nation in ipairs(frame.enemies) do
        if pending then
            for _, route in ipairs(nation.convoys) do
                for _, step in ipairs(route.path) do
                    if reachable(calls, step.distances) then
                        recordConvoy(routes, route)
                        break
                    end
                end
            end
        end
        for _, enemy in ipairs(nation.ships) do
            if reachable(calls, enemy.distances) then
                enemy.capacity = observe(enemy)
                if enemy.capacity then
                    hostile = hostile + enemy.capacity.power
                    if enemy.cargo > 0 then table.insert(fleets, 1, enemy)
                    else fleets[#fleets + 1] = enemy end
                end
            end
        end
    end
    local seed = (script.mul32(frame.seed % 4294967296, 2654435761) +
        frame.hour % 4294967296 * 40503 + floor(frame.hour / 4294967296)
        + script.mul32(frame.position + 1, 2246822519) + script.mul32(0x554E4954, 0x9E3779B9)) % 4294967296
    local draw = random.source(seed)
    local free, power = {}, 0
    for _, fleet in ipairs(readyFleets) do
        local counts = fleet.capacity
        local assignedRaid = frame.war and frame.stance ~= 0 and not fleet.enabled and counts.subs == fleet.count
            and raid(orders, fleet, routes, ports, calls, arriving, blocked, draw)
        if not assignedRaid and not chooseBase(orders, fleet, ports, calls, arriving) and counts.transports == 0 then
            if not fleet.enabled or fleet.order ~= "naval_rebase" and fleet.order ~= "convoy_raid" then
                power = power + counts.power
            end
            if not fleet.enabled or fleet.order == "naval_patrol" or fleet.order == "convoy_escort" then
                free[#free + 1] = fleet
            end
        end
    end
    if frame.stance ~= 0 then
        local watches = raidedWaters(frame, ports, blocked)
        if #watches > 0 then patrol(orders, free, watches)
        elseif frame.war then patrol(orders, free, waters) end
    end
    intercept(orders, free, fleets, power, hostile, frame.stance, blocked)
    return orders
end

local function service(frame)
    local orders = {}
    frame.war = frame.war == 1 or frame.war == true
    organise(orders, frame)
    return orders
end

local function straits()
    local rules = defines and defines.map
    return rules and rules.BALTIC_BLOCKER or 0
end

return { agents_fleets = assignments, agents_fleet_service = service, agents_sea_contacts = contacts,
    agents_sea_batches = chartBatches, agents_sea_requests = marine.requests, agents_sea_links = marine.chart,
    agents_sea_chart = chart, agents_sea_blocker = straits, agents_detachment_key = detachmentKey }
