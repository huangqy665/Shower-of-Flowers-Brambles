#!lua binary64
local geography = require("dillen_map_distance")
local floor, min, max, trunc = math.floor, math.min, math.max, math.modf

local function even(value)
    local whole = floor(value)
    local fraction = value - whole
    if fraction > 0.5 or (fraction == 0.5 and whole % 2 == 1) then return whole + 1 end
    return whole
end

local function single(value)
    if value == 0 or (value % 1 == 0 and math.abs(value) <= 16777216) then return value end
    local mantissa, exponent = math.frexp(value)
    return math.ldexp(even(mantissa * 16777216), exponent - 24)
end

local function thousandths(value)
    return floor(single(single(single(value) + 0.0005) * 1000))
end

local function rounded(value)
    return even(single(value / 1000))
end

local function coordinate(value)
    local raw = value * 1000
    local nearest = floor(raw + 0.5)
    if nearest / 1000 == value then return nearest end
    return (trunc(raw))
end

local function personality(country)
    local accepted = country.accepted
    local share = thousandths(1 / max(#accepted, 1))
    local ruling = country.ideology:lower()
    local military, diplomacy, capital = 0, 0, 0
    for index, ideology in ipairs(accepted) do
        local weight = ideology.name:lower() == ruling and share * 2 or share
        local horizontal, vertical = coordinate(ideology.x), coordinate(ideology.y)
        local half = trunc(vertical / 2)
        local arms, industry = half, 0
        if vertical > 0 then
            arms = arms + (horizontal < 0 and floor(330 * (vertical - horizontal) / 1000)
                or floor((vertical + horizontal) / 2))
        end
        if horizontal < 0 then
            industry = -horizontal
        elseif vertical < 0 then
            industry = trunc((horizontal + vertical) / 2)
        end
        local relations = (200 - floor(math.abs(horizontal) / 1000)) * 500 - half
        military = military + trunc(arms * weight / 1000)
        diplomacy = diplomacy + trunc(relations * weight / 1000)
        capital = capital + trunc(industry * weight / 1000)
    end
    local threshold = max(military + diplomacy + capital, 1000) * 400
    if military * 1000 >= threshold then return "military" end
    if diplomacy * 1000 >= threshold then return "diplomacy" end
    if capital * 1000 >= threshold then return "capital" end
    return "balanced"
end

local function capped(cap)
    return { cap = cap, order = {}, weights = {} }
end

local function add(list, key, delta)
    if delta == 0 then return end
    local order, weights = list.order, list.weights
    local previous = weights[key]
    if previous then
        for index, listed in ipairs(order) do
            if listed == key then
                table.remove(order, index)
                break
            end
        end
        weights[key] = nil
    end
    local total = (previous or 0) + delta
    if total < 1 then return end
    if #order == list.cap then
        if total <= weights[order[list.cap]] then return end
        weights[table.remove(order)] = nil
    end
    local first, last = 1, #order + 1
    while first < last do
        local middle = floor((first + last) / 2)
        if weights[order[middle]] >= total then first = middle + 1 else last = middle end
    end
    table.insert(order, first, key)
    weights[key] = total
end

local function scale(weights)
    local top = 0
    for tag, weight in pairs(weights) do
        if weight > top then top = weight end
    end
    if top > 400 then
        local ratio = floor(top * 1000 / 400)
        for tag, weight in pairs(weights) do
            weights[tag] = weight == top and 400 or rounded(floor(weight * 1000000 / ratio))
        end
    end
    return weights
end

local function tagSet(tags)
    local result = {}
    if not tags then return result end
    for index, tag in ipairs(tags) do result[tag] = true end
    return result
end

local function provinces(country, plan, player)
    local owners, totals = {}, {}
    if country.tag ~= player or country.enabled then
        for index, step in ipairs(country.walk or {}) do
            if step.list == "conquer" then
                if step.owner ~= country.tag then
                    local key = tostring(step.key)
                    owners[key] = step.owner
                    add(plan.conquer, key, step.weight)
                end
            elseif step.key ~= country.tag then
                add(plan[step.list], step.key, step.weight)
            end
        end
    end
    for index, province in ipairs(country.gains) do
        local owner = province.owner
        if owner and owner ~= "" and owner ~= country.tag and (plan.military or plan.enemies[owner]) then
            local key = tostring(floor(province.id))
            owners[key] = owner
            add(plan.conquer, key, 50)
        end
    end
    for key, weight in pairs(plan.conquer.weights) do
        local owner = owners[key]
        if owner then totals[owner] = (totals[owner] or 0) + weight end
    end
    for index, province in ipairs(country.defenses) do
        add(plan.defend, tostring(floor(province.id)), province.weight)
    end
    return totals
end

local function distance(home, away)
    local square = geography.squared(home, away)
    if not square and (home == 0 or away == 0) then
        local site = require("dillen_weather_map").sites[max(home, away)]
        if not site then return 0 end
        local east, north = site:match("^(%d+) (%d+) ")
        local across, rise = tonumber(east) - 1, tonumber(north) - 1
        if across < 0 or rise < 0 then return 0 end
        across = min(across, geography.width - across)
        square = (across * across + rise * rise) * 16
    end
    return square and floor(math.sqrt(square)) or math.huge
end

local function factionTerm(country, other)
    if other.faction == "" then return 0 end
    if other.faction_group == "fascism" then return other.leader and 400000 or 200000 end
    if other.faction_group == "communism" then return other.leader and 200000 or 100000 end
    if other.faction_group == "democracy" and country.faction ~= "" then
        return country.faction_group == "fascism" and 300000 or 200000
    end
    return 0
end

local function threat(world, country, plan, other, adjacent, strength, remaining)
    local tag = other.tag
    if strength < 500 and floor(country.owned * 1000 / other.owned) > 3000 then return end
    if not adjacent and (remaining <= 0 or country.owned >= other.owned or country.regiments >= other.regiments) then
        return
    end
    local score = factionTerm(country, other)
    if not world.exceptions[tag][country.tag] then score = score + 100000 end
    if country.owned == 1 and other.owned > 1 then score = score + min(other.owned, 4) * 50000 end
    if tag ~= world.player and world.kinds[tag] == "military" then score = floor(score * 1.5) end
    if adjacent then
        local border = (plan.shares[tag] or 0) * 25 + 100000
        if plan.touches[tag] then border = floor(border * 1.5) end
        if plan.borders[tag] then border = floor(border * 1.5) end
        score = score + border
    end
    local value = floor(score * min(strength, 4000) / 1000)
    if not adjacent then value = floor(floor(remaining * 1000 / plan.reach) * value / 1000) end
    if value > 1000 then plan.threats[tag] = rounded(value) end
end

local function rival(world, plan, tag, adjacent, power, remaining)
    if power < 340 or power > 3000 then return end
    local score = adjacent and 100000 or remaining * 500
    if score <= 0 then return end
    if plan.enemies[tag] then score = score + 50000 end
    if not plan.exceptions[tag] then score = score + 50000 end
    if plan.kind == "capital" and world.kinds[tag] == "capital" then score = score + 100000 end
    local base = score + 25000
    local value = power < 1000 and floor(power * base / 1000) or floor(base * 1000 / power)
    if value >= 1000 then add(plan.rivals, tag, rounded(value)) end
end

local function historicalFriend(plan, tag)
    return plan.historical[tag] and (plan.antagonists.weights[tag] or 0) < 1 and plan.exceptions[tag]
end

local function topOverlord(world, other)
    local current = other
    for depth = 1, world.count do
        if current.overlord == "" then break end
        current = world.byTag[current.overlord]
        if not current then return nil end
    end
    return current
end

local function antagonism(world, country, plan, other, adjacent, strength, remaining)
    local tag = other.tag
    local conquests = plan.conquests[tag] or 0
    if conquests > 0 and other.overlord ~= "" then
        local top = topOverlord(world, other)
        if top and top ~= other and not historicalFriend(plan, top.tag) then
            if top ~= country then add(plan.antagonists, top.tag, rounded(conquests * 1000)) end
            return
        end
    end
    local size = floor(other.owned * 1000 / country.owned)
    local power = floor((size + strength) / 2)
    local score = min(800000, floor(6000 / min(other.owned, 6)) * conquests)
    if adjacent and plan.military then
        local border = (plan.shares[tag] or 0) * 100 + 25000
        if plan.touches[tag] then border = floor(border * 1.25) end
        if plan.borders[tag] then border = floor(border * 1.25) end
        score = score + border
    end
    if not plan.exceptions[tag] then score = score + 50000 end
    if country.overlord == tag and power < 2000 then score = score + 300 * (2100 - power) end
    if historicalFriend(plan, tag) then score = 0 end
    if plan.allies[tag] then
        score = score - 400000
    elseif world.ideologies[country.tag] == world.ideologies[tag] then
        score = score - (plan.military and 200000 or plan.diplomat and 400000 or 300000)
    end
    if country.group ~= other.group then
        score = score + 50000
        if plan.touches[tag] or (adjacent and plan.military) then score = score + 150000 end
    end
    if other.faction ~= "" then score = score + (country.faction ~= "" and 400000 or -400000) end
    if score > 0 and size < 1000 then
        local bonus = plan.military and 100 or plan.kind == "balanced" and 75 or 50
        score = score + bonus * (1000 - size)
    end
    if score >= 1000 then add(plan.antagonists, tag, rounded(score)) end
    rival(world, plan, tag, adjacent, power, remaining)
end

local function friendship(world, country, plan, other)
    local tag = other.tag
    local ours = other.overlord == country.tag
    if other.overlord ~= "" and not ours then return end
    local neighbours = world.neighbours[tag]
    local adjacent = neighbours[country.tag]
    local small = adjacent and other.owned < plan.smallBelow
    local historical = historicalFriend(plan, tag)
    if adjacent and not historical and plan.conquests[tag] and not ours and not (plan.diplomat and small) then
        return
    end
    local fearedWeight = plan.threats[tag] or 0
    local score = 0
    for feared in pairs(neighbours) do
        local weight = plan.threats[feared]
        if weight and feared ~= tag and fearedWeight <= weight then
            local enemy = world.byTag[feared]
            local strength = floor((other.regiments + 1) * 1000 / (enemy.regiments + 1))
            local size = floor(other.owned * 1000 / enemy.owned)
            score = score + weight * min(floor((strength + size) / 2), 4000)
        end
    end
    if world.ideologies[country.tag] == world.ideologies[tag] then
        score = score + 100000
    elseif country.group == other.group then
        score = score + 50000
    else
        score = score - 100000
    end
    if small then
        local more = country.owned - other.owned
        if plan.diplomat and more > 0 then add(plan.vassals, tag, more * 10) end
        if ours then score = score + more * 10000 end
    end
    if plan.diplomat then score = score + floor(fearedWeight / 2) * 1000 end
    if country.faction ~= "" then
        if country.faction == other.faction then
            score = score + 600000
        elseif other.faction ~= "" then
            score = score - 200000
        end
    end
    if historical then score = score + 400000 end
    if score >= 1000 then add(plan.friends, tag, rounded(score)) end
end

local function protect(country, plan, other)
    local strength = floor(other.regiments * 1000 / max(country.regiments, 1))
    local size = floor(other.owned * 1000 / country.owned)
    if floor((strength + size) / 2) >= 660 then return end
    local weight = (plan.exceptions[other.tag] and 0 or 25) + (size <= 200 and 25 or 0)
    if weight > 0 then add(plan.protection, other.tag, weight + (other.owned == 1 and 10 or 0)) end
end

local function make(world, country)
    local kind = personality(country)
    local military, diplomat = kind == "military", kind == "diplomacy"
    local plan = {
        kind = kind, military = military, diplomat = diplomat,
        threats = {}, antagonists = capped(7), rivals = capped(4), friends = capped(diplomat and 14 or 7),
        vassals = capped(10), protection = capped(diplomat and 12 or 6),
        conquer = capped(military and 60 or 40), defend = capped(1000),
        shares = {}, touches = tagSet(country.touches), borders = tagSet(country.borders),
        historical = tagSet(country.historical), allies = tagSet(country.allies),
        enemies = tagSet(country.enemies), exceptions = world.exceptions[country.tag],
        reach = min(country.owned * 28, 1200), smallBelow = rounded(thousandths(country.owned * 1.5))
    }
    plan.conquests = provinces(country, plan, world.player)
    local total = 0
    for tag, count in pairs(country.shares) do total = total + count end
    if total > 0 then
        for tag, count in pairs(country.shares) do plan.shares[tag] = floor(count * 1000 / total) end
    end
    for index, other in ipairs(world.ordered) do
        if other ~= country and other.overlord ~= country.tag
            and (country.faction == "" or other.faction ~= country.faction) then
            local adjacent = world.neighbours[other.tag][country.tag]
            local strength = floor((other.regiments + 1) * 1000 / (country.regiments + 1))
            local remaining = adjacent and 0 or plan.reach - distance(country.capital, other.capital)
            threat(world, country, plan, other, adjacent, strength, remaining)
            antagonism(world, country, plan, other, adjacent, strength, remaining)
        end
    end
    scale(plan.threats)
    scale(plan.antagonists.weights)
    scale(plan.rivals.weights)
    for index, other in ipairs(world.ordered) do
        if other ~= country then
            friendship(world, country, plan, other)
            if country.owned > 9 and world.neighbours[country.tag][other.tag] then protect(country, plan, other) end
        end
    end
    return {
        kind = kind, threats = plan.threats, antagonists = plan.antagonists.weights, rivals = plan.rivals.weights,
        friends = scale(plan.friends.weights), vassals = scale(plan.vassals.weights),
        protection = scale(plan.protection.weights), conquer = plan.conquer.weights, defend = plan.defend.weights
    }
end

local function rank(frame)
    local actors, result = tagSet(frame.actors), {}
    local world = {
        player = frame.player, count = #frame.countries, ordered = {}, byTag = {},
        neighbours = {}, exceptions = {}, kinds = {}, ideologies = {}
    }
    for index, country in ipairs(frame.countries) do
        local tag = country.tag
        world.byTag[tag] = country
        if tag ~= "REB" and country.owned > 0 then
            world.ordered[#world.ordered + 1] = country
            world.neighbours[tag] = tagSet(country.neighbours)
            world.exceptions[tag] = tagSet(country.exceptions)
            world.kinds[tag] = country.previous
            world.ideologies[tag] = country.ideology:lower()
        end
    end
    table.sort(world.ordered, function(left, right) return left.position < right.position end)
    local remaining = #frame.actors
    for index, country in ipairs(world.ordered) do
        local tag = country.tag
        if actors[tag] then
            if country.ready then
                country.walk = frame.walks[country.faction]
                result[tag] = make(world, country)
                result[tag].basis = country.basis
                world.kinds[tag] = result[tag].kind
            end
            remaining = remaining - 1
            if remaining == 0 then break end
        elseif country.review and country.ready then
            world.kinds[tag] = personality(country)
        end
    end
    return result
end

return { strategy_rank = rank }
