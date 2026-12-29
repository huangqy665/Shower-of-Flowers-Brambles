#!lua binary64
local function milli(value)
    local magnitude = math.floor(math.abs(value) * 1000 + 0.5)
    return value < 0 and -magnitude or magnitude
end

local function quotient(value, divisor)
    if value < 0 then return -math.floor(-value / divisor) end
    return math.floor(value / divisor)
end

local function equipped(frame, brigade, models)
    assert(brigade.model < 0 or brigade.levels_known, "missing installed model for " .. brigade.type)
    local model = models[brigade.type]
    if not model then
        model = {}
        models[brigade.type] = model
    end
    local installed = {}
    for technology in pairs(brigade.levels) do
        installed[#installed + 1] = technology
    end
    table.sort(installed)
    for _, technology in ipairs(installed) do
        local levels = model[technology]
        if not levels then
            levels = {}
            model[technology] = levels
        end
        local level = brigade.levels[technology]
        if not levels[level] then levels[level] = {} end
        model = levels[level]
    end
    if model[0] then return model[0] end
    local stats = {}
    for key, base in pairs(frame.types[brigade.type]) do
        stats[key] = milli(base)
    end
    local branch = string.lower(brigade.type)
    for _, technology in ipairs(installed) do
        local level = brigade.levels[technology]
        local definition = assert(frame.technologies[technology], "unknown installed technology " .. technology)
        local effects = definition[branch]
        for _, block in ipairs(effects or {}) do
            for key, amount in pairs(block) do
                if stats[key] then
                    local times = key == "toughness" and 2 * level or level
                    stats[key] = stats[key] + times * milli(amount)
                end
            end
        end
    end
    model[0] = stats
    return stats
end

local function unitPower(frame, unit, models)
    local power, frontage, strength, organisation, defence = 0, 0, 0, 0, 0
    for _, brigade in ipairs(unit.brigades) do
        local stats = equipped(frame, brigade, models)
        local current = milli(brigade.strength)
        local maximum = brigade.maximum and milli(brigade.maximum) or 0
        local share = maximum > 0 and quotient(current * 1000, maximum) or 1000
        defence = defence + (brigade.type == "hq_brigade" and quotient(share, 3) or share)
        local readiness = milli(brigade.organisation)
        local attack = stats.soft_attack + stats.hard_attack + stats.ap_attack
        local defence = quotient(stats.defensiveness + stats.toughness, 10)
        local value = quotient((attack + defence + stats.armor_value) * (2000 - stats.softness), 1000)
        local armed = quotient(quotient(current, 100) * value, 1000)
        power = power + quotient(armed * quotient(readiness, 100), 1000)
        if stats.combat_width > 0 then
            frontage = frontage + 1
            strength = strength + current
            organisation = organisation + readiness
        end
    end
    return power, frontage > 0 and strength >= frontage * 100 and organisation >= frontage * 1000, defence
end

local function blocked(unit)
    if (unit.route[#unit.route] or 0) > 0 then return true end
    local order = unit.order == "none" and unit.mission or unit.order
    if order == "none" or order == "move" or order == "tactical_move" then return false end
    return (unit.destination[1] or 0) > 0 or (order ~= "support_attack" and order ~= "carrier_protection")
end

local function nearest(heads, parents, key)
    local visited = {}
    while key and not visited[key] do
        if heads[key] then return key end
        visited[key] = true
        key = parents[key] and parents[key][1]
    end
end

local function plan_armies(frame)
    local by_head, by_province, by_unit, stances = {}, {}, {}, {}
    local models = {}
    local parents = frame.carriers
    for _, unit in ipairs(frame.units) do
        parents[unit.key] = unit.parents
        if unit.kind == "theatre" then
            by_head[unit.key] = {our_power = 0, land_brigades = 0, division_count = 0}
            stances[unit.key] = unit.stance
        end
    end

    for _, unit in ipairs(frame.units) do
        local power, canFight, defence = unitPower(frame, unit, models)
        by_unit[unit.key] = power
        local brigades = #unit.brigades
        local division = unit.kind == "division"
        local place = unit.places[1]
        if place and place.id > 0 then
            local id = tostring(math.floor(place.id))
            local row = by_province[id]
            if not row then
                row = {defence = 0, power = 0, brigades = 0, divisions = 0, formations = 0, fighting_brigades = 0}
                by_province[id] = row
            end
            row.power = row.power + power
            row.defence = row.defence + defence
            row.brigades = row.brigades + brigades
            row.formations = row.formations + 1
            if division then row.divisions = row.divisions + 1 end
            if canFight then row.fighting_brigades = row.fighting_brigades + brigades end
        end

        local function count(head)
            if not head then return end
            local row = by_head[head]
            row.land_brigades = row.land_brigades + brigades
            if not division then return end
            local value = power
            if place and place.id > 0 and stances[head] < 3 and not blocked(unit) then
                value = quotient(value * (1000 + 80 * place.fort), 1000)
            end
            row.our_power = row.our_power + value
            row.division_count = row.division_count + 1
        end

        if not frame.taken or not frame.taken[unit.key] then
            local command = nearest(by_head, parents, unit.key)
            local carrier = nearest(by_head, parents, unit.carriers[1])
            count(command)
            if carrier ~= command then count(carrier) end
        end
    end
    return {by_head = by_head, by_province = by_province, by_unit = by_unit}
end

return {plan_armies = plan_armies}
