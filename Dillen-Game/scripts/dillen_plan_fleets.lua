#!lua binary64
local marine = require("dillen_marine")
local floor = math.floor

local function paths(frame)
    local result = script.list()
    table.sort(frame.owners, function(left, right)
        if left.priority ~= right.priority then return left.priority < right.priority end
        return left.position < right.position
    end)
    for _, owner in ipairs(frame.owners) do
        for _, line in ipairs(owner.routes) do
            if line.transports > 0 and #line.path > 0 then result[#result + 1] = line end
        end
    end
    return result
end

local function port(frame)
    local weights = script.list()
    if frame.level < 1 or #frame.paths == 0 then return weights end
    local distances = marine.distances(frame.id, 2999)
    for index, line in ipairs(frame.paths) do
        local bases, distance = 0, 0
        for _, step in ipairs(line.path) do
            local cost = distances[step]
            if cost and (cost > 0 or step == frame.id) then
                bases = bases + frame.level
                distance = distance + cost
            end
        end
        if bases > 0 then weights[#weights + 1] = {route = index, bases = bases, distance = distance} end
    end
    return weights
end

local function demand(heads, routes)
    local total = 0
    for _, head in ipairs(heads) do
        head.subs, head.surface, head.assigned, head.routes, head.eligible = 0, 0, 0, {}, {}
        for _, unit in ipairs(head.legal) do head.eligible[unit] = true end
        for _, matches in ipairs(head.ports) do
            for _, edge in ipairs(matches) do
                local score = head.routes[edge.route] or {bases = 0, distance = 0}
                score.bases = score.bases + edge.bases
                score.distance = score.distance + edge.distance
                head.routes[edge.route] = score
            end
        end
        head.want = #head.ports > 0 and head.enemy_ships or 0
        total = total + head.want
    end
    for index, line in ipairs(routes) do
        local best, least = nil, 10000000
        for _, head in ipairs(heads) do
            local route = head.routes[index]
            if route then
                local load = math.max(floor((head.assigned + line.transports) * 1000 / 20 / route.bases), 1000)
                local score = floor(load * route.distance / #head.ports)
                if score < least then best, least = head, score end
            end
        end
        if best then best.assigned = best.assigned + line.transports end
    end
    for _, head in ipairs(heads) do head.subWant = floor(head.assigned / 20) end
    return total
end

local function single(value)
    if value == 0 then return 0 end
    local fraction, exponent = math.frexp(math.abs(value))
    local raw = math.ldexp(fraction, 24)
    local whole = floor(raw)
    if raw - whole > 0.5 or raw - whole == 0.5 and whole % 2 == 1 then whole = whole + 1 end
    return math.ldexp(value < 0 and -whole or whole, exponent - 24)
end

local function bestSector(heads, fleet, count, demandTotal)
    local current, size = fleet.current, #fleet.ships
    local best
    if fleet.subs > 0 then
        local offset = current and current.subWant > 0 and current.subWant - current.subs + size or 0
        local maximum = 0
        for _, head in ipairs(heads) do
            local gain = head.subWant - head.subs - offset
            if head.subWant > 0 and gain > maximum then best, maximum = head, gain end
        end
    elseif demandTotal > 0 and count > 0 then
        local maximum = -10000
        for _, head in ipairs(heads) do
            local held = head.surface + (head == current and -size or size)
            local gain = single(single(head.want / demandTotal) - single(held / count))
            if gain > maximum then best, maximum = head, gain end
        end
    end
    return best
end

local function formationOrder(key)
    local prefix, suffix = key:match("^(dillen%.force%.%x+%.%x+%.0)%.([%d%.]+)$")
    if not prefix then return key end
    return prefix .. "." .. suffix:gsub("%d+", function(number) return string.format("%010d", tonumber(number)) end)
end

local function distribute(frame)
    local orders, heads, count = script.list(), {}, 0
    table.sort(frame.heads, function(left, right)
        if left.order ~= right.order then return left.order < right.order end
        return left.id < right.id
    end)
    for _, head in ipairs(frame.heads) do heads[head.id] = head end
    local wanted = demand(frame.heads, frame.paths)
    for _, fleet in ipairs(frame.units) do
        fleet.order = formationOrder(fleet.key)
        for _, superior in ipairs(fleet.lineage) do
            if heads[superior] then fleet.current = heads[superior] end
        end
        local surface = 0
        fleet.subs = 0
        for _, ship in ipairs(fleet.ships) do
            local kind = marine.category(ship)
            if kind == "subs" then fleet.subs = fleet.subs + 1
            elseif kind ~= "transports" then surface = surface + 1 end
        end
        count = count + surface
        if fleet.current then
            fleet.current.surface = fleet.current.surface + surface
            fleet.current.subs = fleet.current.subs + fleet.subs
        end
    end
    table.sort(frame.units, function(left, right)
        if left.order ~= right.order then return left.order < right.order end
        return left.id < right.id
    end)
    for _, fleet in ipairs(frame.units) do
        local best = bestSector(frame.heads, fleet, count, wanted)
        if best and best ~= fleet.current and best.eligible[fleet.id] then
            local field, weight = "surface", #fleet.ships
            if fleet.subs > 0 then field, weight = "subs", fleet.subs end
            if fleet.current then fleet.current[field] = fleet.current[field] - weight end
            best[field] = best[field] + weight
            orders[#orders + 1] = {unit = fleet.id, head = best.id}
        end
    end
    return orders
end

return {plan_fleet_paths = paths, plan_fleet_port = port, plan_fleet_distribute = distribute}
