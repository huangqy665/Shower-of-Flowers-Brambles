#!lua binary64
local sites = require("dillen_weather_map").sites
local distance = require("dillen_map_distance")
local floor, min, max = math.floor, math.min, math.max
local mobile = {
    motorized_brigade = true, mechanized_brigade = true, armor_brigade = true,
    light_armor_brigade = true, heavy_armor_brigade = true
}
local guards = {police_brigade = true, garrison_brigade = true, militia_brigade = true}

local function even(value)
    local whole = floor(value)
    if value - whole > 0.5 or value - whole == 0.5 and whole % 2 == 1 then return whole + 1 end
    return whole
end

local function single(value)
    if value == 0 then return 0 end
    local fraction, exponent = math.frexp(math.abs(value))
    local raw = even(math.ldexp(fraction, 24))
    return math.ldexp(value < 0 and -raw or raw, exponent - 24)
end

local function formationOrder(key)
    local prefix, suffix = key:match("^(dillen%.force%.%x+%.%x+%.0)%.([%d%.]+)$")
    if not prefix then return key end
    return prefix .. "." .. suffix:gsub("%d+", function(number) return string.format("%010d", tonumber(number)) end)
end

local function ordered(left, right)
    if left.order ~= right.order then return left.order < right.order end
    return left.id < right.id
end

