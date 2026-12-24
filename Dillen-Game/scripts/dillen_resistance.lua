#!lua binary64
local sites = require("dillen_weather_map").sites

local function resistance_target(frame)
    local candidates, ordered = {}, {}
    for _, site in ipairs(frame.neighbors) do candidates[site.id] = site end
    for province in sites[frame.origin]:gmatch("(%d+):%d+") do
        local id = tonumber(province)
        if not candidates[id] then return {status = "unresolved_edge"} end
        ordered[#ordered + 1] = candidates[id]
    end
    if #ordered ~= #frame.neighbors then return {status = "unresolved_edge"} end
    local drawn, target = ordered[frame.draw + 1]
    if drawn and drawn.eligible > 0 then
        target = drawn.id
    else
        for _, site in ipairs(ordered) do
            if site.eligible > 0 then
                target = site.id
                break
            end
        end
    end
    if not target and frame.local_area > 0 then target = frame.origin end
    return {status = target and "selected" or "no_supply_area", province = target or 0,
        draw = frame.draw, drawn = drawn and drawn.id or 0}
end

local function matches(conditions, frame)
    for _, tag in ipairs(conditions.controlled_by or {}) do
        if tag == "owner" then
            if frame.owner ~= frame.holder then return false end
        elseif tag ~= frame.holder then return false end
    end
    for _, key in ipairs(conditions.has_building or {}) do
        if not frame.levels[key] or frame.levels[key] <= 0 then return false end
    end
    for _, inverse in ipairs(conditions["not"] or {}) do
        if matches(inverse, frame) then return false end
    end
    return true
end

local function independence(frame)
    local nearby, winner, highest = {}, "", 0
    for province in sites[frame.province]:gmatch("(%d+):%d+") do nearby[tonumber(province)] = true end
    for _, candidate in ipairs(frame.candidates) do
        local capital = candidate.capital == frame.province
        if candidate.tag ~= "REB" and (candidate.core > 0 or capital or nearby[candidate.capital]) then
            local score = 1000 + (candidate.core > 0 and 200000 or 0) + (capital and 300000 or 0)
            if score > highest then winner, highest = candidate.tag, score end
        end
    end
    return winner
end

local function designations(frame, chosen, keys)
    local taken = {}
    for _, old in ipairs(frame.numbered or {}) do
        taken[old.family] = taken[old.family] or {}
        taken[old.family][old.number] = true
    end
    local function next_name(family, pattern)
        local used = taken[family] or {}
        local number = 1
        while used[number] do number = number + 1 end
        used[number], taken[family] = true, used
        local digit = (number >= 11 and number <= 13) and 0 or number % 10
        local order = ({"ST", "ND", "RD"})[digit] or "TH"
        return {family = family, number = number, order = order, pattern = pattern,
            adjective = frame.sponsor .. "_ADJ"}
    end
    local army = next_name(chosen.key, chosen.key .. "_army")
    local units = {}
    for _, key in ipairs(keys) do
        local short = chosen.unit .. "_short"
        units[key] = next_name(short, "REGIMENT_NAME")
    end
    return army, units
end

local function resistance_rising(frame)
    local free = independence(frame)
    local highest, chosen = 0, nil
    table.sort(frame.types, function(left, right) return left.order < right.order end)
    for _, kind in ipairs(frame.types) do
        if kind.independence == "none" or free ~= "" then
            local chance = assert(kind.chance[1])
            local weight = math.floor(chance.factor and chance.factor[1] or 1) * 1000
            for _, modifier in ipairs(chance.modifier or {}) do
                if matches(modifier, frame) then
                    weight = math.floor(weight * math.floor(modifier.factor[1] * 1000 + 0.5) / 1000)
                end
            end
            if weight > highest then chosen, highest = kind, weight end
        end
    end
    if not chosen then return {status = "no_rebel_type"} end
    local prefix = "underground." .. frame.sponsor .. "." .. tostring(frame.serial)
    local count = math.min(4, math.max(1, math.floor(frame.spawn)))
    local keys = script.list()
    for index = 1, count do keys[index] = prefix .. "." .. tostring(index) end
    local division, parts = designations(frame, chosen, keys)
    return {status = "ready", kind = chosen.key, priority = highest, division = division, parts = parts,
        independence = chosen.independence ~= "none" and free or "",
        name = chosen.key .. "_name", army = chosen.key .. "_army", key = prefix, members = keys}
end

local function milli(value, scale)
    local magnitude = math.floor(math.abs(value) * scale + 0.5)
    return value < 0 and -magnitude or magnitude
end

local function resistance_growth(frame)
    local scale = frame.scale
    if frame.support then
        return milli(frame.support, scale) * milli(frame.support_scale, scale) / (scale * scale)
    end
    return (scale + frame.factor) * milli(frame.gain, scale) / (scale * scale)
end

local function resistance_level(frame)
    local scale = frame.scale
    local strength = milli(frame.strength, scale)
    if frame.cost then
        local cost = milli(frame.cost, scale)
        assert(cost > 0 and strength >= cost)
        return (strength - cost) / scale
    end
    return math.max(0, math.min(strength + frame.growth, frame.limit * scale)) / scale
end

local function first(values)
    return values and values[1] or nil
end

local function contains(values, key)
    if not key then return false end
    for _, value in ipairs(values or {}) do
        if key == value then return true end
    end
    return false
end

local function enemies(peers, tag, other)
    if not tag or not other or tag == other then return false end
    local side = peers[tag]
    return tag == "REB" or other == "REB"
        or side and (contains(side.attackers, other) or contains(side.defenders, other))
end

local function friends(peers, tag, other)
    if tag == other then return true end
    local unit, side = peers[tag], peers[other]
    if not unit or not side then return false end
    local master, bloc = first(unit.masters), first(unit.factions)
    return first(side.masters) == tag or master == other
        or master and master == first(side.masters) or bloc and bloc == first(side.factions)
        or contains(unit.allies, other) or contains(unit.access, other)
        or (contains(unit.fellows, other) or contains(unit.partners, other)) and not enemies(peers, tag, other)
end

local function power(unit)
    local total = 0
    for _, part in ipairs(unit.parts) do
        local function stat(key)
            return milli(part.paid[key] or part.service[key] or part.base[key] or 0, 1000)
        end
        local value
        if part.kind == "regiment" then
            local attack = stat("soft_attack") + stat("hard_attack") + stat("ap_attack")
            local defence = math.floor((stat("defensiveness") + stat("toughness")) / 10)
            value = math.floor((attack + defence + stat("armor_value")) * (2000 - stat("softness")) / 1000)
        elseif part.kind == "wing" then
            value = 500 + stat("air_attack") + stat("air_defence")
        else
            value = math.floor((500 + stat("sea_attack") + stat("sea_defence")) * stat("hull") / 1000)
        end
        local strength = math.floor(milli(part.strength, 1000) / 100)
        local organisation = math.floor(milli(part.organisation, 1000) / 100)
        total = total + math.floor(math.floor(strength * value / 1000) * organisation / 1000)
    end
    return total
end

local function flood(start, allowed, edges)
    local queue, result = {start}, {}
    while #queue > 0 do
        local current = table.remove(queue)
        if allowed[current] then
            allowed[current] = nil
            result[#result + 1] = current
            local neighbors = edges[current]
            for index = #neighbors, 1, -1 do
                local next_id = neighbors[index]
                if allowed[next_id] then queue[#queue + 1] = next_id end
            end
        end
    end
    return result
end

local function front_score(frame, area, land, edges, units, peers)
    local border, hostile = {}, false
    for _, id in ipairs(area) do
        for _, other in ipairs(edges[id]) do
            local side = land[other]
            if side and side.holder ~= frame.holder then
                border[id] = true
                if side.supplied and enemies(peers, frame.holder, side.holder) then hostile = true end
            end
        end
    end
    if not hostile then return 0 end
    local score = 0
    for _, start in ipairs(area) do
        if border[start] then
            local front = flood(start, border, edges)
            local occupied
            for _, id in ipairs(front) do
                if land[id].owner ~= frame.holder then occupied = id; break end
            end
            if occupied then
                local opposing
                for _, other in ipairs(edges[occupied]) do
                    local side = land[other]
                    if side and side.owner == side.holder and enemies(peers, side.owner, frame.holder) then
                        opposing = side.owner
                        break
                    end
                end
                if not opposing then break end
                if not enemies(peers, opposing, frame.actor) then
                    local stationed, allied = 0, 0
                    for _, id in ipairs(front) do
                        for _, unit in ipairs(units[id] or {}) do
                            local owner = first(unit.lenders) or first(unit.owners)
                            if friends(peers, owner, frame.holder) then
                                stationed = stationed + power(unit)
                            elseif friends(peers, owner, opposing) then
                                allied = allied + power(unit)
                            end
                        end
                    end
                    if allied == 0 or math.floor(stationed * 1000 / allied) >= 1100 then
                        local gain = math.floor((stationed - allied) * 100 / 1000)
                        if frame.holder == frame.actor then gain = math.floor(gain * 1500 / 1000) end
                        score = score + gain
                    end
                end
            end
        end
    end
    return math.min(1000, score)
end

local function mission(count, size, ready, score)
    local rest = 1000 - score
    local spread = 20 + math.floor(20 * rest / 1000)
    if math.floor(count * 32768 / math.min(size, 200)) < math.floor(spread * 32768 / 1000) then
        return "spread"
    end
    return ready < math.floor(count * rest / 1000) and "build_up" or "revolt"
end

local function resistance_orders(frame)
    local land, available, edges, bases, peers, units = {}, {}, {}, {}, {}, {}
    for _, country in ipairs(frame.peers) do peers[country.tag] = country end
    for _, site in ipairs(frame.adjacent) do
        land[site.id] = {owner = first(site.owners), holder = first(site.holders) or (site.rebels > 0 and "REB" or nil),
            supplied = site.supplied > 0}
    end
    local controlled = {}
    for _, site in ipairs(frame.controlled) do
        local id = site.id
        land[id] = {owner = first(site.owners), holder = frame.holder, supplied = site.supplied > 0}
        if site.supplied > 0 then
            controlled[#controlled + 1] = id
            available[id] = true
            local list = {}
            for neighbor in sites[id]:gmatch("(%d+):%d+") do list[#list + 1] = tonumber(neighbor) end
            edges[id] = list
        end
    end
    for _, base in ipairs(frame.networks) do bases[base.id] = base end
    for _, unit in ipairs(frame.forces) do
        local id = first(unit.location)
        if id then
            units[id] = units[id] or {}
            units[id][#units[id] + 1] = unit
        end
    end
    local orders = {}
    table.sort(controlled)
    for _, start in ipairs(controlled) do
        if available[start] then
            local area = flood(start, available, edges)
            local group, ready = {}, 0
            for _, id in ipairs(area) do
                local base = bases[id]
                if base then
                    group[#group + 1] = base
                    if base.strength >= frame.limit then ready = ready + 1 end
                end
            end
            if #group > 0 then
                local score = front_score(frame, area, land, edges, units, peers)
                local action = mission(#group, #area, ready, score)
                for _, base in ipairs(group) do
                    if base.mission ~= action then orders[tostring(base.id)] = action end
                end
            end
        end
    end
    return orders
end

return {resistance_orders = resistance_orders, resistance_target = resistance_target, resistance_rising = resistance_rising,
    resistance_growth = resistance_growth, resistance_level = resistance_level}
