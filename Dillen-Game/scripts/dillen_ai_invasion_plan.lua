#!lua binary64
local squared = require("dillen_map_distance").squared
local floor, max, min, trunc = math.floor, math.max, math.min, math.modf
local whole, portRadius, supplyMargin = 1000, 160000, 2000
local headquarters, armour, fast, garrison, marine, airborne = 0, 3, 4, 5, 7, 8

local function areaOf(model, province)
    local cell = model.cells[province]
    if cell and cell.area ~= 0 then return model.areas[cell.area] end
end

local function wellPorted(model, area)
    if #area.ids == 0 or model.naval == false then return false end
    if not model.naval then return nil end
    local levels = 0
    for _, port in ipairs(area.ports) do
        local cell = model.cells[port]
        if not cell or not cell.level then return nil end
        levels = levels + cell.level
    end
    return floor(levels / #area.ids) > 500
end

local function dominion(tag)
    return tag == "NZL" or tag == "CAN" or tag == "SAF" or tag == "AST"
end

local function special(model, area)
    if model.year > 1941 or not (model.actor == "ENG" or dominion(model.actor)) then return false end
    for _, id in ipairs(area.ids) do
        if id == 2613 or id == 2137 or id == 1910 then return true end
    end
    return false
end

local function skipped(model, area)
    if dominion(model.actor) and model.year < 1942 then return true end
    if model.actor == "GER" and model.year <= 1942 then
        for _, id in ipairs(area.ids) do
            if id == 1964 then return true end
        end
    end
    return false
end

local function countUnit(groups, group, unit)
    local force = groups[group]
    if not force then
        force = { count = 0, supply = 0 }
        groups[group] = force
    end
    force.count = force.count + 1
    if not unit.role or not unit.supply then
        force.incomplete = true
    else
        force.supply = force.supply + unit.supply
    end
end

local function commitments(model)
    local groups = {}
    for _, unit in ipairs(model.divisions) do
        if not unit.removed and unit.role ~= headquarters then
            local here = areaOf(model, unit.location)
            local assigned = model.taken[unit.key]
            local bound = assigned and areaOf(model, assigned.objective)
            if here and here.group then countUnit(groups, here.group, unit) end
            if bound and bound.group and (not here or bound.group ~= here.group) then
                countUnit(groups, bound.group, unit)
            end
        end
    end
    return groups
end

local function reinforcement(model, pool, area, isSpecial)
    local wanted, supply = 1, 0
    for _, seed in ipairs(area.neighbors) do
        local beside = model.areas[seed]
        local holder = beside and model.peers[beside.tag]
        if not holder or holder.enemy == nil then return end
        if holder.enemy then
            if not beside.uncapped then return end
            wanted = wanted + beside.uncapped
        end
    end
    if not pool.groups then pool.groups = commitments(model) end
    local force = pool.groups[area.group]
    if force then
        if force.incomplete then return end
        wanted, supply = wanted - force.count, force.supply
    end
    if area.tag ~= model.actor then
        if not area.lent then return end
        for _, unit in ipairs(area.lent) do
            if not unit.removed then
                if not unit.supply then return end
                wanted, supply = wanted - 1, supply + unit.supply
            end
        end
    end
    return min(wanted, isSpecial and 5 or 20), supply
end

local function nearestPort(model, area)
    local capital = model.peers[model.actor].legal
    if not capital or model.naval == nil then return end
    local best, least, capacity = nil, math.huge, 0
    for _, port in ipairs(area.ports) do
        local cell = model.cells[port]
        if not cell or not cell.capacity or model.naval and not cell.level then return end
        local distance = 0
        if capital > 0 then
            local length = squared(capital, port)
            if not length then return end
            distance = floor(math.sqrt(length))
        end
        local level = model.naval and floor(cell.level / whole) or 0
        local score = level > 0 and distance * 3000 / level or distance
        if score < least then best, least = port, score end
        capacity = capacity + cell.capacity
    end
    return best, capacity
end

local function landingCapacity(model, area, landing)
    local beach = model.cells[landing]
    if not beach or not beach.capacity then return end
    local capacity = beach.capacity
    for _, port in ipairs(area.ports) do
        local length = squared(landing, port)
        if not length then return end
        if length < portRadius then
            local cell = model.cells[port]
            if not cell or not cell.capacity then return end
            local share = floor((portRadius - length) * whole / portRadius)
            local portion = trunc(share * cell.capacity / whole)
            capacity = capacity + trunc((portion + whole / 2) / whole) * whole
        end
    end
    return capacity
end

local function divisions(model, home)
    local counts, drawn, available = {}, {}, {}
    for _, unit in ipairs(model.divisions) do
        if unit.kind == "division" and unit.owner == model.actor and not unit.removed and unit.agent then
            local area = areaOf(model, unit.location)
            if area then
                local byAgent = counts[area.id]
                if not byAgent then
                    byAgent = {}
                    counts[area.id] = byAgent
                end
                byAgent[unit.agent] = (byAgent[unit.agent] or 0) + 1
            end
        end
    end
    local last, spare, halve
    for _, unit in ipairs(model.divisions) do
        local area = areaOf(model, unit.location)
        if unit.kind == "division" and unit.owner == model.actor and not unit.removed and unit.key and unit.agent
            and unit.parts and unit.parts >= 2
            and not unit.carrier and not model.taken[unit.key] and area and area.landlocked == false
            and (area.id == home or area.group_hot == false)
            and unit.role and unit.role ~= garrison and unit.role ~= airborne
            and unit.organisation and unit.organisation >= 800 and unit.strength and unit.strength >= 750
            and unit.destination and unit.weight and unit.supply then
            if last ~= area then
                last = area
                local need = area.need and area.need[unit.agent]
                if area.id == home and area.hot == false then
                    if halve == nil then halve = wellPorted(model, area) == false end
                    if halve and need then need = trunc(need / 2) end
                end
                spare = need and counts[area.id][unit.agent] - need
            end
            local used = drawn[area.id] or 0
            if unit.role == marine or spare and spare > used then
                local destination = areaOf(model, unit.destination)
                available[#available + 1] = {
                    unit = unit, port = area.ports[1], group = destination and destination.group
                }
                drawn[area.id] = used + 1
            end
        end
    end
    return available
end

local function freeFleets(model)
    local fleets, lift = {}, 0
    for _, fleet in ipairs(model.fleets) do
        if fleet.kind == "navy" and not fleet.removed and fleet.key and not model.taken[fleet.key]
            and fleet.passengers == 0 and fleet.capacity then
            lift = lift + fleet.capacity
            if fleet.fit == true and fleet.location and fleet.transports and fleet.power then
                fleets[#fleets + 1] = fleet
            end
        end
    end
    return fleets, lift
end

local function seaTo(model, landing)
    local cache = {}
    return function(origin)
        local length = cache[origin]
        if length == nil then
            length = model.distance(origin, landing)
            cache[origin] = length
        end
        return length
    end
end

local function bucketFor(queue, score)
    local bucket = queue[score]
    if not bucket then
        bucket = {}
        queue[score] = bucket
        queue.scores[#queue.scores + 1] = score
    end
    return bucket
end

local function ordered(queue)
    table.sort(queue.scores)
    local bucket, rank, index = nil, 0, 0
    return function()
        if not bucket or index == #bucket then
            rank, index = rank + 1, 0
            bucket = queue[queue.scores[rank]]
            if not bucket then return end
        end
        index = index + 1
        return bucket[index]
    end
end

local function divisionBucket(queue, sea, port, role)
    local distance = sea(port)
    if not distance or distance < 0 then return false end
    local score = distance * whole
    if role == marine then score = floor(score / 2)
    elseif role == fast then score = score * 2 end
    return bucketFor(queue, score)
end

local function pickDivisions(model, pool, area, enemy, sea, wanted, supply, limit)
    local queue = { scores = {} }
    local regular, marines, mobile = {}, {}, {}
    for _, candidate in ipairs(pool.divisions) do
        local unit = candidate.unit
        if not model.taken[unit.key] and candidate.port and candidate.group ~= area.group
            and not (enemy and (unit.role == armour or unit.role == garrison)) and unit.weight <= pool.lift then
            local routes = unit.role == marine and marines or unit.role == fast and mobile or regular
            local bucket = routes[candidate.port]
            if bucket == nil then
                bucket = divisionBucket(queue, sea, candidate.port, unit.role)
                routes[candidate.port] = bucket
            end
            if bucket then bucket[#bucket + 1] = unit end
        end
    end
    local picked, weight, smallest = {}, 0, math.huge
    for unit in ordered(queue) do
        if #picked >= wanted or supply > limit then break end
        if unit.weight <= pool.lift - weight then
            picked[#picked + 1] = unit
            weight, supply = weight + unit.weight, supply + unit.supply
            smallest = min(smallest, unit.weight)
        end
    end
    return picked, weight, smallest
end

local function pickFleets(model, pool, sea, weight, smallest)
    if weight <= 0 then return end
    local carrying, covering = { scores = {} }, { scores = {} }
    for _, fleet in ipairs(pool.fleets) do
        if not model.taken[fleet.key] then
            local distance = sea(fleet.location)
            if distance and distance >= 0 then
                local queue, score = nil, distance + 500
                if fleet.transports > 0 then
                    queue = carrying
                elseif fleet.subs and fleet.carriers and fleet.capitals then
                    queue = covering
                    if fleet.subs > 0 then score = score * 100
                    elseif fleet.carriers > 0 then score = floor(score / 3)
                    elseif fleet.capitals > 0 then score = floor(score / 2) end
                end
                if queue then
                    local bucket = bucketFor(queue, score)
                    bucket[#bucket + 1] = fleet
                end
            end
        end
    end
    if #carrying.scores == 0 then return end
    local nextTransport, nextEscort = ordered(carrying), ordered(covering)
    local lift, power, wanted = 0, 0, floor(weight * whole / 2)
    local fleets, escorts = script.list(), {}
    while lift < weight or power < wanted do
        local transport = lift < weight and nextTransport()
        local escort = power < wanted and nextEscort()
        if not transport and not escort then break end
        if transport then
            fleets[#fleets + 1] = transport.key
            lift, power = lift + transport.capacity, power + transport.power
        end
        if escort then
            escorts[#escorts + 1] = escort.key
            power = power + escort.power
        end
    end
    if #fleets == 0 or lift < smallest then return end
    for _, key in ipairs(escorts) do fleets[#fleets + 1] = key end
    return fleets
end

local function tryArea(model, pool, area)
    local holder = model.peers[area.tag]
    if not holder or holder.enemy == nil or not area.group then return end
    local enemy, isSpecial = holder.enemy, special(model, area)
    local wanted, supply = nil, 0
    if enemy and not isSpecial then
        if not area.enemies then return end
        wanted = max(area.enemies, 1)
        if wanted * pool.reference > 2 * pool.lift or pool.left < wanted then return end
    else
        wanted, supply = reinforcement(model, pool, area, isSpecial)
        if not wanted or wanted < 1 then return end
    end
    local landing, capacity
    if enemy or #area.ports == 0 then
        landing = model.pick(area, nil)
        if not landing or landing <= 0 then return end
        capacity = landingCapacity(model, area, landing)
    else
        landing, capacity = nearestPort(model, area)
    end
    if not landing or landing <= 0 or not capacity then return end
    local limit = capacity + supplyMargin * whole
    if supply > limit then return end
    if enemy and not isSpecial and holder.prunes and holder.home == area.id then wanted = wanted * 3 end
    local sea = seaTo(model, landing)
    local picked, weight, smallest = pickDivisions(model, pool, area, enemy, sea, wanted, supply, limit)
    if enemy and weight > 2 * pool.lift then
        model.failed[area.id] = true
        return
    end
    if #picked == 0 or enemy and #picked < wanted then return end
    local canLand = false
    for _, unit in ipairs(picked) do
        if unit.canLand then canLand = true break end
    end
    if not canLand then return end
    local fleets = pickFleets(model, pool, sea, weight, smallest)
    if not fleets then return end
    local land = script.list()
    local bound = pool.groups and areaOf(model, landing)
    for index, unit in ipairs(picked) do
        land[index] = unit.key
        if bound and bound.group and unit.role ~= headquarters and areaOf(model, unit.location).group ~= bound.group then
            countUnit(pool.groups, bound.group, unit)
        end
    end
    return { objective = landing, embark = 0, rendezvous = 0, land = land, fleets = fleets }
end

local function plan(model, ranked)
    local cap = model.actor == "JAP" and 8 or model.actor == "USA" and 4 or 2
    if #model.plans >= cap or #ranked == 0 or model.preparing ~= false then return end
    local actor = model.peers[model.actor]
    if not actor or not actor.home or not model.year or not model.infantry then return end
    local invaded = {}
    for _, invasion in ipairs(model.plans) do
        local area = areaOf(model, invasion.objective)
        if area then invaded[area.id] = true end
    end
    local remaining = false
    for _, entry in ipairs(ranked) do
        if not invaded[entry.area] then remaining = true break end
    end
    if not remaining then return end
    local available = divisions(model, actor.home)
    if #available == 0 then return end
    local fleets, lift = freeFleets(model)
    local reference = 4 * model.infantry
    if lift < reference then return end
    local pool = { divisions = available, left = #available, fleets = fleets, lift = lift, reference = reference }
    for _, entry in ipairs(ranked) do
        if #model.plans >= cap then break end
        local area = model.areas[entry.area]
        if area and not invaded[entry.area] and not skipped(model, area) then
            local invasion = tryArea(model, pool, area)
            if invasion then
                for _, key in ipairs(invasion.land) do model.taken[key] = invasion end
                for _, key in ipairs(invasion.fleets) do model.taken[key] = invasion end
                pool.left = pool.left - #invasion.land
                model.plans[#model.plans + 1] = invasion
                invaded[entry.area] = true
            end
        end
    end
end

return { plan = plan }