local function prepare(model, head)
    head.land, head.have, head.needByArea, head.areas = {}, {}, {}, {}
    head.fronts, head.assigned, head.protected = {}, {}, {}
    head.war = head.line.frontier_at_war
    if head.war == nil then head.war = head.hot end
    head.candidate = head.war
    for _, id in ipairs(head.area) do head.assigned[id] = true end
    for _, id in ipairs(head.objectives) do head.protected[id] = true end
    for _, id in ipairs(head.line.hot_targets or {}) do head.protected[id] = true end
    for _, id in ipairs(head.line.hot_area or {}) do model.border[id] = true end
    for _, sector in ipairs(head.sectors) do
        local candidate = sector.hot or model.preparing[sector.enemy]
        if candidate then head.candidate = true end
        for _, province in ipairs(sector.provinces) do
            local id = tonumber(province)
            if id then
                head.fronts[#head.fronts + 1] = id
                if candidate then model.border[id] = true end
            end
        end
    end
    for key in pairs(head.service) do
        local area = model.areas[tonumber(key)]
        if area then head.areas[area] = true end
    end
    for seed, need in pairs(head.regional_need or {}) do
        local id = tonumber(seed)
        head.areas[id] = true
        head.needByArea[id] = need
    end
    for _, region in ipairs(head.regions) do
        for key in pairs(region.guards) do model.border[tonumber(key)] = true end
    end
    for id in pairs(head.targets) do model.reserved[id] = true end
    for id, busy in pairs(head.line.committed or {}) do
        if busy then model.reserved[id] = true end
    end
    head.rank = head.need - head.count - (head.war and 0 or 1000)
    model.heads[head.id] = head
end

local function command(model, unit)
    local seen = {}
    while unit do
        if seen[unit.id] or model.reserved[unit.id] or unit.place.id <= 0 then return end
        seen[unit.id] = true
        local head = model.heads[unit.parent]
        if head then return head end
        unit = model.units[unit.parent]
        if unit and unit.kind == "division" then return end
    end
end

local function classify(unit, head)
    if #unit.parts == 0 or #unit.parts ~= unit.members or head.protected[unit.place.id] then return false end
    local guard, softness = false, 0
    unit.fast = true
    for _, part in ipairs(unit.parts) do
        if part.strength <= 0 or part.type == "paratrooper_brigade" or part.type == "hq_brigade" then return false end
        softness = softness + floor(part.softness * 1000 + 0.5)
        if floor(part.speed * 1000 + 0.5) < 2000 then unit.fast = false end
        if mobile[part.type] then unit.mobile = true end
        if guards[part.type] then guard = true end
        if part.type == "bergsjaeger_brigade" and unit.place.terrain[1] == "mountain"
            and head.assigned[unit.place.id] then unit.mountain = true end
    end
    return not (guard and softness >= 500 * #unit.parts and (unit.place.points > 9 or unit.place.depot))
end

local function roster(model, units)
    for _, unit in ipairs(units) do
        model.units[unit.id] = unit
        unit.children = {}
    end
    for _, unit in ipairs(units) do
        local parent = model.units[unit.parent]
        if parent then parent.children[#parent.children + 1] = unit end
        if unit.kind == "division" then
            local head = command(model, unit)
            if head then
                local id = unit.place.id
                local area = unit.place.area > 0 and unit.place.area or model.areas[id] or 0
                unit.area = area
                head.have[area] = (head.have[area] or 0) + 1
                model.idle[id] = (model.idle[id] or 0) + 1
                if classify(unit, head) then
                    unit.order = formationOrder(unit.key)
                    head.land[#head.land + 1] = unit
                end
            end
        end
    end
end

local function connected(donor, taker)
    for id in pairs(donor.areas) do
        if taker.areas[id] then return true end
    end
    if donor.location <= 0 or taker.location <= 0 then return false end
    return donor.location == taker.location or donor.land_routes and donor.land_routes[taker.id] or false
end


local function touches(model, unit, taker)
    if unit.area == 0 or taker.areas[unit.area] then return true end
    if not model.adjacent then
        model.adjacent = {}
        for id, area in pairs(model.areas) do
            local adjacent = model.adjacent[area] or {}
            model.adjacent[area] = adjacent
            for edge in (sites[id] or ""):gmatch("(%d+):%d+") do
                local other = model.areas[tonumber(edge)]
                if other then adjacent[other] = true end
            end
        end
    end
    for area in pairs(model.adjacent[unit.area] or {}) do
        if taker.areas[area] then return true end
    end
    return false
end

local function nearest(taker, id)
    local least = 1000000
    for _, target in ipairs(taker.fronts) do
        local square = distance.squared(id, target)
        if square and square < least then least = square end
    end
    return floor(math.sqrt(least))
end

local function ratio(count, need)
    if need <= 0 then return 1 end
    return single(count / need)
end

local function quota(donor, taker, linked)
    local first, later = 0.4, 0.15
    if taker.candidate then
        if donor.candidate then first, later = 0.35, 0.125 else first, later = 0.3, 0.1 end
    end
    local wanted, minimum, fast = 0, 0, false
    local theirs = ratio(donor.count, donor.need)
    local ours = ratio(taker.count, taker.need)
    if theirs - single(first) > ours and theirs - single(later) > ours then
        while wanted < taker.need - taker.count and wanted < donor.count do
            wanted = wanted + 1
            if ratio(donor.count - wanted, donor.need) - single(later)
                <= ratio(taker.count + wanted, taker.need) then break end
        end
    end
    if linked and taker.candidate then
        if not donor.candidate then
            minimum, fast = donor.count - donor.need, true
        elseif donor.count > 2 * donor.need then
            minimum = floor((donor.count - donor.need) / 2)
        end
    end
    wanted = min(max(wanted, minimum), 3 * taker.need - taker.count, donor.count)
    local divisor = donor.count - wanted - minimum
    local scale = divisor > 0 and single(1 - min(single(wanted / divisor), 1)) or 1
    return wanted, fast, scale
end

local function idle(model, unit)
    local id = unit.place.id
    return model.border[id] and model.idle[id] - 1 or 1000
end

local function available(model, donor, unit, kept)
    return not unit.given and donor.have[unit.area] > (kept[unit.area] or 0) and idle(model, unit) > 0
end

local function take(model, donor, unit, picked)
    unit.given = true
    donor.have[unit.area] = donor.have[unit.area] - 1
    model.idle[unit.place.id] = model.idle[unit.place.id] - 1
    picked[#picked + 1] = unit
end

local function score(model, unit, parents)
    local value = single(unit.near * (parents[unit.parent] and 15 or 10))
    if not unit.touches then value = single(value * 0.25) end
    if unit.mountain then value = single(value / 3) end
    return single(value * single(min(idle(model, unit), 100) / 100))
end

local function pick(model, donor, taker, wanted, fast, kept)
    local candidates, most = {}, 0
    for _, unit in ipairs(donor.land) do
        if available(model, donor, unit, kept) and (not fast or unit.fast) then
            unit.distance = nearest(taker, unit.place.id)
            most = max(most, unit.distance)
            candidates[#candidates + 1] = unit
        end
    end
    if most == 0 then most = 0.1 end
    for _, unit in ipairs(candidates) do
        unit.near = single(1 - unit.distance / most)
        unit.touches = touches(model, unit, taker)
    end
    local picked, parents = {}, {}
    while #picked < wanted do
        local best, highest = nil, 0
        for _, unit in ipairs(candidates) do
            if available(model, donor, unit, kept) and not (donor.candidate and not fast and unit.mobile) then
                local value = score(model, unit, parents)
                if value > highest then best, highest = unit, value end
            end
        end
        if not best then break end
        take(model, donor, best, picked)
        if best.parent ~= donor.id then parents[best.parent] = true end
    end
    return picked
end

local function roll(model, picked)
    local parents, seen, chosen, result = {}, {}, {}, {}
    for _, unit in ipairs(picked) do
        chosen[unit.id] = true
        local parent = model.units[unit.parent]
        if parent and not seen[parent.id] and (parent.kind == "corps" or parent.kind == "army") then
            seen[parent.id] = true
            parents[#parents + 1] = parent
        end
    end
    for _, parent in ipairs(parents) do
        local whole = #parent.children + #parent.parts == parent.members
        for _, child in ipairs(parent.children) do
            if not chosen[child.id] then whole = false end
        end
        if whole then
            parent.divisions = 0
            for _, child in ipairs(parent.children) do
                chosen[child.id] = nil
                parent.divisions = parent.divisions + (child.divisions or 1)
            end
            chosen[parent.id] = true
            picked[#picked + 1] = parent
        end
    end
    for _, unit in ipairs(picked) do
        if chosen[unit.id] then result[#result + 1] = unit end
    end
    return result
end

local function post(model, donor, taker, picked)
    if #picked == 0 then return end
    donor.count, taker.count = donor.count - #picked, taker.count + #picked
    for _, unit in ipairs(roll(model, roll(model, picked))) do
        model.orders[#model.orders + 1] = {
            unit = unit.id, head = taker.id, donor = donor.id, divisions = unit.divisions or 1
        }
    end
end

local function give(model, donor, taker, linked)
    local limit = min(3 * taker.need - taker.count, donor.count)
    if limit < 1 or not taker.candidate and donor.war
        and (donor.stance <= 2 or taker.count >= floor(2 * #taker.area / 3)) then return end
    local wanted, fast, scale = quota(donor, taker, linked)
    local kept = {}
    for area in pairs(donor.have) do
        local need = donor.needByArea[area]
        if need and need > 0 then kept[area] = max(1, even(single(need * scale))) end
    end
    if linked and taker.candidate and not donor.candidate and taker.need > donor.need then
        local picked = {}
        for _, unit in ipairs(donor.land) do
            if #picked >= limit then break end
            if unit.mobile and available(model, donor, unit, kept) then take(model, donor, unit, picked) end
        end
        wanted = min(wanted, limit - #picked)
        post(model, donor, taker, picked)
    end
    if wanted > 0 then post(model, donor, taker, pick(model, donor, taker, wanted, fast, kept)) end
end

local function balance(frame)
    local model = {heads = {}, units = {}, areas = {}, border = {},
        reserved = {}, preparing = {}, idle = {}, orders = script.list()}
    if #frame.heads < 2 then return model.orders end
    for key, site in pairs(frame.territory) do
        local id = tonumber(key)
        if site.area > 0 then model.areas[id] = site.area end
    end
    for _, group in ipairs({frame.preparing, frame.attackers, frame.defenders}) do
        for _, target in ipairs(group) do model.preparing[target] = true end
    end
    for _, ally in ipairs(frame.allies) do model.preparing[ally] = nil end
    for _, head in ipairs(frame.heads) do prepare(model, head) end
    roster(model, frame.units)
    for _, head in ipairs(frame.heads) do table.sort(head.land, ordered) end
    table.sort(frame.heads, function(left, right)
        if left.rank ~= right.rank then return left.rank > right.rank end
        return ordered(left, right)
    end)
    for _, taker in ipairs(frame.heads) do
        if taker.need >= taker.count or taker.candidate then
            local donors = {}
            for index = #frame.heads, 1, -1 do
                local donor = frame.heads[index]
                if donor ~= taker and donor.count > 0 and #donor.land > 0 then
                    local linked = connected(donor, taker)
                    table.insert(donors, linked and 1 or #donors + 1, {head = donor, linked = linked})
                end
            end
            for _, donor in ipairs(donors) do give(model, donor.head, taker, donor.linked) end
        end
    end
    return model.orders
end

return {ai_theatre_balance = balance}
