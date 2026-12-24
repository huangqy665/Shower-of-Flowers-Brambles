#!lua binary64
local terrain = require("dillen_weather_map")
local squared = require("dillen_map_distance").squared
local conditions = require("dillen_airsea").airsea_conditions
local floor = math.floor
local longer = {-6000, -3000, 0, 3000, 6000, 12000, 6000, 3000, 0, -3000, -6000, -12000}

local function daylight(base, month, hour)
    local site = terrain.sites[base]
    if not site or not longer[month] or hour < 0 or hour >= 24 then return 0 end
    local centre, north = site:match("^%d+ (%d+) %-?%d+ (%-?%d+)")
    if not centre or terrain.height < 2 then return 0 end
    local half = floor(terrain.height / 2)
    if tonumber(north) < half then month = (month + 5) % 12 + 1 end
    local latitude = floor(math.max(tonumber(centre) - half, 0) * 1000 / half)
    return 12 + floor((math.modf(latitude * longer[month] / 1000) + 12000) / 2000) - hour
end

local function raw(value)
    return floor(value * 1000 + 0.5)
end

local function share(value, limit)
    if raw(limit) <= 0 then return 1000 end
    return floor(raw(value) * 1000 / raw(limit))
end

local function inspect(group, offensive)
    if #group.bases ~= 1 or group.bases[1] <= 0 or #group.wings == 0
        or group.count ~= #group.wings or group.withdrawing then return nil end
    local strength, organisation, reach = 1000, 1000
    local kinds, first = {}, nil
    for _, wing in ipairs(group.wings) do
        if not wing.kind or wing.line == nil or wing.column == nil or not wing.ready
            or not wing.full or wing.full < 0 or not wing.most or wing.most < 0
            or not wing.strength or not wing.organisation or not wing.sea or not wing.strategic
            or not wing.range or wing.range < 0 or wing.strength < 0 or wing.organisation < 0 then return nil end
        strength = math.min(strength, share(wing.strength, wing.full))
        organisation = math.min(organisation, share(wing.organisation, wing.most))
        reach = math.min(reach or wing.range, wing.range)
        kinds[wing.kind] = (kinds[wing.kind] or 0) + 1
        if not first or wing.line < first.line or wing.line == first.line and wing.column < first.column then
            first = wing
        end
    end
    local divisor = (kinds.interceptor or kinds.cag) and 2 or 1
    local lowest = math.min(strength, organisation)
    local unfit = lowest < (offensive and 500 or 700) / divisor
    local resting = lowest < (offensive and 750 or 850) / divisor
    return { key = group.key, base = group.bases[1], range = reach, unfit = unfit,
        resting = resting, kinds = kinds, first = first, group = group }
end

local function distance(first, second)
    return floor(math.sqrt(assert(squared(first, second))))
end

local function airStep(frame)
    local site = assert(terrain.sites[frame.origin])
    local length = tonumber(site:match(" " .. frame.destination .. ":%d+/(%d+)"))
        or terrain.outlets[frame.origin .. "/" .. frame.destination]
    if not length then error("missing directed flight segment") end
    if frame.hostile > 0 then
        length = floor(length * (frame.seen > 0 and 2000 or 1100) / 1000)
    end
    return length / 1000
end

local marine = require("dillen_marine")
local ports, harbours = marine.ports, marine.harbours

local function setOf(items)
    local result = {}
    for _, item in ipairs(items) do result[item] = true end
    return result
end

