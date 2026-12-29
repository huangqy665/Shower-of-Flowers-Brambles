#!lua binary64
local floor = math.floor

local function raw(value)
    return floor(value * 1000 + 0.5)
end

local function limit(prefix, suffix)
    local military = defines and defines.military
    return military and military[prefix .. suffix]
end

local function fit(frame)
    local prefix = ({ [0] = "AGGRESSIVE", "DEFENSIVE", "PASSIVE" })[frame.stance]
    if not prefix or not frame.wings or #frame.wings == 0 then return false end
    local strengthLimit = limit(prefix, "_STRENGTH_LIMIT")
    local orgLimit = limit(prefix, "_ORGANISATION_LIMIT")
    if not strengthLimit or not orgLimit then return false end
    local strength, full, organisation, most = 0, 0, 0, 0
    for _, wing in ipairs(frame.wings) do
        if not wing.strength or not wing.organisation or not wing.full or not wing.most
            or wing.full <= 0 or wing.most <= 0 then return false end
        strength = strength + raw(wing.strength)
        full = full + raw(wing.full)
        organisation = organisation + raw(wing.organisation)
        most = most + raw(wing.most)
    end
    local average = floor(most / #frame.wings)
    return full > 0 and average > 0 and floor(strength * 1000 / full) >= raw(strengthLimit)
        and floor(floor(organisation / #frame.wings) * 1000 / average) >= raw(orgLimit)
end

local function worn(frame)
    local threshold = ({ [0] = 500, 250, 100 })[frame.stance]
    if not threshold or not frame.ships or #frame.ships == 0 then return false end
    local damaged = 0
    for _, ship in ipairs(frame.ships) do
        if not ship.strength or not ship.full or raw(ship.full) <= 0 then return false end
        local full = raw(ship.full)
        if floor((full - raw(ship.strength)) * 1000 / full) > threshold then
            damaged = damaged + 1
        end
    end
    return damaged * 2 >= #frame.ships
end

local census = require("dillen_marine").census

local function patrolOrder(frame)
    local ordered = script.list()
    local function before(first, second)
        if first.entry ~= second.entry then return first.entry < second.entry end
        if first.position ~= second.position then return first.position < second.position end
        if first.line ~= second.line then return first.line < second.line end
        return first.column < second.column
    end
    table.sort(frame.fleets, before)
    for index, fleet in ipairs(frame.fleets) do
        local following = frame.fleets[index + 1]
        if following and not before(fleet, following) then break end
        ordered[#ordered + 1] = fleet.key
    end
    return ordered
end

local function contact(frame)
    local ours, theirs = census(frame.ours), census(frame.theirs)
    if not ours or not theirs then return false end
    if ours.subs > 0 and theirs.screens > floor(ours.subs / 3) then return false end
    if frame.mode == "naval_patrol" and frame.tracking then
        return frame.stance == 0 or 5 * ours.heavy >= 3 * theirs.heavy
    end
    if frame.mode == "naval_patrol" then
        return frame.stance == 0 or (frame.stance == 1
            and 5 * ours.heavy >= 3 * theirs.heavy and theirs.power < ours.power)
    end
    return (frame.mode == "naval_intercept" or frame.mode == "naval_sortie")
        and theirs.power <= ours.power
end

local function share(part)
    if not part.key or not part.model or not part.full or not part.strength or raw(part.full) <= 0 then return end
    return floor(raw(part.strength) * 1000 / raw(part.full))
end

local function copyParts(parts)
    local result = {}
    for index, part in ipairs(parts) do result[index] = part end
    return result
end

local function exchange(frame)
    local swaps = script.list()
    if not frame.reserve or not frame.groups or (frame.kind ~= "navy" and frame.kind ~= "air") then return swaps end
    local reserve = copyParts(frame.reserve)
    local groups = {}
    for index, group in ipairs(frame.groups) do
        if group.parts and group.key and group.stance and
            (frame.kind == "air" or (group.priority and group.priority >= 0 and group.priority <= 3)) then
            groups[#groups + 1] = {
                index = index, key = group.key, priority = group.priority,
                stance = group.stance, parts = copyParts(group.parts)
            }
        end
    end
    if frame.kind ~= "air" then
        table.sort(groups, function(first, second)
            if first.priority ~= second.priority then return first.priority > second.priority end
            return first.index < second.index
        end)
    end
    for _, group in ipairs(groups) do
        local threshold = limit(group.stance == 2 and "PASSIVE" or "DEFENSIVE", "_STRENGTH_LIMIT")
        local before = #swaps
        while threshold do
            local least, wornIndex = raw(threshold)
            for index, part in ipairs(group.parts) do
                local ratio = share(part)
                if ratio and ratio < least then least, wornIndex = ratio, index end
            end
            if not wornIndex then break end
            local weakest = group.parts[wornIndex]
            local best, soundIndex = least
            for index, part in ipairs(reserve) do
                local ratio = share(part)
                if part.model == weakest.model and ratio and ratio > best then best, soundIndex = ratio, index end
            end
            if not soundIndex then break end
            local sound = reserve[soundIndex]
            swaps[#swaps + 1] = { group = group.key, sound = sound.key, worn = weakest.key }
            table.remove(reserve, soundIndex)
            table.remove(group.parts, wornIndex)
            reserve[#reserve + 1] = weakest
            group.parts[#group.parts + 1] = sound
        end
        if #swaps > before then swaps[#swaps].group_end = true end
    end
    return swaps
end

local min, max = math.min, math.max

local function product(first, second)
    return floor(first * second / 1000)
end

local function worth(frame)
    local sum = 0
    for _, part in ipairs(frame.parts) do
        local body = product(raw(part.organisation), raw(part.strength))
        local circumstances = product(raw(part.attack), raw(part.defence))
        sum = sum + product(body, circumstances)
    end
    return sum
end

local function flightAllowed(frame)
    if not frame.cloud or not defines or not defines.weather then return false end
    local threshold = defines.weather.ALLOWEDTOFLYTHRESHOLD
    return threshold == nil or frame.cloud < raw(threshold)
end

local weatherMap = require("dillen_weather_map")
local daylightChange = {-6000, -3000, 0, 3000, 6000, 12000, 6000, 3000, 0, -3000, -6000, -12000}

local separation = require("dillen_map_distance").squared

local function single(value)
    if value == 0 then return 0 end
    local fraction, exponent = math.frexp(math.abs(value))
    local scaled = math.ldexp(fraction, 24)
    local whole = floor(scaled)
    if scaled - whole > 0.5 or (scaled - whole == 0.5 and whole % 2 == 1) then whole = whole + 1 end
    return math.ldexp(value < 0 and -whole or whole, exponent - 24)
end

local function areaContains(frame)
    local squared, across, rise = separation(frame.centre, frame.target)
    if not squared or not frame.radius or floor(math.sqrt(squared)) > frame.radius then return false end
    if frame.shape == "circle" then return true end
    if frame.shape ~= "cone" or not frame.angle or not frame.width then return false end
    if frame.centre == frame.target then return true end
    local turn = 6.2831854820251465
    local angle = single(frame.angle / 360 * turn)
    local half = single(frame.width / 360 * turn) * 0.5
    local bearing = single(single(math.atan2(rise, across)) + 4.7123891115188599)
    local high = single(math.fmod(single(angle + half), turn))
    local low = single(math.fmod(single(angle - half), turn))
    local at = single(math.fmod(bearing, turn))
    if high > low then return at >= low and at <= high end
    return at >= low or at <= high
end

local function arrivalAllowed(frame)
    if frame.period == 2 then return true end
    local site = weatherMap.sites[frame.target]
    if not site or (frame.period ~= 0 and frame.period ~= 1) or not frame.length or not frame.progress
        or not frame.speed or not frame.units or not frame.months or #frame.months ~= 12
        or not frame.units_per_day or frame.units_per_day <= 0 then return false end
    local centre, east, north = site:match("^%d+ (%d+) (%-?%d+) (%-?%d+)")
    if not centre or weatherMap.width <= 0 or weatherMap.height < 2 then return false end
    local speed = raw(frame.speed)
    local left = max(0, raw(frame.length) - raw(frame.progress))
    local arrival = frame.units + (speed > 0 and math.ceil(left / speed) or 0)
    local year = 0
    for _, days in ipairs(frame.months) do
        if days <= 0 then return false end
        year = year + days
    end
    local day = floor(arrival / frame.units_per_day) % year
    local month = 1
    while day >= frame.months[month] do
        day = day - frame.months[month]
        month = month + 1
    end
    local half = floor(weatherMap.height / 2)
    if tonumber(north) < half then month = (month + 5) % 12 + 1 end
    local latitude = floor(max(tonumber(centre) - half, 0) * 1000 / half)
    local shift = math.modf(latitude * daylightChange[month] / 2000000)
    local hour = (math.modf(tonumber(east) * 24 / weatherMap.width) + 12 + arrival % frame.units_per_day) % 24
    return (hour >= 6 - shift and hour <= 18 + shift) == (frame.period == 0)
end

local weatherKeys = {
    "NAVALWINDSPEEDMODIFIER", "NAVALRAINMODIFIER", "SPOTTINGRAINMODIFIER",
    "SPOTTINGCLOUDMODIFIER", "FIRINGRANGEMODIFIER"
}
for _, prefix in ipairs({"AIR", "BOMB"}) do
    for _, suffix in ipairs({"WINDSPEEDMODIFIER", "CLOUDMODIFIER", "RAINMODIFIER", "LOWTEMPERATURETHRESHOLD",
        "LOWTEMPERATUREIMPACT", "HIGHTEMPERATURETHRESHOLD", "HIGHTEMPERATUREIMPACT"}) do
        weatherKeys[#weatherKeys + 1] = prefix .. suffix
    end
end

local function conditions(frame)
    local cell = frame.cells and frame.cells[1]
    local rules = defines and defines.weather
    if not cell or #frame.cells ~= 1 or cell.source_id ~= frame.target or not rules
        or not cell.wind or not cell.precipitation or not cell.cloud or not cell.temperature
        or type(cell.night) ~= "boolean" or not defines.military or not defines.military.BASE_NIGHT_PENALTY then
        return {}
    end
    for _, key in ipairs(weatherKeys) do
        if type(rules[key]) ~= "number" then return {} end
    end
    local function effect(value, key)
        return math.modf(value * raw(rules[key]) / 1000)
    end
    local function flying(prefix)
        local penalty = effect(cell.wind, prefix .. "WINDSPEEDMODIFIER")
            + effect(cell.cloud, prefix .. "CLOUDMODIFIER")
            + effect(cell.precipitation, prefix .. "RAINMODIFIER")
        if cell.temperature <= raw(rules[prefix .. "LOWTEMPERATURETHRESHOLD"]) then
            penalty = penalty + raw(rules[prefix .. "LOWTEMPERATUREIMPACT"])
        end
        if cell.temperature >= raw(rules[prefix .. "HIGHTEMPERATURETHRESHOLD"]) then
            penalty = penalty + raw(rules[prefix .. "HIGHTEMPERATUREIMPACT"])
        end
        return max(10, 1000 - penalty)
    end
    local naval = effect(cell.wind, "NAVALWINDSPEEDMODIFIER") + effect(cell.precipitation, "NAVALRAINMODIFIER")
    return {
        source_id = cell.source_id, night = cell.night,
        night_penalty = cell.night and raw(defines.military.BASE_NIGHT_PENALTY) or 0,
        air = flying("AIR"), bomb = flying("BOMB"), naval = max(10, 1000 - naval),
        spotting = 1000 - effect(cell.precipitation, "SPOTTINGRAINMODIFIER") - effect(cell.cloud, "SPOTTINGCLOUDMODIFIER"),
        reach = 1000 + effect(cell.precipitation, "FIRINGRANGEMODIFIER"),
        breakoff = floor(((cell.night and 21000 or 11000) + naval) / 1000),
        targeting_divisor = cell.night and 2 or 1
    }
end

local function nightFactor(weather, adjustment)
    if not weather.night then return 1000 end
    return max(10, min(1000, 1000 + weather.night_penalty + adjustment))
end

local function weatherAttack(efficiency, weather, factor, adjustment)
    return product(product(raw(efficiency), weather[factor]), nightFactor(weather, adjustment)) / 1000
end

local randomSource = require("dillen_random").source

local function shots(worth, draw)
    local count = floor(worth / 1000)
    if draw(100) < floor(worth % 1000 / 10) then count = count + 1 end
    return count
end

local objectives = {
    strategic_bombing = "industry", logistical_strike = "infra", runway_cratering = "air_base",
    installation_strike = "radar_station", port_strike = "naval_base"
}

local function levelOf(frame, key)
    local built = frame.levels[key]
    if not built then return end
    return frame.damage[key] or raw(built), raw(built)
end

local function hitProvince(frame, result, wing, rules, draw)
    local objective = objectives[frame.order]
    if not objective then return end
    local strategic = product(raw(wing.strategic), frame.command.strategic)
    local runs = max(1, floor(product(strategic, raw(wing.efficiency)) / 1000))
    local roads = levelOf(frame, "infra")
    local fraction = raw(rules.BOMB_STRATEGIC_RESOURCES_INFRA_FRACTION)
    local lying = product(product(raw(frame.infra_limit) - roads, fraction), raw(rules.BOMB_STRATEGIC_RESOURCES))
    for run = 1, runs do
        local die = draw(3) + 1
        if frame.order == "logistical_strike" and frame.pool then
            for _, goods in ipairs({"supplies", "fuel"}) do
                local held = raw(frame.pool[goods]) - result.stock[goods]
                local wanted = raw(frame.need[goods]) * 7
                local take = lying * die
                if wanted > 0 then take = product(take, min(1200, floor(held * 1000 / wanted))) end
                result.stock[goods] = result.stock[goods] + max(0, min(held, take))
            end
        end
        if frame.order == "strategic_bombing" and (frame.producing_raw or frame.producing) then
            for _, goods in ipairs({"crude_oil", "energy", "rare_materials", "metal"}) do
                local made = frame.producing_raw and frame.producing_raw[goods]
                if not made and frame.producing and frame.producing[goods] then made = raw(frame.producing[goods]) end
                if made and made > 0 then
                    result.production[goods] = min(made,
                        (result.production[goods] or 0) + raw(rules.BOMB_STRATEGIC_PRODUCTION) * die)
                end
            end
        end
        for _, name in ipairs({objective, "anti_air"}) do
            local current, most = levelOf(frame, name)
            if current and most > 0 and frame.factors[name] then
                local damage = product(raw(frame.factors[name]), raw(rules.BOMB_STRATEGIC_BUILDINGS) * die)
                local left = current - min(current, product(floor(current * 1000 / most), damage))
                if left ~= current then
                    frame.damage[name] = left
                    result.damage[name] = left
                    result.buildings[name] = (result.buildings[name] or 0) + current - left
                end
            end
        end
    end
end

local function remaining(result, part)
    local taken = result.losses[part.key]
    if not taken then return raw(part.strength) end
    local loss = part.kind == "ship" and taken.strength or floor(taken.strength / 100)
    return raw(part.strength) - loss
end

local function hit(result, part, strength, organisation)
    local entry = result.losses[part.key] or {strength = 0, organisation = 0, hits = 0}
    entry.hits = entry.hits + 1
    entry.strength = entry.strength + strength
    entry.organisation = entry.organisation + organisation
    result.losses[part.key] = entry
end

local function bombUnit(result, wing, victim, count, rules, draw, avoid, command)
    local attack
    if victim.kind == "regiment" then
        local softness = min(1000, raw(victim.softness))
        attack = product(raw(wing.soft), softness) + product(raw(wing.hard), 1000 - softness)
        attack = product(attack, command.tactical)
    elseif victim.kind == "ship" then
        attack = product(raw(wing.sea), command.naval)
    else
        attack = raw(wing.hard)
    end
    local worth = product(attack, raw(wing.efficiency))
    for shot = 1, shots(worth, draw) do
        if remaining(result, victim) < 0 then return end
        draw(100)
        if draw(100) >= avoid then
            local organisation = (draw(7) + 3) * 1000
            local strength = (draw(3) + 1) * 1000
            if draw(100) < 10 then strength = strength * 10 end
            if victim.kind == "ship" then
                if victim.hull > 0 then
                    strength = floor(strength * 1000 / raw(victim.hull))
                    organisation = floor(organisation * 1000 / raw(victim.hull))
                end
                if wing.cag and victim.fighting then
                    strength = product(strength, raw(rules.CAG_SHIP_ATTACK_STR_BONUS))
                    organisation = product(organisation, raw(rules.CAG_SHIP_ATTACK_ORG_BONUS))
                end
                local modifier = raw(rules.BOMB_SHIP_DAMAGE_MODIFIER)
                strength = product(product(strength, 300), modifier)
                organisation = product(product(organisation, 500), modifier)
            elseif victim.kind == "wing" then
                local modifier = raw(rules.BOMB_WING_DAMAGE_MODIFIER)
                strength = product(product(strength, 500), modifier)
                organisation = product(product(organisation, 700), modifier)
            else
                local modifier = raw(rules.BOMB_REGIMENT_DAMAGE_MODIFIER)
                strength = product(product(product(strength, 1000 + count * 10), 400), modifier)
                organisation = product(product(organisation, 800), modifier)
            end
            hit(result, victim, strength, organisation)
        end
    end
end

local function oppose(result, wings, worth, draw, avoid, orgSides, orgLeast, strSides, strLeast, critical)
    for shot = 1, shots(worth, draw) do
        local target = wings[draw(#wings) + 1]
        draw(100)
        if draw(100) >= avoid then
            local organisation = (draw(orgSides) + orgLeast) * 1000
            local strength = (draw(strSides) + strLeast) * 1000
            if draw(100) < 10 then strength = strength * critical end
            hit(result, target, strength, organisation)
        end
    end
end

local function copyFields(source)
    local copy = {}
    for name, value in pairs(source) do copy[name] = value end
    return copy
end

local function remember(parts, part)
    if not part.key or part.key == "" or parts[part.key] or not part.strength or not part.organisation then return false end
    parts[part.key] = part
    return true
end

local function settle(result, parts)
    for key, entry in pairs(result.losses) do
        local part = parts[key]
        local scale = part.kind == "ship" and 1 or 100
        for _, name in ipairs({"strength", "organisation"}) do
            entry[name] = max(0, min(raw(part[name]), floor(entry[name] / scale)))
        end
    end
end

local radioDistances = {
    theatre = "RADIO_THEATHRE_LEADER_DISTANCE", armygroup = "RADIO_ARMYGROUP_LEADER_DISTANCE",
    army = "RADIO_ARMY_LEADER_DISTANCE", corps = "RADIO_CORPS_LEADER_DISTANCE"
}

local function commandReach(parent, node, rules)
    if not node.locations[1] then return 0 end
    local range = radioDistances[parent.kind]
    if not range or not parent.locations[1] then return 1000 end
    local squared = separation(parent.locations[1], node.locations[1])
    if not squared then return 0 end
    if squared == 0 then return 1000 end
    local first
    for _, radio in ipairs(parent.radios) do
        if #parent.radios > 1 and (radio.line < 0 or radio.column < 0) then return 0 end
        if not first or radio.line < first.line or radio.line == first.line and radio.column < first.column then
            first = radio
        end
    end
    if not first or not rules[range] then return 0 end
    local radius = floor(product(raw(first.strength), raw(rules[range])) / 1000)
    if squared <= radius * radius then return 1000 end
    if squared > radius * radius * 4 then return 0 end
    local distance = floor(math.sqrt(squared))
    return 1000 - floor((distance - radius) * 1000 / distance)
end

local function command(frame)
    local rules = defines and defines.military
    if not rules or not rules.COMBAT_SUPPLY_LACK_IMPACT then return {} end
    local parent
    local effects = {
        night_attack = 0, out_of_supply_modifier = 0, disengage_timer = 0, naval_attack = 0,
        spotting_chance = 0, spread_out = 0, strategic_attack = 0, submarine_attack = 0, tactical_attack = 0
    }
    for _, node in ipairs(frame.chain) do
        if parent then
            local reach
            for key, amount in pairs(effects) do
                if amount ~= 0 then
                    reach = reach or commandReach(parent, node, rules)
                    effects[key] = math.modf(amount * reach / 2000)
                end
            end
        end
        for _, traits in ipairs(node.leaders) do
            for _, trait in ipairs(traits) do
                for key, amount in pairs(effects) do
                    if trait[key] then effects[key] = amount + raw(trait[key]) end
                end
            end
        end
        parent = node
    end
    local capitals, screens = 0, 0
    for _, ship in ipairs(frame.ships or {}) do
        if ship.capital then capitals = capitals + 1
        elseif not ship.sub and not ship.transport then screens = screens + 1 end
    end
    local penalty = screens < capitals and floor((1000 - floor(screens * 1000 / capitals)) / 3) or 0
    return {
        capital_defence = 1000 - penalty,
        night = effects.night_attack, supply_factor = 1000 + effects.out_of_supply_modifier,
        supply_impact = raw(rules.COMBAT_SUPPLY_LACK_IMPACT), spotting = 1000 + effects.spotting_chance,
        spread = max(100, 300 - effects.spread_out), leave = math.modf((1000 + effects.disengage_timer) * 5 / 1000),
        submarine = 1000 + effects.submarine_attack, tactical = 1000 + effects.tactical_attack,
        naval = 1000 + effects.naval_attack, strategic = 1000 + effects.strategic_attack
    }
end

local function watch(frame)
    local level = frame.level_9 and 9 or frame.level_8 and 8 or frame.level_7 and 7
        or frame.level_6 and 6 or (frame.level_2 or frame.known) and 2 or 0
    for _, report in ipairs(frame.reports or {}) do
        if report.expires_day > frame.day then level = max(level, min(9, report.level)) end
    end
    local afterAttack = 1000
    if frame.last_day >= 0 and frame.last_day <= frame.day and frame.day - frame.last_day <= 1 then
        local factor = defines and defines.military and defines.military.NAVAL_INTERCEPTION_AFTER_ATTACK_FACTOR
        if factor then afterAttack = raw(factor) end
    end
    return {
        full = level >= 9, presence = level >= 2 and 1250 or 1000,
        steps = 2 ^ max(0, min(8, level) - 5), after_attack = afterAttack
    }
end

local function sightFromAir(frame, group, draw)
    local observation = frame.observation and frame.observation[1]
    if not observation or not group.busy or not group.motion or not frame.weather.spotting then return nil end
    if observation.full or group.fighting > 0 or group.busy > 0 then return true end
    local divisor = group.motion == "moving" and 3 or 2
    for _, ship in ipairs(group.parts) do
        if not ship.visibility then return nil end
        local visibility = max(1000, raw(ship.visibility))
        for _, wing in ipairs(frame.wings) do
            if not wing.detection then return nil end
            local figure = product(raw(wing.detection), visibility)
            figure = product(figure, frame.command.spotting)
            figure = floor(product(figure, observation.after_attack) / divisor)
            if group.shadowed and group.shadowed > 0 then figure = figure * 2 end
            figure = product(figure, observation.presence) * observation.steps
            figure = product(figure, frame.weather.spotting)
            if draw(1000) < max(1, floor(figure / 1000)) then return true end
        end
    end
    return false
end

local function hitsShips(order)
    return order == "naval_strike" or order == "carrier_protection" or order == "port_strike"
end

local function hitsBase(order)
    return order == "runway_cratering" or order == "installation_strike" or order == "naval_strike"
end

local function targetKind(order, group)
    if group.kind == "division" then return order == "ground_attack" or order == "interdiction" end
    if group.kind == "navy" then return hitsShips(order) end
    return group.kind == "air" and group.based > 0 and hitsBase(order)
end

local function prepareFlight(flight)
    if not flight.command or not flight.command.spotting or not flight.weather or not flight.weather.bomb
        or not flight.wings or #flight.wings == 0 then return end
    local ready = copyFields(flight)
    ready.based = flight.based == 1
    ready.enemies = {}
    for _, tag in ipairs(flight.attackers or {}) do ready.enemies[tag] = true end
    for _, tag in ipairs(flight.defenders or {}) do ready.enemies[tag] = true end
    return ready
end

local function bombingSides(input, draw)
    local prior = input.prior or {}
    local leader, others, airborne = nil, {}, {}
    for _, entry in ipairs(input.sorties or {input}) do
        local flight = prepareFlight(entry)
        if not flight then return end
        if flight.key then
            if airborne[flight.key] then return end
            airborne[flight.key] = true
        end
        if flight.key == input.lead then leader = flight else others[#others + 1] = flight end
    end
    if not leader then return end
    local flights, defenders, chosen = {leader}, {}, {}
    local combat = prior.combat
    local function hostile(flight, group)
        if group.withdrawing or airborne[group.key] then return false end
        return not input.sorties or (group.owner ~= flight.owner and flight.enemies[group.owner]
            and (group.kind ~= "air" or (group.based > 0 and hitsBase(flight.order))))
    end
    local function addTarget(group)
        chosen[group] = true
        defenders[#defenders + 1] = group
    end
    if combat then
        for _, flight in ipairs(others) do
            if flight.joined then flights[#flights + 1] = flight end
        end
    elseif objectives[leader.order] then
        combat = "ground_bombing"
    else
        for _, group in ipairs(input.groups) do
            if #group.parts > 0 and targetKind(leader.order, group) and hostile(leader, group) then
                local visible = true
                if group.kind == "navy" and input.is_sea == 1 then
                    visible = sightFromAir(leader, group, draw)
                    if visible == nil then return end
                end
                if visible then
                    combat = group.kind == "navy" and "naval_bombing" or "land_bombing"
                    addTarget(group)
                    break
                end
            end
        end
        if not combat then return end
    end
    for _, group in ipairs(input.groups) do
        local present = prior.defenders and prior.defenders[group.key]
        local offered = group.kind == "division" and combat == "land_bombing"
            or group.kind == "navy" and (combat == "naval_bombing"
                or not prior.combat and hitsShips(leader.order) and input.ports == 1)
            or group.kind == "air" and group.based > 0 and hitsBase(leader.order)
        if not chosen[group] and #group.parts > 0 and (present or offered) then
            local accepted = true
            for _, flight in ipairs(flights) do
                if not hostile(flight, group) then accepted = false break end
            end
            if accepted then addTarget(group) end
        end
    end
    for _, flight in ipairs(others) do
        if not (prior.combat and flight.joined) and #defenders > 0 then
            local accepted, opposed = true, true
            for _, group in ipairs(defenders) do
                if flight.owner == group.owner or not flight.enemies[group.owner]
                    or group.kind == "navy" and input.is_sea ~= 1 and not hitsShips(flight.order)
                    or group.kind == "air" and (not flight.based or not hitsBase(group.order)) then
                    accepted = false
                    break
                end
            end
            for _, member in ipairs(flights) do
                if not member.enemies[flight.owner] or not flight.based or not hitsBase(member.order) then opposed = false break end
            end
            if accepted and not opposed then flights[#flights + 1] = flight end
        end
    end
    return combat, flights, defenders
end

local function bomberFactor(flights, input, result, rules, draw)
    local crowd = 0
    for _, flight in ipairs(flights) do
        for _, wing in ipairs(flight.wings) do
            if wing.cag and input.is_sea == 1 then
                if not rules.CAG_STACKING_PENALTY then return end
                crowd = crowd + raw(rules.CAG_STACKING_PENALTY)
            else
                crowd = crowd + 1000
            end
        end
    end
    if not rules.AIR_STACKING_PENALTY or not rules.AIR_STACKING_PENALTY_MAX then return end
    local penalty = math.modf(raw(rules.AIR_STACKING_PENALTY) * crowd / 1000)
    result.stacking = min(0, max(raw(rules.AIR_STACKING_PENALTY_MAX), penalty))
    result.surprise = false
    local factor = 1000 + result.stacking
    if result.combat == "naval_bombing" then
        local hour = input.prior and input.prior.hours or 0
        if not rules.AIR_COMBAT_NAV_SURPRISE_CHANCE or not rules.AIR_COMBAT_NAV_SURPRISE_ROUNDS
            or not rules.AIR_COMBAT_NAV_SURPRISE_BONUS then return end
        local surprised = hour == 0 and draw(100) < floor(rules.AIR_COMBAT_NAV_SURPRISE_CHANCE)
            or input.prior and input.prior.surprise
        if surprised and hour < floor(rules.AIR_COMBAT_NAV_SURPRISE_ROUNDS) and rules.AIR_COMBAT_NAV_SURPRISE_BONUS > 0 then
            result.surprise = true
            factor = product(factor, 1000 + raw(rules.AIR_COMBAT_NAV_SURPRISE_BONUS))
        end
    end
    return factor
end

local function bombingTargets(flight, defenders, result, draw)
    local candidates = {}
    local function add(group, part)
        if #candidates >= 1024 or remaining(result, part) < 0 then return end
        local victim = copyFields(part)
        victim.fighting = group.fighting > 0
        candidates[#candidates + 1] = victim
    end
    if flight.order == "ground_attack" then
        for _, group in ipairs(defenders) do
            if group.fighting > 0 then
                local focus = group.frontline == false and flight.reserve_focus or flight.focus
                if focus and draw(100) <= floor(focus * 100) then
                    for _, part in ipairs(group.parts) do add(group, part) end
                end
            end
        end
        if #candidates > 0 then return candidates end
    end
    for _, group in ipairs(defenders) do
        if targetKind(flight.order, group) then
            for _, part in ipairs(group.parts) do
                if part.kind ~= "ship" or draw(100) <= floor(flight.skill * 10 * (1 + flight.naval_target_chance)) then
                    add(group, part)
                end
            end
        end
    end
    return candidates
end

local function leaderImpact(kind, rank, skill, count)
    if rank == nil or not skill or skill <= 0 then return 0 end
    local prefix = kind == "navy" and "NAVAL_RANK_" or kind == "air" and "AIR_RANK_"
    if not prefix then return 0 end
    local grade = rank and rank >= 2 and rank <= 4 and rank or 1
    local capacity = assert(limit(prefix, grade), "missing command capacity")
    if count > floor(capacity) then return 0 end
    return skill * raw(assert(defines.military.COMBAT_LEADER_IMPACT, "missing combat leader impact"))
end

local function commandBonus(frame)
    return leaderImpact(frame.kind, frame.rank, frame.skill, frame.count) / 1000
end

local function bombHour(input)
    local rules = defines and defines.military
    if not rules or not input.seed or not input.groups or not input.levels or not input.levels.anti_air
        or not input.levels.naval_base or not input.provincial_aa then return {} end
    for _, group in ipairs(input.groups) do
        if not group.parts or not group.based or not group.fighting then return {} end
    end
    local draw = randomSource(input.seed)
    local combat, flights, defenders = bombingSides(input, draw)
    if not combat then return {} end
    local result = {combat = combat, losses = {}, damage = {}, buildings = {}, production = {},
        stock = {fuel = 0, supplies = 0}, attackers = {}, defenders = {}, targets = 0}
    local factor = bomberFactor(flights, input, result, rules, draw)
    if not factor then return {} end
    local frame = copyFields(input)
    frame.damage = copyFields(input.damage or {})
    local parts, wings, ships, land = {}, {}, {}, {}
    local threshold = input.destruction_threshold and raw(input.destruction_threshold)
    local avoid = min(99, floor(rules.CHANCE_TO_AVOID_HIT_AT_NO_DEF))
    local unitAir = 0
    for _, group in ipairs(input.groups) do
        if group.province_aa == nil or group.province_aa > 0 then
            for _, part in ipairs(group.parts) do
                if not part.air then return {} end
                unitAir = unitAir + raw(part.air)
                if group.kind == "navy" and input.ports == 1 then unitAir = unitAir + raw(part.air) end
            end
        end
    end
    for _, group in ipairs(defenders) do
        if group.key then
            result.defenders[group.key] = true
            result.primary = result.primary or group.key
        end
        local air = 0
        for _, part in ipairs(group.parts) do
            if not remember(parts, part) or not part.air then return {} end
            result.targets = result.targets + 1
            air = air + raw(part.air)
            if part.kind == "regiment" and not part.softness then return {} end
            if part.kind == "ship" then
                if not part.hull then return {} end
                if threshold and raw(part.strength) < threshold then
                    result.losses[part.key] = {strength = 0, organisation = 0, hits = 0}
                end
                if combat == "naval_bombing" then
                    if not group.command or not group.command.night or not part.night_defence then return {} end
                    local worth = raw(part.air)
                    local received = part.satisfaction and part.satisfaction[1]
                    if received then
                        local lack = product(1000 - raw(received), group.command.supply_impact)
                        worth = product(worth, max(10, 1000 - product(lack, group.command.supply_factor)))
                    end
                    local night = nightFactor(flights[1].weather, part.night_defence + group.command.night)
                    ships[#ships + 1] = product(worth, night)
                end
            end
        end
        if combat == "land_bombing" then land[#land + 1] = air end
    end
    for _, flight in ipairs(flights) do
        local order = flight.order
        if not objectives[order] and order ~= "ground_attack" and order ~= "interdiction" and not hitsShips(order) then return {} end
        if hitsShips(order) and (not flight.skill or not flight.naval_target_chance) then return {} end
        if flight.key then result.attackers[flight.key] = order end
        frame.order, frame.command, frame.pool = order, flight.command, flight.pool
        if objectives[order] then
            if not frame.levels.infra or not input.damage or not frame.buildings then return {} end
            if not frame.factors then
                frame.factors = {}
                for _, building in ipairs(frame.buildings) do
                    if not building.key or not building.factor then return {} end
                    frame.factors[building.key] = building.factor
                    if building.key == "infra" then frame.infra_limit = building.maximum end
                end
                for name, built in pairs(frame.levels) do
                    local current = frame.damage[name]
                    if built > 0 and (not current or current < 0 or current > raw(built)) then return {} end
                end
            end
            if not frame.infra_limit or not frame.factors[objectives[order]] or not frame.factors.anti_air then return {} end
        end
        if order == "logistical_strike" then
            if not frame.pool or not frame.need then return {} end
            for _, goods in ipairs({"supplies", "fuel"}) do
                if not frame.pool[goods] or not frame.need[goods] then return {} end
            end
        end
        local attack = product(factor, 1000 + leaderImpact("air", flight.rank, flight.skill, #flight.wings))
        local candidates = bombingTargets(flight, defenders, result, draw)
        for _, original in ipairs(flight.wings) do
            local wing = copyFields(original)
            wing.attacker = true
            if not remember(parts, wing) or not wing.efficiency or not wing.soft or not wing.hard
                or not wing.sea or not wing.strategic or not wing.night_adjustment then return {} end
            local adjusted = product(raw(wing.efficiency), attack) / 1000
            wing.efficiency = weatherAttack(adjusted, flight.weather, "bomb", wing.night_adjustment)
            if #wings < 1024 then wings[#wings + 1] = wing end
            if #candidates > 0 then
                bombUnit(result, wing, candidates[draw(#candidates) + 1], result.targets, rules, draw, avoid, flight.command)
            end
            hitProvince(frame, result, wing, rules, draw)
        end
    end
    local guns = product(levelOf(frame, "anti_air"), 1000 + raw(frame.provincial_aa))
    oppose(result, wings, product(guns, raw(rules.STATIC_AA_SCALE)) + product(unitAir, 1500),
        draw, avoid, 8, 3, 2, 1, 5)
    for _, worth in ipairs(ships) do oppose(result, wings, worth, draw, avoid, 7, 3, 3, 1, 10) end
    for _, air in ipairs(land) do oppose(result, wings, air, draw, avoid, 9, 4, 4, 2, 10) end
    settle(result, parts)
    local casualties = {attacker = 0, defender = 0, sunk = {}}
    for key, loss in pairs(result.losses) do
        local part = parts[key]
        if part.attacker then
            casualties.attacker = casualties.attacker + loss.strength
        elseif part.kind == "ship" then
            if threshold and raw(part.strength) - loss.strength < threshold then
                casualties.sunk[key] = true
                casualties.defender = casualties.defender + 1000
            end
        else
            casualties.defender = casualties.defender + loss.strength * (part.kind == "regiment" and 100 or 1)
        end
    end
    result.casualties = casualties
    return result
end


local function nearest(value)
    local whole = floor(value / 1000)
    local rest = value % 1000
    if rest > 500 or (rest == 500 and whole % 2 == 1) then whole = whole + 1 end
    return whole
end

local function routeStrength(number, scale)
    local scaled = floor(number * 1000000 / scale)
    return scaled > 0 and max(1000, scaled) or 0
end

local function selectRoute(frame, attack, detection, draw)
    local chosen, defence
    if frame.owners[1] and frame.owners[1].position then
        table.sort(frame.owners, function(first, second) return first.position < second.position end)
    end
    for _, owner in ipairs(frame.owners) do
        if not owner.tag or not owner.routes or not owner.efficiency then return end
        for _, route in ipairs(owner.routes) do
            if route.id and route.length and route.length > 0 and route.ships and route.ships > 0
                and route.escorts and route.escorts >= 0 and draw(50) < floor(detection) then
                local score = product(floor(route.escorts * 5000 / route.length), 1000 + raw(owner.efficiency))
                if not chosen or score <= attack then
                    chosen = copyFields(route)
                    chosen.tag = owner.tag
                    chosen.escort_technologies = owner.escort_technologies
                    defence = score
                end
            end
        end
    end
    return chosen, defence
end

local function escortModel(base, technologies)
    local model = copyFields(base)
    local fields = {air_attack = "air", sea_attack = "attack", max_strength = "full",
        default_organisation = "organisation", hull = "hull", distance = "distance",
        priority = "priority", sub_attack = "sub_attack", sub_detection = "sub_detection"}
    model.night_adjustment = 0
    for _, technology in ipairs(technologies or {}) do
        for _, effect in ipairs(technology.effects) do
            for name, field in pairs(fields) do
                if effect[name] then
                    model[field] = (raw(model[field]) + technology.level * raw(effect[name])) / 1000
                end
            end
            if effect.night and effect.night.attack then
                model.night_adjustment = model.night_adjustment + technology.level * raw(effect.night.attack)
            end
        end
    end
    return model
end

local function raidTarget(source, opponents, result, choice, draw)
    if source.reach < 2000 then return end
    local candidates, best, most = {}, nil, 0
    for _, opponent in ipairs(opponents) do
        if remaining(result, opponent) >= 0 and #candidates < 1024
            and (not opponent.sub or (source.sub_attack > 0 and source.sub_detection * 5 >= draw(100))) then
            candidates[#candidates + 1] = opponent
            local damage = floor(10 * (opponent.full - opponent.strength))
            local worth = floor(opponent.priority * (250 + damage))
            if worth > most then most, best = worth, opponent end
        end
    end
    local roll = draw(100)
    if #candidates == 0 then return end
    if roll > choice then return candidates[draw(#candidates) + 1] end
    return best
end

local function raidFire(source, target, returning, result, rules, draw, avoid)
    if not target then return end
    local attack = target.sub and source.sub_attack or source.attack
    local worth = product(raw(attack), raw(source.efficiency))
    for shot = 1, shots(worth, draw) do
        if remaining(result, target) < 0 then break end
        draw(100)
        draw(100)
        draw(100)
        if draw(100) >= avoid then
            local organisation = (draw(rules.NAVAL_COMBAT_ORG_DICE_SIZE) + 1) * 1000
            local strength = (draw(rules.NAVAL_COMBAT_STR_DICE_SIZE) + 1) * 1000
            if draw(100) < rules.NAVAL_COMBAT_CRITICAL_HIT_DAMAGE_CHANCE then
                strength = product(strength, raw(rules.NAVAL_COMBAT_CRITICAL_HIT_DAMAGE_MUL))
            end
            if target.hull > 0 then
                strength = floor(strength * 1000 / raw(target.hull))
                organisation = floor(organisation * 1000 / raw(target.hull))
            end
            strength = product(strength, raw(rules.NAVAL_COMBAT_STR_DAMAGE_MODIFIER))
            organisation = product(organisation, raw(rules.NAVAL_COMBAT_ORG_DAMAGE_MODIFIER))
            if returning then strength, organisation = floor(strength / 80), organisation * 2 end
            hit(result, target, strength, organisation)
        end
    end
end

local function raidRound(frame, raiders, stand, participants, rules, draw)
    local result = {losses = {}}
    local avoid = min(99, floor(rules.CHANCE_TO_AVOID_HIT_AT_NO_DEF))
    if frame.kind == "air" then
        for _, wing in ipairs(raiders) do
            local active = {}
            for _, ship in ipairs(stand) do
                if remaining(result, ship) >= 0 and #active < 1024 then active[#active + 1] = ship end
            end
            if #active > 0 then bombUnit(result, wing, active[draw(#active) + 1], #stand, rules, draw, avoid, frame.command) end
        end
        for _, ship in ipairs(stand) do
            oppose(result, raiders, product(raw(ship.air), nightFactor(frame.weather, ship.night_adjustment or 0)), draw, avoid, 7, 3, 3, 1, 10)
        end
    else
        local choice = frame.skill + floor(raw(frame.choice) / 10)
        for _, ship in ipairs(raiders) do
            raidFire(ship, raidTarget(ship, stand, result, choice, draw), false, result, rules, draw, avoid)
        end
        for _, ship in ipairs(stand) do
            raidFire(ship, raidTarget(ship, raiders, result, 0, draw), true, result, rules, draw, avoid)
        end
    end
    settle(result, participants)
    for key, entry in pairs(result.losses) do
        local part = participants[key]
        part.strength = (raw(part.strength) - entry.strength) / 1000
        part.organisation = (raw(part.organisation) - entry.organisation) / 1000
    end
    for _, side in ipairs({stand, raiders}) do
        for index = #side, 1, -1 do
            if side[index].strength <= 0 then table.remove(side, index) end
        end
    end
end

local function raid(frame)
    local rules = defines and defines.military
    if not rules or not frame.seed or not frame.owners or not frame.parts or #frame.parts == 0 then return {} end
    if frame.kind ~= "air" and frame.kind ~= "navy" then return {} end
    if frame.kind == "air" and (not frame.command or not frame.command.naval) then return {} end
    local weather = frame.weather
    if not weather or not weather.bomb or not weather.naval or not weather.reach then return {} end
    local raiders, stand, participants = {}, {}, {}
    local detection, attack = 0, 0
    for _, part in ipairs(frame.parts) do
        local raider = copyFields(part)
        if frame.kind == "air" then raider.attack = raider.sea end
        if not remember(participants, raider) or not raider.detection or not raider.attack or not raider.efficiency then return {} end
        if not raider.night_adjustment then return {} end
        raider.efficiency = weatherAttack(raider.efficiency, weather, frame.kind == "air" and "bomb" or "naval", raider.night_adjustment)
        if frame.kind == "navy" then
            if not raider.distance then return {} end
            raider.reach = product(raw(raider.distance) * 100, weather.reach)
        end
        local worth = floor(product(raw(raider.attack), raw(part.strength)) / 100)
        attack = attack + floor(product(worth, raw(part.organisation)) / 100)
        detection = max(detection, part.detection)
        raiders[#raiders + 1] = raider
    end
    local draw = randomSource(frame.seed)
    local route, defence = selectRoute(frame, attack, detection, draw)
    if not route then return {} end
    local result = {owner = route.tag, id = route.id, losses = {}, ships_lost = 0, escorts_lost = 0}
    result.beaten = defence > attack * (frame.kind == "air" and 5 or 1)
    if result.beaten then return result end
    local scale = max(1000, route.length * 200)
    local escorts = routeStrength(route.escorts, scale)
    local ships = nearest(escorts + routeStrength(route.ships, scale))
    result.fought = ships > 0
    result.combat = frame.kind == "navy" and "naval_combat" or "naval_bombing"
    local destroyer
    if escorts >= 1000 then
        if not frame.escort or not frame.escort.hull then return {} end
        destroyer = escortModel(frame.escort, route.escort_technologies)
        result.escort_hull_raw = raw(destroyer.hull)
    end
    for index = 1, ships do
        local escort = index <= floor(escorts / 1000)
        local model = escort and destroyer or frame.transport
        if not model or not model.full or model.full <= 0 or not model.organisation or not model.hull then return {} end
        local ship = copyFields(model)
        ship.escort, ship.strength, ship.kind, ship.key = escort, ship.full, "ship", index
        ship.fighting = true
        if frame.kind == "navy" then
            if not ship.distance then return {} end
            ship.efficiency = weatherAttack(1, weather, "naval", ship.night_adjustment or 0)
            ship.reach = product(raw(ship.distance) * 100, weather.reach)
        end
        stand[index], participants[index] = ship, ship
    end
    result.rounds = 5
    for round = 1, result.rounds do
        if #stand == 0 or #raiders == 0 then break end
        raidRound(frame, raiders, stand, participants, rules, draw)
    end
    local transportLoss, escortLoss, initial = 0, 0, 0
    for index = 1, ships do
        local ship = participants[index]
        initial = initial + raw(ship.full)
        local lost = raw(ship.full) - raw(ship.strength)
        if ship.escort then escortLoss = escortLoss + lost else transportLoss = transportLoss + lost end
    end
    result.convoy_strength_raw = initial
    result.convoy_loss_raw = transportLoss + escortLoss
    result.transport_loss_raw = transportLoss
    result.escort_loss_raw = escortLoss
    local transports, screens = floor(transportLoss / 50), floor(escortLoss / 50)
    if transports > 300 and transports < 1000 then transports = 1000 end
    if transports >= 1000 or screens >= 1000 then
        result.ships_lost = min(route.ships, nearest(transports))
        result.escorts_lost = min(route.escorts, nearest(screens))
        result.ships_lost_milli, result.escorts_lost_milli = transports, screens
    end
    for _, part in ipairs(frame.parts) do
        local after = participants[part.key]
        result.losses[part.key] = {strength = raw(part.strength) - raw(after.strength),
            organisation = raw(part.organisation) - raw(after.organisation)}
    end
    return result
end

local function dropRules()
    local rules = defines and defines.military
    if not rules or not rules.PARADROP_MIN_TIME or not rules.PARATROOP_DROP_ORG_MULT
        or not rules.PARATROOP_DROP_ORG_MULT_PLANE then return {} end
    local result = {delay = floor(rules.PARADROP_MIN_TIME), plane = raw(rules.PARATROOP_DROP_ORG_MULT_PLANE),
        passenger = raw(rules.PARATROOP_DROP_ORG_MULT)}
    if rules.PARASUPPLYPOOL_DAYS then result.days = floor(rules.PARASUPPLYPOOL_DAYS) end
    return result
end

local function dropReady(frame)
    local rules = defines and defines.military
    if not rules or not rules.PARATROOP_MISSION_ORG_REQ or not frame.parts or #frame.parts == 0 then return false end
    for _, part in ipairs(frame.parts) do
        if not part.most or part.most <= 0 or not part.organisation or (not frame.organisation_only and not part.allowed)
            or floor(raw(part.organisation) * 1000 / raw(part.most)) < raw(rules.PARATROOP_MISSION_ORG_REQ) then
            return false
        end
    end
    return true
end

local function canLand(frame)
    if not frame.parts then return false end
    local strength, organisation, count = 0, 0, 0
    for _, part in ipairs(frame.parts) do
        if not part.width or not part.strength or not part.organisation then return false end
        if part.width > 0 then
            strength = strength + raw(part.strength)
            organisation = organisation + raw(part.organisation)
            count = count + 1
        end
    end
    return count > 0 and strength >= count * 100 and organisation >= count * 1000
end

local function landingHour(frame)
    local rules = defines and defines.military
    if not rules or not frame.ships or not frame.progress or not rules.AMPHIBIOUS_INVADE_MOVEMENT_COST
        or not rules.AMPHIBIOUS_INVADE_SPEED_BASE then return {} end
    if frame.hostile and (not rules.AMPHIBIOUS_INVADE_ATTACK_LOW or not rules.AMPHIBIOUS_INVADE_ATTACK_HIGH
        or not rules.AMPHIBIOUS_INVADE_DEFEND_LOW or not rules.AMPHIBIOUS_INVADE_DEFEND_HIGH
        or not rules.AMPHIBIOUS_INVADE_LANDING_PENALTY_DECREASE or not rules.AMPHIBIOUS_LANDING_PENALTY) then return {} end
    local distance = raw(rules.AMPHIBIOUS_INVADE_MOVEMENT_COST)
    local speed, defence, count = 0, 0, 0
    for _, ship in ipairs(frame.ships) do
        if not ship.speed or not ship.defence then return {} end
        if ship.speed ~= 0 then
            speed = speed + raw(ship.speed)
            count = count + 1
        end
        defence = defence + raw(ship.defence)
    end
    speed = raw(rules.AMPHIBIOUS_INVADE_SPEED_BASE) + (count > 0 and floor(speed / count) or 0)
    if distance <= 0 or speed <= 0 then return {} end
    local progress = min(distance, frame.progress + speed)
    local result = {progress = progress, complete = progress >= distance, attack = 1000, defence = 1000, fleet_defence = defence}
    if frame.hostile then
        local share = floor(progress * 1000 / distance)
        local low = raw(rules.AMPHIBIOUS_INVADE_ATTACK_LOW)
        local high = raw(rules.AMPHIBIOUS_INVADE_ATTACK_HIGH)
        result.attack = low + product(high - low, share)
        low = raw(rules.AMPHIBIOUS_INVADE_DEFEND_LOW) + defence
        high = raw(rules.AMPHIBIOUS_INVADE_DEFEND_HIGH)
        result.defence = low + math.modf((high - low) * share / 1000)
        local cap = raw(rules.AMPHIBIOUS_INVADE_LANDING_PENALTY_DECREASE)
        local reduction = cap == 0 and 0 or floor(min(defence, cap) * 1000 / cap)
        result.penalty = math.modf(raw(rules.AMPHIBIOUS_LANDING_PENALTY) * (1010 - reduction) / 1000)
    end
    return result
end

local function landingModifiers(frame)
    local rules = defines and defines.military
    if not rules or not frame.parts or #frame.parts == 0 or not frame.level_raw
        or not frame.trait or not frame.fort_trait or not rules.BASE_FORT_PENALTY then return {} end
    local amphibious, fort = 0, 0
    for _, part in ipairs(frame.parts) do
        if not part.width or not part.strength or not part.organisation or not part.amphibious or not part.fort then return {} end
        if part.width > 0 or raw(part.strength) >= 100 and raw(part.organisation) >= 1000 then
            amphibious = amphibious + raw(part.amphibious)
            fort = fort + raw(part.fort)
        end
    end
    local penalty, attack, defence = 0, 1000, 1000
    if frame.kind == "paradrop" and rules.PARADROP_PENALTY then
        penalty = min(0, raw(rules.PARADROP_PENALTY) + frame.trait)
    elseif frame.kind == "invasion" and rules.AMPHIBIOUS_LANDING_PENALTY
        and rules.AMPHIBIOUS_INVADE_LANDING_PENALTY_DECREASE then
        if not frame.attack or not frame.defence or not frame.fleet_defence then return {} end
        attack, defence = frame.attack, frame.defence
        penalty = raw(rules.AMPHIBIOUS_LANDING_PENALTY) + math.modf(amphibious / #frame.parts) + frame.trait
        if penalty < 0 then
            local cap = raw(rules.AMPHIBIOUS_INVADE_LANDING_PENALTY_DECREASE)
            local share = cap == 0 and 0 or floor(min(frame.fleet_defence, cap) * 1000 / cap)
            penalty = math.modf(penalty * (1010 - share) / 1000)
        end
        penalty = max(-990, min(0, penalty))
    else
        return {}
    end
    local level = floor(frame.level_raw / 1000)
    local fortPenalty = 0
    if level > 0 then
        fortPenalty = min(0, level * raw(rules.BASE_FORT_PENALTY) + frame.fort_trait + math.modf(fort / #frame.parts))
    end
    return {attack = attack, defence = defence, penalty = penalty, fort = fortPenalty,
        efficiency = floor(max(10, 1000 + penalty) * max(10, 1000 + fortPenalty) / 1000)}
end

local function duty(frame)
    local rules = defines and defines.military
    if not rules or not rules.CAG_DUTY_MINIMUM_ORG_LIMIT or not frame.wings or #frame.wings == 0 then return false end
    local total = 0
    for _, wing in ipairs(frame.wings) do
        if not wing.organisation then return false end
        total = total + raw(wing.organisation)
    end
    return floor(total / #frame.wings) >= raw(rules.CAG_DUTY_MINIMUM_ORG_LIMIT)
end

local function targetIds(frame)
    if type(frame.ids) ~= "table" then return false end
    local byList = (frame.shape == "point" or frame.shape == "region") and frame.kind
        and frame.kind ~= "air_superiority" and frame.kind ~= "air_intercept"
    local seen, count = {}, 0
    for index, source in pairs(frame.ids) do
        if type(index) ~= "number" or index < 1 or index > #frame.ids or index ~= floor(index) then return false end
        if type(source) ~= "number" or source <= 0 or source ~= floor(source) or seen[source] then return false end
        if frame.home then
            local squared = separation(frame.home, source)
            if not squared or not byList and (not frame.reach or floor(math.sqrt(squared)) > frame.reach) then return false end
        end
        seen[source] = true
        count = count + 1
    end
    return count == #frame.ids
end

local function pickCorridor(frame)
    local result = script.list()
    if not weatherMap.sites[frame.centre] or not frame.ids then return result end
    local source, visits = frame.centre, 0
    local included = {[source] = true}
    for _, target in ipairs(frame.ids) do
        if not weatherMap.sites[target] then return script.list() end
        if not included[target] then
            local path = {source}
            local seen = {[source] = true}
            while #path > 0 and path[#path] ~= target do
                local best, least
                for edge in weatherMap.sites[path[#path]]:gmatch("(%d+):%d+") do
                    local nextId = tonumber(edge)
                    if not seen[nextId] then
                        local squared = separation(nextId, target)
                        if squared and (not least or squared < least) then
                            best, least = nextId, squared
                        end
                    end
                end
                if best then
                    visits = visits + 1
                    if visits > 16384 then return script.list() end
                    path[#path + 1], seen[best] = best, true
                else
                    path[#path] = nil
                end
            end
            if #path == 0 then return script.list() end
            for _, id in ipairs(path) do
                if not included[id] then
                    result[#result + 1], included[id] = id, true
                end
            end
        end
        source = target
    end
    return result
end

local function areaOrder(frame)
    local walk, sites, seen = script.list(), {}, {}
    if not frame.sites or #frame.sites > 16384 then return walk end
    local slot = 0
    for _, site in ipairs(frame.sites) do
        if not site.id or sites[site.id] then return walk end
        local vertex = {links = site.links}
        sites[site.id] = vertex
        if site.listed > 0 then
            vertex.slot = slot
            slot = slot + 1
        end
    end
    local function visit(id)
        if seen[id] or not sites[id] then return end
        seen[id] = true
        local site = sites[id]
        if site.slot then walk[#walk + 1] = {slot = site.slot} end
        return site
    end
    if frame.requested and #frame.requested > 0 then
        for _, id in ipairs(frame.requested) do visit(id) end
    elseif frame.shape == "circle" or frame.shape == "cone" then
        local stack = {}
        local function enter(id)
            local site = visit(id)
            if site then stack[#stack + 1] = {edges = site.links, cursor = 1} end
        end
        enter(frame.centre)
        while #stack > 0 do
            local top = stack[#stack]
            local edge = top.edges[top.cursor]
            if not edge then
                stack[#stack] = nil
            else
                top.cursor = top.cursor + 1
                enter(edge)
            end
        end
    else
        for _, site in ipairs(frame.sites) do visit(site.id) end
    end
    for index, step in ipairs(walk) do step.after = walk[index % #walk + 1].slot end
    return walk
end

local function bombTarget(frame)
    local order, sites = frame.order, frame.sites
    if not sites or #sites == 0 then return -1 end
    local walk = frame.walk
    if not walk or #walk == 0 then
        walk = {}
        for index = 1, #sites do walk[index] = {slot = index - 1} end
    end
    local bound, counted = {}, {}
    for _, flight in ipairs(frame.bound or {}) do
        if not flight.key or not counted[flight.key] then
            bound[flight.id] = (bound[flight.id] or 0) + flight.wings
            if flight.key then counted[flight.key] = true end
        end
    end
    local best, most = -1, 0
    for _, step in ipairs(walk) do
        local site = sites[step.slot + 1]
        if not site then return -1 end
        local score
        if order == "interdiction" then
            if frame.retain and site.id == frame.current and (site.enemy > 0 or site.sea == 1) then return step.slot end
            if site.known > 0 and site.id ~= frame.current and (site.enemy > 0 or site.sea == 1) then
                best = step.slot
            end
        elseif order == "air_supply" then
            if site.eligible > 0 and (best < 0 or site.shortfall > 0) then best = step.slot end
        elseif order == "air_convoy_raid" then
            if site.id ~= frame.location then score = 1 + site.transports end
        elseif order == "port_strike" then
            if site.enemy > 0 then score = site.ships * 1000 + site.naval_base end
        elseif site.enemy > 0 or site.sea == 1 then
            if order == "strategic_bombing" then
                local incoming = bound[site.id] or 0
                if incoming == 0 or incoming + frame.wings <= 3 then
                    local yield = site.producing_raw
                    score = site.industry + yield.crude_oil + yield.energy + yield.rare_materials + yield.metal
                end
            elseif order == "logistical_strike" then
                if site.supplies ~= 0 or site.fuel ~= 0 or site.infra_max > 0 then
                    score = raw(site.supplies) + site.infra
                end
            elseif order == "runway_cratering" then
                if site.air_base_max > 0 then score = site.based * 1000 end
            elseif order == "installation_strike" then
                score = site.radar_station
            end
            if score and site.anti_air ~= 0 then score = math.modf(score * 1000 / site.anti_air) end
        end
        if score and (best < 0 or score > most) then best, most = step.slot, score end
    end
    return best
end

local function repair(frame)
    local speed = raw(defines.economy.BUILDING_REPAIR_SPEED)
    local mend = floor(speed * frame.rate / 1000)
    local buildings, goods = {}, {}
    local pending, infrastructure = false, false
    for _, key in ipairs(frame.repairable) do
        local current, level = frame.buildings[key], frame.levels[key]
        if current and level and current ~= level * 1000 then
            local limit = level * 1000
            local after = min(limit, current + mend)
            buildings[key] = after
            if after < limit then pending = true end
            if key == "infra" and after ~= current then infrastructure = true end
        end
    end
    for key, current in pairs(frame.goods) do
        local limit = raw(frame.maximum[key])
        local after = min(limit, current + frame.rate)
        if after < limit then
            goods[key] = after
            pending = true
        end
    end
    return { buildings = buildings, goods = goods, pending = pending, infrastructure = infrastructure }
end

return {
    airsea_pick_corridor = pickCorridor,
    airsea_area_order = areaOrder,
    airsea_bomb_target = bombTarget,
    airsea_flight_allowed = flightAllowed,
    airsea_area_contains = areaContains,
    airsea_arrival_allowed = arrivalAllowed,
    airsea_conditions = conditions,
    airsea_watch = watch,
    airsea_command = command,
    airsea_command_bonus = commandBonus,
    airsea_worth = worth,
    airsea_repair = repair,
    airsea_landing_modifiers = landingModifiers,
    airsea_target_ids = targetIds,
    airsea_duty = duty,
    airsea_landing_hour = landingHour,
    airsea_can_land = canLand,
    airsea_drop_rules = dropRules,
    airsea_drop_ready = dropReady,
    airsea_raid = raid,
    airsea_bomb_hour = bombHour,
    airsea_fit = fit,
    airsea_worn = worn,
    airsea_patrol_order = patrolOrder,
    airsea_contact = contact,
    airsea_exchange = exchange
}
