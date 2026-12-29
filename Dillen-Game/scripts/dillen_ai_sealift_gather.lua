#!lua binary64
local marine = require("dillen_marine")
local floor = math.floor

local function formationOrder(key)
    local prefix, suffix = key:match("^(dillen%.force%.%x+%.%x+%.0)%.([%d%.]+)$")
    if not prefix then return key end
    return prefix .. "." .. suffix:gsub("%d+", function(number) return string.format("%010d", tonumber(number)) end)
end

local function below(value, limit, threshold)
    return limit > 0 and floor(value * 1000 + 0.5) * 1000 < floor(limit * 1000 + 0.5) * threshold
end

local function transport(fleet)
    if fleet.count == 0 or fleet.count ~= #fleet.ships then return false end
    local carries, dock = false, false
    for _, ship in ipairs(fleet.ships) do
        if ship.strength <= 0 or ship.full < 0 or ship.most < 0 then return false end
        local carrier = marine.category(ship) == "transports"
        carries = carries or carrier
        if below(ship.strength, ship.full, carrier and 500 or 750)
            or not carrier and below(ship.organisation, ship.most, 500) then dock = true end
    end
    return carries, dock
end

local function blocking(order, destination)
    if order == "none" or order == "move" or order == "tactical_move" then return false end
    return destination or order ~= "support_attack" and order ~= "carrier_protection"
end

local function roomAt(fleet, capacity)
    if fleet.status ~= "idle" and fleet.status ~= "arrived" or fleet.route > 0 or fleet.withdrawing
        or fleet.arriving or fleet.enabled or fleet.cargo ~= #fleet.weights then return end
    local destination = #fleet.destination > 0
    if blocking(fleet.mission, destination) or blocking(fleet.mode, destination)
        or blocking(fleet.order, destination) then return end
    local load = 0
    for _, weight in ipairs(fleet.weights) do
        if weight < 0 then return end
        load = load + floor(weight)
    end
    if fleet.ledger and fleet.used ~= load or capacity - load < 1 then return end
    local location = fleet.location
    if not marine.ports[location] and not marine.waters[location] then location = fleet.outlet end
    if marine.ports[location] or marine.waters[location] then return capacity - load, location end
end

local function project(head)
    local result = {id = head.id, order = head.order, need = head.weight, choices = script.list()}
    if head.weight <= 0 or not marine.ports[head.port] then return result end
    local eligible, candidates = {}, {}
    for _, id in ipairs(head.legal) do eligible[id] = true end
    for _, fleet in ipairs(head.units) do
        local carries, dock = transport(fleet)
        local capacity = floor(fleet.capacity)
        if carries and capacity > 0 then
            local nearest, current, protected
            for _, superior in ipairs(fleet.lineage) do
                if superior.active then nearest, current = nearest or superior.id, superior.id end
                if superior.weight > 0 then protected = true end
            end
            if nearest == head.id and (fleet.cargo > 0 or not dock) then
                result.need = result.need - capacity
            elseif eligible[fleet.id] and current ~= head.id and not protected then
                local room, site = roomAt(fleet, capacity)
                if room then
                    candidates[#candidates + 1] = {fleet = fleet, capacity = capacity, room = room, site = site}
                end
            end
        end
    end
    if result.need <= 0 or #candidates == 0 then return result end
    local distances
    for _, candidate in ipairs(candidates) do
        local fleet, distance = candidate.fleet, 0
        if fleet.location ~= head.port then
            if not distances then
                local stop = #candidates == 1 and {[candidate.site] = 1} or nil
                distances = marine.distances(head.port, math.huge, stop)
            end
            distance = distances[candidate.site]
        end
        if distance and (distance > 0 or fleet.location == head.port) then
            result.choices[#result.choices + 1] = {
                id = fleet.id, position = formationOrder(fleet.key), capacity = candidate.capacity,
                score = 10000 - math.min(floor(distance * 1000 / 400), 10000) + candidate.room * 1000
            }
        end
    end
    return result
end

local function better(left, right)
    if left.score ~= right.score then return left.score > right.score end
    if left.position ~= right.position then return left.position < right.position end
    return left.id < right.id
end

local function gather(frame)
    local orders = script.list()
    table.sort(frame.heads, function(left, right)
        if left.order ~= right.order then return left.order < right.order end
        return left.id < right.id
    end)
    for _, head in ipairs(frame.heads) do
        local need = head.need
        table.sort(head.choices, better)
        for _, fleet in ipairs(head.choices) do
            if need <= 0 then break end
            orders[#orders + 1] = {unit = fleet.id, head = head.id}
            need = need - fleet.capacity
        end
    end
    return orders
end

return {ai_sealift_gather_head = project, ai_sealift_gather = gather}