local function homeArea(holder)
    local allowed, home = setOf(holder.connected), {}
    local start = holder.capital
    if not allowed[start] then return home end
    local queue = {start}
    home[start] = true
    for _, site in ipairs(queue) do
        for adjacent in terrain.sites[site]:gmatch("(%d+):%d+") do
            local other = tonumber(adjacent)
            if allowed[other] and not home[other] then
                queue[#queue + 1], home[other] = other, true
            end
        end
    end
    return home
end

local function mean(origin, sites, objectives)
    local count, total, weight = #sites, 0, 1
    if count == 0 then
        sites, count = objectives, #objectives
        if count == 0 then return 10000 end
    end
    for _, id in ipairs(sites) do
        total = total + distance(origin, id)
        if id == origin and sites ~= objectives then weight = 2 end
    end
    return weight * total / count
end

local function industryOwner(theatres, site)
    local winner, minimum = nil, 10000000
    for _, sector in ipairs(theatres) do
        local capacity, total = 0, 0
        for _, base in ipairs(sector.stations) do
            local cost = distance(base.id, site.id)
            if cost <= 800 then capacity, total = capacity + base.level, total + cost end
        end
        if capacity >= 1000 then
            local score = total * 1000 / capacity / (site.strategic == 1 and 2 or 1)
            if score < minimum then winner, minimum = sector, score end
        end
    end
    return winner
end

local function briefing(frame)
    local result, sectors, bases = {}, {}, {}
    for _, owner in ipairs(frame.hosts) do
        for _, site in ipairs(owner.stations) do
            if site.level > 0 then bases[#bases + 1] = site end
        end
    end
    for _, head in ipairs(frame.heads) do
        local area = setOf(head.area)
        local single = #frame.heads == 1 and #head.area == 0
        local function hasSite(id)
            return single or area[id] or (#frame.heads > 1 and head.district and head.district[tostring(id)] == true)
        end
        local sector = {head = head, stations = {}, ports = {}, ships = 0, industry = script.list(),
            fleets = {}, sightings = {}, capital = frame.capital > 0 and hasSite(frame.capital)}
        for _, site in ipairs(frame.stations) do
            if hasSite(site.id) and site.level > 0 then
                sector.stations[#sector.stations + 1] = site
            end
        end
        for _, site in ipairs(frame.ports) do
            if hasSite(site.id) and ports[site.id] then sector.ports[#sector.ports + 1] = site end
        end
        sectors[#sectors + 1] = sector
    end
    local enemyBases = {}
    for _, enemy in ipairs(frame.enemies) do
        local home = homeArea(enemy)
        for _, id in ipairs(enemy.stations) do
            if home[id] then enemyBases[#enemyBases + 1] = id end
        end
        for _, site in ipairs(enemy.industry) do
            if home[site.id] then
                local sector = industryOwner(sectors, site)
                if sector then sector.industry[#sector.industry + 1] = site.id end
            end
        end
        for _, fleet in ipairs(enemy.fleets) do
            local sector = marine.fleetOwner(sectors, fleet)
            if sector then
                sector.ships = sector.ships + fleet.count
                sector.fleets[fleet.key] = true
                sector.sightings[#sector.sightings + 1] = fleet.id
            end
        end
    end
    for _, sector in ipairs(sectors) do
        local head, listed = sector.head, script.list()
        local border = head.frontier and head.hot or enemyBases
        local function collect(site)
            local normal = mean(site.id, border, head.objectives)
            if #head.invasions > 0 then
                normal = (normal + 3 * mean(site.id, head.invasions, head.objectives)) / 4
            end
            listed[#listed + 1] = {id = site.id, level = site.level, load = site.load, normal = normal,
                strategic = mean(site.id, sector.industry, head.objectives),
                naval = mean(site.id, sector.sightings, head.objectives)}
        end
        for _, base in ipairs(sector.stations) do collect(base) end
        for _, base in ipairs(bases) do collect(base) end
        result[head.key] = {stations = listed, industry = sector.industry, fleets = sector.fleets}
    end
    return result
end

local function rebase(flight, frame, changes)
    local group, kinds = flight.group, flight.kinds
    if group.carrier == 1 or kinds.cag or frame.headquarters <= 0 then return nil end
    local role = "normal"
    if kinds.strategic_bomber or raw(flight.first.strategic) > 50000 then
        role = "strategic"
    elseif kinds.naval_bomber then
        role = "naval"
    elseif kinds.transport_plane then
        return nil
    end
    local best, minimum = flight.base, 1000000
    for _, site in ipairs(frame.stations) do
        if site.level > 0 and not frame.danger[site.id] then
            local score = site[role]
            if group.direct == 0 then score = (score + distance(frame.headquarters, site.id)) / 2 end
            local load = (site.load + (changes[site.id] or 0) + (site.id == flight.base and 0 or group.count)) * 1000 / site.level
            if load > 1 then score = score * load end
            if score < minimum then best, minimum = site.id, score end
        end
    end
    if best ~= flight.base then
        changes[best] = (changes[best] or 0) + group.count
        changes[flight.base] = (changes[flight.base] or 0) - group.count
        return best
    end
end

local function landingBudget(frame)
    if not frame.threats then return (frame.threatened or 0) * 4 end
    local seen, total = {}, 0
    for _, coast in ipairs(frame.threats) do
        for _, province in ipairs(coast) do
            if not seen[province] then
                total = total + 4
                seen[province] = true
            end
        end
    end
    return total
end

local function rearAreas(frame)
    local behind, seen = script.list(), {}
    if not frame.theirs or frame.theirs < 0 or not frame.ours or frame.ours < 0
        or frame.theirs > 0 and frame.ours * 1000 >= frame.theirs * 750 then return behind end
    for _, site in ipairs(frame.front or {}) do
        for adjacent in terrain.sites[site]:gmatch("(%d+):%d+") do
            local other = tonumber(adjacent)
            if not seen[other] then
                seen[other] = true
                behind[#behind + 1] = other
            end
        end
    end
    return behind
end

local function breaks(wing, counts, total)
    local strategic, tactical = counts.strategic_bomber or 0, counts.tactical_bomber or 0
    local naval, transport = counts.naval_bomber or 0, counts.transport_plane or 0
    local interceptors, multiple, cas = counts.interceptor or 0, counts.multi_role or 0, counts.cas or 0
    local bombers = strategic + tactical + naval + transport + cas
    if wing.kind == "strategic_bomber" then return strategic > 3 end
    if wing.kind == "tactical_bomber" then return tactical > 2 or bombers > tactical end
    if wing.kind == "naval_bomber" then return naval > 2 or bombers > naval end
    if wing.kind == "transport_plane" then return transport > 1 or bombers > transport end
    if wing.kind == "cas" then return cas > 2 or bombers > cas end
    if wing.kind == "interceptor" then return total > interceptors + multiple end
    return raw(wing.strategic) > 50000 or multiple > 1 or strategic + interceptors + cas > 0
end

local function mayJoin(flight, partner, counts, left, agrees)
    if raw(partner.first.strategic) > 50000 then return false end
    local together, total = {}, left + partner.group.count
    for kind, count in pairs(counts) do together[kind] = count end
    for kind, count in pairs(partner.kinds) do together[kind] = (together[kind] or 0) + count end
    local strategic, tactical = together.strategic_bomber or 0, together.tactical_bomber or 0
    local naval, transport = together.naval_bomber or 0, together.transport_plane or 0
    local interceptors, multiple, cas = together.interceptor or 0, together.multi_role or 0, together.cas or 0
    local bombers = tactical + naval + transport
    if together.cag or strategic > 3 or strategic > 0 and bombers > 0
        or bombers > 2 or transport > 1 or bombers > math.max(tactical, naval, transport)
        or multiple > 1 or multiple > 0 and strategic + interceptors > 0
        or interceptors > 3 or interceptors > 0 and strategic + bombers > 0
        or cas > 0 and (cas > 2 or cas ~= total) then return false end
    if agrees then
        for _, group in ipairs({flight.group, partner.group}) do
            for _, wing in ipairs(group.wings) do
                if breaks(wing, together, total) then return false end
            end
        end
    end
    return true
end

local function regroupAir(ready, result, agrees)
    local candidates, held = {}, {}
    for _, flight in ipairs(ready) do
        local group = flight.group
        if not result.rebase[flight.key] and not group.lent and not flight.kinds.cag
            and group.carrier == 0 and group.wings[1].key and group.cargo == 0 then
            candidates[#candidates + 1] = flight
        end
    end
    table.sort(candidates, function(left, right) return left.index < right.index end)
    for _, flight in ipairs(candidates) do
        if not held[flight] then
            local counts, groups, left = {}, script.list(), flight.group.count
            for kind, count in pairs(flight.kinds) do counts[kind] = count end
            for _, wing in ipairs(flight.group.wings) do
                if left > 1 and breaks(wing, counts, left) then
                    local solo = script.list()
                    solo[1] = wing.key
                    groups[#groups + 1] = solo
                    left = left - 1
                    counts[wing.kind] = counts[wing.kind] - 1
                end
            end
            local partner
            if left < 3 and raw(flight.first.strategic) <= 50000 then
                for _, other in ipairs(candidates) do
                    if other ~= flight and not held[other] and mayJoin(flight, other, counts, left, agrees) then
                        partner, held[other] = other.key, true
                        break
                    end
                end
            end
            if partner or #groups > 0 then
                result.regroup[flight.key] = {groups = groups, partner = partner}
                result.pending, held[flight] = true, true
            end
        end
    end
end

local function airGroups(frame)
    frame.war = frame.war == 1 or frame.war == true
    frame.full = frame.full == 1 or frame.full == true
    local offensive = frame.stance == 2
    local result = { drop = {}, protect = {}, over = {}, support = script.list(), intercept = script.list(),
        strategic = script.list(), naval = script.list(), resting = 0, missing = 0 }
    local ready, seen, changes, waves = {}, {}, {}, {}
    frame.danger = setOf(frame.marched or {})
    result.rebase = {}
    result.lead = {}
    for index, group in ipairs(frame.groups) do
        if seen[group.key] then error("duplicate air group") end
        seen[group.key] = true
        local flight = inspect(group, offensive)
        if group.order == "ground_attack" and group.objective > 0 then
            local site = tostring(group.objective)
            result.over[site] = (result.over[site] or 0) + 1
        end
        if not flight then
            result.missing = result.missing + 1
        elseif group.order ~= "none" and (group.assigned or 0) == 0 then
            if flight.unfit and frame.war and group.order ~= "air_rebase" then
                if group.carrier == 1 and flight.kinds.cag == group.count then
                    if group.order ~= "carrier_protection" then result.protect[group.key] = true end
                else
                    result.drop[group.key] = true
                end
            end
        elseif group.order == "none" and (group.assigned or 0) == 0
            and (group.status == "idle" or group.status == "arrived") and group.mission == "none" and not group.enabled
            and group.engaged == 0 and group.home == 1 then
            if frame.war and flight.resting and not frame.danger[flight.base] then
                result.resting = result.resting + 1
            else
                flight.index = index
                ready[#ready + 1] = flight
            end
        end
    end
    table.sort(ready, function(left, right)
        if left.range == right.range then return left.index < right.index end
        return left.range < right.range
    end)
    for _, flight in ipairs(ready) do
        local assigned = (frame.full or frame.danger[flight.base]) and rebase(flight, frame, changes)
        if assigned then
            local wave = flight.base .. ":" .. assigned
            if not waves[wave] then
                waves[wave] = flight.key
                result.lead[flight.key] = true
            end
            result.rebase[flight.key] = assigned
        end
    end
    if frame.regroup ~= nil then
        result.regroup, result.pending = {}, false
        if frame.full or frame.regroup then regroupAir(ready, result, frame.agrees) end
        if result.pending then return result end
    end
    local budget = landingBudget(frame)
    for _, flight in ipairs(ready) do
        local kinds, first, role = flight.kinds, flight.first
        if kinds.tactical_bomber or kinds.cas or kinds.cag then
            if budget > 0 and raw(first.sea) > 0 then
                role = "naval"
                budget = budget - 1
            elseif frame.area > 0 or not frame.war or raw(first.strategic) < 1000 or kinds.cag then
                role = "support"
            else
                role = "strategic"
            end
        elseif kinds.strategic_bomber or raw(first.strategic) > 50000 then
            role = "strategic"
        elseif kinds.naval_bomber then
            role = "naval"
        elseif kinds.interceptor and frame.war then
            role = "intercept"
        end
        if not result.rebase[flight.key] and frame.stance ~= 0 and role and (flight.group.station == 1 or flight.group.carrier == 1)
            and (role == "intercept" or role == "support" or offensive) then
            local hours = role == "intercept" and 120 or role == "strategic" and 24
                or daylight(flight.base, frame.month, frame.hour)
            if hours >= 3 then
                local pool = result[role]
                if role == "strategic" and #pool == 0 then
                    result.rear, result.industry = rearAreas(frame), frame.industry or script.list()
                end
                pool[#pool + 1] = { key = flight.key, base = flight.base, range = flight.range, hours = hours }
            end
        end
    end
    return result
end

local function inRange(flight, id)
    local distance = squared(flight.base, id)
    return distance ~= nil and floor(math.sqrt(distance)) <= flight.range
end

local function penalty(site)
    if not site.cell then return nil end
    local reading = conditions({target = site.id, cells = {site.cell}})
    if reading.air then return 1000 - reading.air end
end

local function interceptionArea(frame)
    local area, seen = script.list(), {}
    local function collect(id)
        if id ~= 0 and not seen[id] then
            area[#area + 1] = id
            seen[id] = true
        end
    end
    for _, site in ipairs(frame.sites or {}) do collect(site.id) end
    for _, id in ipairs(frame.own or {}) do collect(id) end
    for _, group in ipairs({frame.allies or {}, frame.hostiles or {}, frame.visiting or {}}) do
        for _, country in ipairs(group) do
            for _, id in ipairs(country) do collect(id) end
        end
    end
    table.sort(area)
    return area
end

local function orders(frame)
    local result, seen, sites = script.list(), {}, {}
    local order = frame.kind
    if order == "air_intercept" then
        local area = frame.area or interceptionArea(frame)
        for _, flight in ipairs(frame.groups) do
            local targets = script.list()
            for _, id in ipairs(area) do
                if inRange(flight, id) then targets[#targets + 1] = id end
            end
            if #targets > 0 then
                result[#result + 1] = {key = flight.key, province = targets[1], targets = targets,
                    kind = order, hours = flight.hours}
            end
        end
        return result
    end
    local function collect(site, secondary)
        if not seen[site.id] then
            site.secondary = secondary or false
            site.invasion = site.invasion == true
            seen[site.id] = true
            sites[#sites + 1] = site
        end
    end
    local function check(site, secondary)
        local weather = penalty(site)
        if weather and weather <= (site.invasion and 400 or 330) then
            collect(site, secondary)
        end
    end
    for _, site in ipairs(frame.landings or {}) do check(site) end
    for _, site in ipairs(frame.sites or {}) do check(site) end
    for _, site in ipairs(frame.behind or {}) do check(site, true) end
    for _, fleet in ipairs(frame.fleets or {}) do
        for _, site in ipairs(fleet) do
            local weather = penalty(site)
            if weather and weather <= 330 then
                collect(site, site.sea == 0)
                if site.sea == 1 and site.path[1] then collect({id = site.path[1]}) end
            end
        end
    end
    if order == "ground_attack" then
        local position = {}
        for index, site in ipairs(sites) do site.ordinal = index end
        for index, id in ipairs(frame.front) do position[id] = index end
        table.sort(sites, function(left, right)
            if left.invasion ~= right.invasion then return left.invasion end
            if left.invasion then return left.ordinal < right.ordinal end
            return (position[left.id] or math.huge) < (position[right.id] or math.huge)
        end)
        local assigned = {}
        for _, flight in ipairs(frame.groups) do
            for _, site in ipairs(sites) do
                if (site.invasion or position[site.id] and not assigned[site.id]
                    and (frame.over[tostring(site.id)] or 0) <= 1) and inRange(flight, site.id) then
                    assigned[site.id] = true
                    result[#result + 1] = {key = flight.key, province = site.id, targets = script.list(),
                        kind = order, hours = flight.hours}
                    break
                end
            end
        end
        return result
    end
    for _, flight in ipairs(frame.groups) do
        local targets, fallback = script.list(), script.list()
        for _, site in ipairs(sites) do
            if inRange(flight, site.id) then
                local list = site.secondary and fallback or targets
                list[#list + 1] = site.id
            end
        end
        local kind = order
        if #targets == 0 and #fallback > 0 then
            targets = fallback
            if order == "naval_strike" then kind = "port_strike"
            elseif order == "strategic_bombing" then kind = "logistical_strike" end
        elseif order == "strategic_bombing" and (frame.nukes or 0) >= 1 and #targets > 0 then
            kind = "nuclear"
            local point = script.list()
            point[1] = targets[1]
            targets = point
        end
        if #targets > 0 then
            result[#result + 1] = {key = flight.key, province = targets[1], targets = targets,
                kind = kind, hours = flight.hours}
        end
    end
    return result
end

return { agents_air = airGroups, agents_air_orders = orders, agents_intercept_area = interceptionArea,
    agents_air_harbours = harbours, air_route_step = airStep,
    agents_air_briefing = briefing }
