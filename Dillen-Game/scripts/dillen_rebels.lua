#!lua binary64
local sites = require("dillen_weather_map").sites

local function threshold(risk)
    local milli = math.floor(math.max(0, risk) * 1000 + 0.5)
    local whole = math.floor(milli / 50)
    local over = milli % 50
    if over > 25 or (over == 25 and whole % 2 == 1) then whole = whole + 1 end
    return whole
end

local function country_order(frame)
    local tags = script.list()
    table.sort(frame.countries, function(left, right)
        if left.position == right.position then return left.tag < right.tag end
        return left.position < right.position
    end)
    for _, country in ipairs(frame.countries) do tags[#tags + 1] = country.tag end
    return tags
end

local function held_order(frame)
    local rolls, thresholds, unresolved = script.list(), {}, 0
    for site, province in pairs(frame.held) do
        if frame.position < 0 or province.day ~= frame.day or province.risk < 0 then
            unresolved = unresolved + 1
        else
            rolls[#rolls + 1] = site
            thresholds[site] = threshold(province.risk)
        end
    end
    table.sort(rolls, function(left, right) return frame.held[left].id < frame.held[right].id end)
    return { rolls = rolls, thresholds = thresholds, range = frame.played > 0 and 10000 or 20000,
        eligible = #rolls, unresolved = unresolved }
end

local function independence(frame)
    local adjacent = {}
    local edges = sites[frame.province]
    if not edges then return nil end
    for province in edges:gmatch("(%d+):%d+") do adjacent[tonumber(province)] = true end
    local winner, best, ambiguous = "", 0, false
    table.sort(frame.candidates, function(left, right) return left.position < right.position end)
    for _, country in ipairs(frame.candidates) do
        local capital = country.original > 0 and country.original or country.capital
        local home = capital == frame.province
        if country.tag ~= "REB" and (country.core > 0 or home or adjacent[capital]) then
            local score = 1000 + (country.core > 0 and 200000 or 0) + (home and 300000 or 0)
            if score > best then
                winner, best, ambiguous = country.tag, score, false
            elseif score == best and country.core > 0 then
                ambiguous = true
            end
        end
    end
    if ambiguous then return nil end
    return winner
end

local function matches(conditions, frame)
    for _, tag in ipairs(conditions.controlled_by or {}) do
        if (tag == "owner" and frame.owner or tag) ~= frame.holder then return false end
    end
    for _, building in ipairs(conditions.has_building or {}) do
        if (frame.levels[building] or 0) <= 0 then return false end
    end
    for _, inverse in ipairs(conditions["not"] or {}) do
        if matches(inverse, frame) then return false end
    end
    return true
end

local function choose(frame)
    local freed, highest, chosen = independence(frame), 0, nil
    table.sort(frame.types, function(left, right) return left.order < right.order end)
    for _, kind in ipairs(frame.types) do
        if frame.requested ~= "" then
            if kind.key == frame.requested then chosen = kind end
        elseif not kind.triggered and (kind.independence == "none" or freed ~= "") then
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
    if chosen.independence ~= "none" and (not freed or freed == "") then
        return {status = "undetermined_independence"}
    end
    local target = chosen.independence ~= "none" and freed or ""
    local reuse = 0
    for _, faction in ipairs(frame.factions) do
        if faction.kind == chosen.key and ((target ~= "" and faction.independence == target)
            or (target == "" and chosen.area == "nation" and faction.owner == frame.owner)) then
            if faction.serial <= 0 then return {status = "unknown_faction_order"} end
            if reuse == 0 or (target ~= "" and faction.serial < reuse)
                or (target == "" and faction.serial > reuse) then reuse = faction.serial end
        end
    end
    return {status = "ready", kind = chosen.key, independence = target, reuse = reuse}
end

local function month_due(frame)
    local first
    for _, key in ipairs(frame.candidates) do
        local held = frame.holdings[key]
        if not held then return false end
        if not first or held.units < first.units then first = held end
    end
    if not first or frame.delay < 0 then return false end
    local day = math.floor(first.units / frame.units_per_day)
    for offset = 0, frame.delay - 1 do
        day = day + frame.month_lengths[(first.month - 1 + offset) % #frame.month_lengths + 1]
    end
    return day <= math.floor(frame.now / frame.units_per_day)
end

local function faction_order(frame)
    table.sort(frame.serials)
    return frame.serials
end

return {
    rebels_country_order = country_order,
    rebels_held_order = held_order,
    rebels_choose = choose,
    rebels_month_due = month_due,
    rebels_faction_order = faction_order
}
