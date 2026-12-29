#!lua binary64
local squared = require("dillen_map_distance").squared
local category = require("dillen_marine").category
local canLand = require("dillen_airsea").airsea_can_land
local floor = math.floor

local function milli(value)
    if value < 0 then return -floor(-value * 1000 + 0.5) end
    return floor(value * 1000 + 0.5)
end

local function cut(value, divisor)
    if value < 0 then return -floor(-value / divisor) end
    return floor(value / divisor)
end

local function keys(values)
    local result = {}
    for key in pairs(values) do result[#result + 1] = key end
    table.sort(result)
    return result
end

local function formationOrder(key)
    local prefix, suffix = key:match("^(dillen%.force%.%x+%.%x+%.0)%.([%d%.]+)$")
    if not prefix then return key end
    return prefix .. "." .. suffix:gsub("%d+", function(number) return string.format("%010d", tonumber(number)) end)
end

local function equipment(frame)
    local fields = {
        "max_strength", "default_organisation", "softness", "maximum_speed", "radio_strength",
        "transport_weight", "supply_consumption", "transport_capability", "sea_attack", "sea_defence",
        "hull", "carrier_size"
    }
    local types, branches, technologies = {}, {}, {}
    for _, source in ipairs(frame.types) do
        local stats = {
            branch = source.type, width = milli(source.combat_width or 0),
            limits = source.max_strength ~= nil and source.default_organisation ~= nil,
            capital = source.capital, transport = source.transport, sub = source.is_sub
        }
        for _, name in ipairs(fields) do stats[name] = milli(source[name] or 0) end
        types[source.source_key] = stats
        branches[string.lower(source.source_key)] = source.source_key
    end
    for _, technology in ipairs(keys(frame.technologies)) do
        local definition, effects = frame.technologies[technology], {}
        for _, branch in ipairs(keys(definition)) do
            local kind = branches[string.lower(branch)]
            if kind then
                local changes = {}
                for _, block in ipairs(definition[branch]) do
                    for _, name in ipairs(fields) do
                        if block[name] then changes[name] = (changes[name] or 0) + milli(block[name]) end
                    end
                end
                local deltas = script.list()
                for _, name in ipairs(fields) do
                    if changes[name] then deltas[#deltas + 1] = {name = name, amount = changes[name]} end
                end
                if #deltas > 0 then effects[kind] = deltas end
            end
        end
        technologies[technology] = effects
    end
    return {types = types, technologies = technologies}
end

local function equipped(catalog, models, part)
    local base = catalog.types[part.type]
    if not base then return end
    local model = models[part.type]
    if not model then
        model = {}
        models[part.type] = model
    end
    local installed = keys(part.levels)
    for _, name in ipairs(installed) do
        local level = part.levels[name]
        if not model[name] then model[name] = {} end
        if not model[name][level] then model[name][level] = {} end
        model = model[name][level]
    end
    if model[0] then return model[0] end
    local stats = {}
    for _, name in ipairs(keys(base)) do stats[name] = base[name] end
    for _, name in ipairs(installed) do
        local changes = catalog.technologies[name]
        if not changes then return end
        local deltas = changes[part.type]
        if deltas then
            local level = part.levels[name]
            for _, delta in ipairs(deltas) do
                stats[delta.name] = stats[delta.name] + level * delta.amount
            end
        end
    end
    model[0] = stats
    return stats
end

local function radius(catalog, models, unit, distance)
    if unit.count == 0 then return 0 end
    if #unit.radios ~= unit.count then return end
    local first, least
    for _, part in ipairs(unit.radios) do
        local order = formationOrder(part.position)
        if not least or order < least then first, least = part, order end
    end
    local stats = equipped(catalog, models, first)
    if stats and distance then return cut(cut(stats.radio_strength * milli(distance), 1000), 1000) end
end

local function reach(unit, parent)
    if unit.location == 0 then return 0 end
    if parent.location == 0 or parent.location == unit.location then return 1000 end
    local length = squared(unit.location, parent.location)
    local limit = parent.radius
    if not length or not limit then return end
    if length <= limit * limit then return 1000 end
    if length > limit * limit * 4 then return 0 end
    local distance = floor(math.sqrt(length))
    return 1000 - cut((distance - limit) * 1000, distance)
end

local function armyBonus(unit, byKey)
    local army, corps = unit
    if unit.kind ~= "army" then
        if unit.kind ~= "corps" and unit.kind ~= "division" then return 0 end
        army = byKey[unit.parents[1]]
        if unit.kind == "division" and army and army.kind == "corps" then
            corps, army = army, byKey[army.parents[1]]
        end
    end
    if not army or army.kind ~= "army" or army.skill == 0 then return 0 end
    if unit == army then return army.skill * 1000 end
    local lower = 1000
    if corps then lower = reach(unit, corps) end
    local upper = reach(corps or unit, army)
    if upper and lower then return cut(lower * upper, 1000) * army.skill end
end

local function agent(unit, byKey)
    local seen, head = {}
    while unit and not seen[unit.key] do
        if unit.active and unit.kind ~= "division" then head = unit.key end
        seen[unit.key] = true
        unit = byKey[unit.parents[1]]
    end
    if not unit then return head end
end

local function prepare(frame)
    local catalog = equipment(frame)
    local pages, owners, byKey, models = script.list(), {[frame.actor] = true}, {}, {}
    local ordered = {}
    for index, source in ipairs(frame.units) do
        local unit = {
            key = source.key, position = formationOrder(source.position), kind = source.kind,
            location = #source.locations == 1 and source.locations[1] or 0, lender = source.lender,
            parents = source.parents, active = source.active, skill = source.skill,
            entries = source.entries, count = source.count
        }
        ordered[index] = unit
        byKey[unit.key] = unit
        if unit.kind == "army" or unit.kind == "corps" then
            unit.radius = radius(catalog, models, source, frame.radio[unit.kind])
        end
    end
    table.sort(ordered, function(left, right)
        if left.position ~= right.position then return left.position < right.position end
        return left.key < right.key
    end)
    local page, elements, parts
    for _, unit in ipairs(ordered) do
        local cost = 48 + 12 * unit.count + unit.entries
        if not page or elements + cost > 16000 or parts + unit.count > 512 then
            page, elements, parts = script.list(), 0, 0
            pages[#pages + 1] = page
        end
        elements, parts = elements + cost, parts + unit.count
        local owner = unit.lender ~= "" and unit.lender or frame.actor
        owners[owner] = true
        local row = {key = unit.key, kind = unit.kind, location = unit.location, count = unit.count, owner = owner}
        if unit.kind ~= "navy" then
            row.agent = agent(unit, byKey)
            row.bonus = armyBonus(unit, byKey)
        end
        page[#page + 1] = row
    end
    local infantry = catalog.types.infantry_brigade
    return {catalog = catalog, pages = pages, owners = owners, infantry = infantry and cut(infantry.transport_weight, 1000) or 1}
end

local function factors(countries)
    local result = {}
    for _, country in ipairs(countries) do
        local values = {}
        for _, name in ipairs({"land_organisation", "naval_organisation", "reserves_penalty_size"}) do
            local total = 0
            for _, amount in ipairs(country.modifiers[name]) do total = total + milli(amount) end
            values[name] = total
        end
        local penalty = country.penalty[1]
        if penalty then values.reserves_penalty_size = milli(penalty) end
        result[country.tag] = {
            officers = country.officers[1] and milli(country.officers[1]),
            reserve = country.unmobilized > 0 and 1000 + values.reserves_penalty_size or 1000,
            land = 1000 + values.land_organisation, naval = 1000 + values.naval_organisation
        }
    end
    return result
end

local function share(actual, maximum)
    if maximum <= 0 then return 1000 end
    return cut(actual * 1000, maximum)
end

local function shares(part, stats, country, owner, bonus)
    if not stats.limits or not country or not owner or not owner.officers or not bonus then return end
    local maximum, ceiling = stats.max_strength, stats.default_organisation + bonus
    if part.reserve then
        maximum = cut(maximum * country.reserve, 1000)
        ceiling = cut(ceiling * owner.reserve, 1000)
    end
    ceiling = cut(cut(ceiling * owner.officers, 1000) * owner[stats.branch], 1000)
    return share(milli(part.strength), maximum), share(milli(part.organisation), ceiling)
end

local function movement(unit, data)
    local order, target = data.mission, data.target
    if unit.kind == "navy" then
        if data.enabled and data.mode ~= "none" then order, target = data.mode, data.outbound end
    elseif order ~= "support_attack" and data.land_order ~= "none" then
        order = data.land_order
    end
    if order == "naval_move" or order == "tactical_move" then order = "move" end
    if order == "naval_transport" then order = "transport" end
    if order == "none" then target = 0 end
    local path = data.route[#data.route]
    local destination = path or (order ~= "move" and target or 0)
    local result = {
        key = unit.key, kind = unit.kind, location = unit.location,
        destination = destination > 0 and destination or unit.location, moving = path ~= nil
    }
    if unit.kind == "navy" then
        result.order, result.target = order, target
    else
        result.orderDestination = destination
        result.movementDestination = order == "support_attack" and 0 or destination
    end
    return result
end

local function brigadeRole(name)
    if name == "hq_brigade" then return 0 end
    if name == "police_brigade" or name == "garrison_brigade" or name == "militia_brigade" then return 5 end
    if name == "bergsjaeger_brigade" then return 6 end
    if name == "marine_brigade" then return 7 end
    if name == "paratrooper_brigade" then return 8 end
    return 9
end

local function land(unit, data, catalog, models, country, owner)
    local count = unit.count
    if #data.parts ~= count or #data.carriers > 1 then return end
    local strength, organisation, weight, supply = 0, 0, 0, 0
    local softness, speed, narrow, role = 0, 0, 0, 9
    for _, part in ipairs(data.parts) do
        local stats = equipped(catalog, models, part)
        if not stats or stats.branch ~= "land" then return end
        local health, readiness = shares(part, stats, country, owner, unit.bonus)
        if not health then return end
        strength, organisation = strength + health, organisation + readiness
        weight, supply = weight + stats.transport_weight, supply + stats.supply_consumption
        softness, speed = softness + stats.softness, speed + stats.maximum_speed
        if stats.width < 1000 then narrow = narrow + 1 end
        role = math.min(role, brigadeRole(part.type))
    end
    if count > 0 then
        strength, organisation = cut(strength, count), cut(organisation, count)
        if role ~= 0 and cut(softness, count) < 500 then role = 3 end
        if role == 9 then role = cut(speed, count) >= 6000 and 4 or narrow * 2 >= count and 1 or 2 end
    end
    local result = movement(unit, data)
    result.agent, result.carrier, result.parts = unit.agent, data.carriers[1], count
    result.role, result.strength, result.organisation = role, strength, organisation
    result.weight, result.supply = cut(weight, 1000), supply
    result.canLand = canLand(data)
    return result
end

local function fleet(unit, data, catalog, models, country, owner, now)
    local result = movement(unit, data)
    if now and data.bound and data.bound.units == now and (data.bound.target or 0) > 0 then
        result.destination = data.bound.target
    end
    result.base = #data.bases == 1 and data.bases[1] or 0
    result.passengers, result.cargo = #data.cargo, script.list()
    if #data.cargo > 0 then
        local cargo = {}
        for index, passenger in ipairs(data.cargo) do cargo[index] = passenger end
        table.sort(cargo, function(left, right)
            if left.order ~= right.order then return left.order < right.order end
            return left.key < right.key
        end)
        for index, passenger in ipairs(cargo) do result.cargo[index] = passenger.key end
    end
    local counts = {capitals = 0, carriers = 0, transports = 0, subs = 0, screens = 0}
    local power, capacity, complete = 0, 0, #data.parts == unit.count
    local fit = complete and unit.count > 0
    for _, ship in ipairs(data.parts) do
        local stats = equipped(catalog, models, ship)
        if not stats or stats.branch ~= "naval" then
            complete = false
            break
        end
        local health, readiness = shares(ship, stats, country, owner, 0)
        if not health or health < 750 or readiness < 800 then fit = false end
        local value = cut((500 + stats.sea_attack + stats.sea_defence) * stats.hull, 1000)
        local armed = cut(cut(milli(ship.strength), 100) * value, 1000)
        power = power + cut(armed * cut(milli(ship.organisation), 100), 1000)
        capacity = capacity + stats.transport_capability
        local group = category({capital = stats.capital, transport = stats.transport, sub = stats.sub, carrier = stats.carrier_size})
        counts[group] = counts[group] + 1
    end
    result.fit = complete and fit
    if complete then
        result.power, result.capacity = power, cut(capacity, 1000)
        result.transports, result.subs = counts.transports, counts.subs
        result.carriers, result.capitals = counts.carriers, counts.capitals
    elseif data.capacity_ready then
        result.capacity = cut(milli(data.capacity), 1000)
    else
        return
    end
    return result
end

local function project(frame)
    local result, models, countries = script.list(), {}, factors(frame.countries)
    local country = countries[frame.actor]
    for index, unit in ipairs(frame.page) do
        local convert = unit.kind == "navy" and fleet or land
        local row = convert(unit, frame.data[index], frame.catalog, models, country, countries[unit.owner], frame.now)
        if row then
            row.owner = frame.actor
            result[#result + 1] = row
        end
    end
    return result
end

local function roster(frame)
    local result = {divisions = script.list(), fleets = script.list(), lift = 0, infantry = frame.infantry}
    for _, page in ipairs(frame.pages) do
        for _, unit in ipairs(page) do
            if unit.kind == "navy" then
                result.lift = result.lift + unit.capacity
                if unit.location > 0 then result.fleets[#result.fleets + 1] = unit end
            else
                result.divisions[#result.divisions + 1] = unit
            end
        end
    end
    return result
end

return {ai_invasion_prepare = prepare, ai_invasion_units = project, ai_invasion_roster = roster}
