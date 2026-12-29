#!lua binary64
local terrain = require("dillen_weather_map")
local floor = math.floor

local function raw(value)
    return floor(value * 1000 + 0.5)
end

local function category(ship)
    if ship.capital then return "capitals" end
    if ship.transport then return "transports" end
    if ship.sub then return "subs" end
    if ship.carrier and ship.carrier > 0 then return "carriers" end
    return "screens"
end

local function census(ships)
    if not ships or #ships == 0 then return end
    local result = { power = 0, capitals = 0, carriers = 0, screens = 0, subs = 0, transports = 0 }
    for _, ship in ipairs(ships) do
        if not ship.strength or not ship.organisation or not ship.attack or not ship.defence
            or not ship.hull or ship.hull <= 0 or ship.attack < 0 or ship.defence < 0 then return end
        local worth = floor((500 + raw(ship.attack) + raw(ship.defence)) * raw(ship.hull) / 1000)
        local strength = floor(raw(ship.strength) / 100)
        local organisation = floor(raw(ship.organisation) / 100)
        result.power = result.power + floor(floor(strength * worth / 1000) * organisation / 1000)
        local group = category(ship)
        result[group] = result[group] + 1
    end
    result.heavy = result.capitals + result.carriers
    return result
end

local ports, waters = {}, {}
for _, site in ipairs(terrain.ports) do ports[site] = true end
for _, site in ipairs(terrain.waters) do waters[site] = true end

local first, targets, lengths = {}, {}, {}
for site, row in ipairs(terrain.sites) do
    first[site] = #targets + 1
    if ports[site] or waters[site] then
        for target, edge in row:gmatch("(%d+):%d+/%d+/(%d+)") do
            targets[#targets + 1] = tonumber(target)
            lengths[#lengths + 1] = tonumber(edge)
        end
    end
end
first[#terrain.sites + 1] = #targets + 1

local function reversible()
    for site = 1, #terrain.sites do
        for edge = first[site], first[site + 1] - 1 do
            local opposite, matched = targets[edge], false
            for other = first[opposite], first[opposite + 1] - 1 do
                if targets[other] == site and lengths[other] == lengths[edge] then
                    matched = true
                    break
                end
            end
            if not matched then return false end
        end
    end
    return true
end

local function distances(origin, limit, stop)
    if not ports[origin] and not waters[origin] then return {} end
    local best, hops = {[origin] = 0}, {[0] = {origin}}
    local cost, furthest = 0, 0
    while cost <= furthest do
        local pending = hops[cost]
        if pending then
            local choice
            for _, current in ipairs(pending) do
                if best[current] == cost then
                    if stop and stop[current] then
                        if not choice or stop[current] < choice then choice = stop[current] end
                    elseif not choice then
                        for index = first[current], first[current + 1] - 1 do
                            local dest, nextCost = targets[index], cost + lengths[index]
                            if nextCost <= limit and nextCost < (best[dest] or limit + 1) then
                                best[dest] = nextCost
                                if nextCost > furthest then furthest = nextCost end
                                local batch = hops[nextCost]
                                if not batch then batch = {}; hops[nextCost] = batch end
                                batch[#batch + 1] = dest
                            end
                        end
                    end
                end
            end
            if choice then return best, choice, cost end
            hops[cost] = nil
        end
        cost = cost + 1
    end
    return best
end

local function harbours(frame)
    local result = {}
    for site, distance in pairs(distances(frame.id, 2000)) do
        if ports[site] then result[tostring(site)] = distance end
    end
    return result
end

local function fleetOwner(theatres, fleet)
    local winner, minimum
    for _, sector in ipairs(theatres) do
        local count, capacity, total = 0, 0, 0
        for _, port in ipairs(sector.ports) do
            local cost = port.id == fleet.location and 0 or fleet.distances[tostring(port.id)]
            if cost and cost <= 2000 then
                count, capacity, total = count + 1, capacity + port.level, total + cost
            end
        end
        if count > 0 and capacity > 0 then
            local load = math.max(floor((sector.ships + fleet.count) * 1000 / capacity), 1000)
            local score = floor(load * total / count)
            if sector.capital then score = floor(score / 5) end
            if not minimum or score < minimum then winner, minimum = sector, score end
        end
    end
    return winner
end

local function requests(batch)
    local result = {}
    local prefix = batch.reverse and "port:" or ""
    for _, point in ipairs(batch.origins) do
        result[prefix .. tostring(point.id)] = {id = point.id, limit = point.limit, targets = batch.targets}
    end
    return result
end

local function batches(origins, targets)
    local size = math.min(64, floor(60000 / (#targets + 8)))
    assert(size > 0, "sea target count exceeds chart capacity")
    local result, batch = script.list()
    for _, origin in ipairs(origins) do
        if not batch or #batch.origins >= size then
            batch = {origins = script.list(), targets = targets}
            result[#result + 1] = batch
        end
        batch.origins[#batch.origins + 1] = origin
    end
    return result
end

local function chart(frame)
    local paths, result = distances(frame.id, frame.limit), {}
    for _, site in ipairs(frame.targets) do
        local distance = paths[site]
        if distance then result[tostring(site)] = distance end
    end
    return result
end

return {requests = requests, batches = batches, chart = chart, reversible = reversible(),
    category = category, census = census, distances = distances, harbours = harbours, ports = ports, waters = waters, fleetOwner = fleetOwner}
