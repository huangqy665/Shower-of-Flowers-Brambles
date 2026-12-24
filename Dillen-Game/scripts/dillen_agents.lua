#!lua binary64
local floor = math.floor
local abs = math.abs

local function only(items)
    if items and #items == 1 then return items[1] end
end

local function raw(value)
    if type(value) == "number" and value >= 0 then return floor(value * 1000 + 0.5) end
end

local geography = require("dillen_map_distance")

local function squared_distance(origin, destination)
    if not origin or not destination or not origin.known or not destination.known
        or origin.width ~= geography.width or destination.width ~= geography.width then
        return nil
    end
    return geography.squared(origin.raster_id, destination.raster_id)
end

local function distance(origin, destination)
    local squared = squared_distance(origin, destination)
    if squared then return floor(math.sqrt(squared)) end
end

local function oob_order(key)
    local prefix, path = key:match("^(dillen%.force%.%x+%.%x+%.0)%.([%d%.]+)$")
    if not prefix then return nil end
    local indices = {}
    for index in path:gmatch("%d+") do indices[#indices + 1] = tonumber(index) end
    return { prefix = prefix, indices = indices }
end

local function listed_before(left, right)
    local first, second = left.order, right.order
    if not first or not second then
        if first or second then return first ~= nil end
        return left.ordinal < right.ordinal
    end
    if first.prefix ~= second.prefix then return first.prefix < second.prefix end
    for index = 1, math.min(#first.indices, #second.indices) do
        if first.indices[index] ~= second.indices[index] then
            return first.indices[index] < second.indices[index]
        end
    end
    return #first.indices > #second.indices
end

local function leading(parts)
    if #parts == 1 then return parts[1] end
    local first
    for _, part in ipairs(parts) do
        if not part.line or part.line <= 0 or not part.column or part.column <= 0 then return nil end
        if not first or part.line < first.line or (part.line == first.line and part.column < first.column) then
            first = part
        elseif part.line == first.line and part.column == first.column then
            return nil
        end
    end
    return first
end

local function radius(unit, rules)
    if #unit.parts == 0 then return 0 end
    local first = leading(unit.parts)
    local radio = first and raw(only(first.radios))
    local multiplier = raw(rules[unit.kind])
    if radio and multiplier then return floor(floor(radio * multiplier / 1000) / 1000) end
end

local function over(unit, commander)
    if not commander then return -1000 end
    if not commander.radius then return nil end
    local separation = distance(unit.bound, commander.bound)
    if separation then return (separation - commander.radius) * 1000 end
end

local function children(command, kind)
    return command.promised + (command.counts[kind] or 0)
end

local function nearest(unit, commands)
    local parent = unit.parent
    local beyond = over(unit, parent)
    if parent and parent.level == unit.level - 1 then
        if unit.blocked then return nil end
        if not beyond and not parent.blocked then return nil end
        if (parent.blocked or beyond <= 0) and children(parent, unit.kind) <= 4 then return nil end
    end
    local least, winner, uncertain = 1000000, nil, false
    for _, command in ipairs(commands) do
        local count = children(command, unit.kind) + 1
        local extra_slot = count == 5 and command ~= parent
        if count <= 4 or (count == 5 and (command == parent or not beyond or beyond > 0)) then
            local score = distance(unit.place, command.place)
            local extra = over(unit, command)
            if not score or not extra then return nil end
            if extra > 0 then score = score + extra / 1000 end
            if command == parent then score = score * 0.85 end
            if score < least then
                least, winner = score, command
                uncertain = extra_slot and (not beyond or unit.level == 4)
            end
        end
    end
    if not uncertain then return winner end
end

local service_map = require("dillen_weather_map")

local function agents_service_districts(frame)
    local result, held, placed, pending = {}, {}, {}, {}
    for _, site in ipairs(frame.controlled) do held[site] = true end
    for rank, head in ipairs(frame.heads) do
        result[head.key] = {}
        for _, province in ipairs(head.area) do
            if held[province] and placed[province] == nil then placed[province] = rank end
        end
    end
    for rank, head in ipairs(frame.heads) do
        if held[head.site] and not placed[head.site] then placed[head.site] = rank end
    end
    for _, site in ipairs(frame.controlled) do
        if placed[site] then pending[#pending + 1] = site end
    end
    local function fill(first)
        local cursor = first
        while cursor <= #pending do
            local sample = pending[cursor]
            cursor = cursor + 1
            for adjacent in service_map.sites[sample]:gmatch("(%d+):%d+") do
                local point = tonumber(adjacent)
                if held[point] and not placed[point] then
                    local best, most, counts = nil, 0, {}
                    for edge in service_map.sites[point]:gmatch("(%d+):%d+") do
                        local rank = placed[tonumber(edge)]
                        if rank then
                            local amount = (counts[rank] or 0) + 1
                            counts[rank] = amount
                            if amount > most or amount == most and rank < best then best, most = rank, amount end
                        end
                    end
                    if best then
                        placed[point] = best
                        pending[#pending + 1] = point
                    end
                end
            end
        end
    end
    fill(1)
    for _, site in ipairs(frame.controlled) do
        if not placed[site] then
            local best, least
            for rank, head in ipairs(frame.heads) do
                local distance = geography.squared(site, head.site)
                if distance and (not least or distance < least) then best, least = rank, distance end
            end
            if best then
                placed[site] = best
                pending[#pending + 1] = site
                fill(#pending)
            end
        end
    end
    for _, site in ipairs(frame.controlled) do
        local rank = placed[site]
        if rank then result[frame.heads[rank].key][tostring(site)] = true end
    end
    return result
end

local function agents_orphans(frame)
    local areas, owners, choices = {}, {}, {}
    for _, head in ipairs(frame.heads) do
        if owners[head.key] then return {} end
        owners[head.key] = true
        for _, province in ipairs(head.area) do
            if areas[province] == nil then areas[province] = head.key
            elseif areas[province] ~= head.key then areas[province] = false end
        end
    end
    for _, unit in ipairs(frame.units) do
        if unit.site > 0 then
            local parent = areas[unit.site]
            if parent == nil then
                local best = 10000000
                for _, head in ipairs(frame.heads) do
                    local squared = geography.squared(unit.site, head.site)
                    if squared and squared < best * best then
                        parent, best = head.key, floor(math.sqrt(squared))
                    end
                end
            end
            if parent then choices[unit.key] = parent end
        end
    end
    return choices
end

local levels = { theatre = 0, armygroup = 1, army = 2, corps = 3, division = 4 }

local function agents_organise(frame)
    local orders, by_key, groups = {}, {}, {}
    if not frame.units or not frame.rules then return orders end
    for ordinal, unit in ipairs(frame.units) do
        if type(unit.key) ~= "string" or unit.key == "" or by_key[unit.key] or not levels[unit.kind]
            or not unit.parents or #unit.parents > 1 or not unit.parts or not unit.route then return {} end
        by_key[unit.key] = unit
        unit.order, unit.ordinal = oob_order(unit.key), ordinal
        unit.level = levels[unit.kind]
        unit.counts, unit.promised = {}, 0
        unit.place = only(unit.places)
        unit.bound = unit.route[#unit.route] or unit.place
        unit.blocked = #unit.route > 0 or unit.busy ~= 0
        if unit.level < 4 then unit.radius = radius(unit, frame.rules) end
        if unit.level == 0 and unit.active then
            groups[unit] = { {}, {}, {}, {}, garrisons = {} }
        end
    end
    table.sort(frame.units, listed_before)
    for _, unit in ipairs(frame.units) do
        local parent = by_key[only(unit.parents)]
        if parent and parent.level >= unit.level then return {} end
        unit.parent = parent
        if parent then parent.counts[unit.kind] = (parent.counts[unit.kind] or 0) + 1 end
    end
    for _, unit in ipairs(frame.units) do
        if unit.parent and unit.reserved == 0 then
            local head = unit.parent
            while head.parent do head = head.parent end
            local group = groups[head]
            if group then
                local bucket = group[unit.level]
                if unit.level == 4 and #unit.parts > 0 then
                    local first = leading(unit.parts)
                    local kind = first and only(first.kinds)
                    if not kind then
                        group.incomplete = true
                    elseif kind == "garrison_brigade" then
                        bucket = group.garrisons
                    end
                end
                bucket[#bucket + 1] = unit
            end
        end
    end
    local function assign(unit, winner)
        if not winner or winner == unit.parent then return end
        unit.parent.promised = unit.parent.promised - 1
        winner.promised = winner.promised + 1
        orders[unit.key] = winner.key
    end
    for _, head in ipairs(frame.units) do
        local group = groups[head]
        if group then
            for _, unit in ipairs(group.garrisons) do assign(unit, head) end
            for level = 4, 2, -1 do
                if level ~= 4 or not group.incomplete then
                    for _, unit in ipairs(group[level]) do
                        assign(unit, nearest(unit, group[level - 1]))
                    end
                end
            end
        end
    end
    return orders
end

local function share(actual, ceiling)
    local value, maximum = raw(actual), raw(ceiling)
    if not value or not maximum then return nil end
    if maximum == 0 then return 1000 end
    return floor(value * 1000 / maximum)
end

local function trunc(value)
    if value < 0 then return math.ceil(value) end
    return floor(value)
end

local function product(left, right, divisor)
    local result = left * right
    if abs(result) >= 9007199254740992 then error("integer precision") end
    return trunc(result / divisor)
end

local function scaled(value, trait)
    return product(value, 1000 + trait, 1000)
end

local function military(key)
    local value = defines.military[key]
    return floor(value * 1000 + 0.5)
end

local function flag(value)
    if value == 0 then return false end
    if value == 1 then return true end
    error("missing flag")
end

local function common_half(model)
    local total = model.combined_arms + model.difficulty
    total = total + scaled(trunc(model.average_experience / 100), model.experience_trait)
    if model.ranked_skill > 0 then
        total = total + model.ranked_skill * military("COMBAT_LEADER_IMPACT") + model.leader_trait
    end
    if model.dissent ~= 0 then
        local dissent = product(military("COMBAT_DISSENT_IMPACT"), trunc(model.dissent / 100), 1000)
        total = total - scaled(dissent, model.dissent_trait)
    end
    if model.supplies ~= 1000 then
        local lack = product(military("COMBAT_SUPPLY_LACK_IMPACT"), 1000 - model.supplies, 1000)
        total = total - scaled(lack, model.supply_trait)
    end
    return total
end

local function defence_half(model)
    local total = common_half(model) + model.fort_trait
    if model.dig_in > 0 then
        total = total + scaled(product(model.dig_in, military("DIG_IN_FACTOR"), 1000), model.dig_trait)
    end
    if flag(model.terrain) then total = total + model.terrain_effect + model.terrain_adjuster end
    if flag(model.encircled) then
        total = total - math.max(0, scaled(military("ENCIRCLED_PENALTY"), model.encirclement_trait))
    end
    return total
end

local function combat_model(model, attacking, penalty, directions)
    if model.not_a_number == 1 then return 0, true end
    local total = model.native_half or model.first_look
    if not total then total = attacking and common_half(model) or defence_half(model) end
    total = total - math.max(0, penalty - model.cooperation - model.theatre_skill * 10)
    if model.native_half then
        if not attacking and directions > 2 then
            total = total - math.max(0, (directions - 2) * military("ENVELOPMENT_PENALTY"))
        end
        return total, false
    end
    if attacking then
        total = total - model.weather
        if flag(model.river) then
            local penalty = military("RIVER_CROSSING_PENALTY") + model.edge_adjuster + model.edge_trait
            total = total + math.min(penalty, 0)
        elseif flag(model.crossing) then
            local penalty = military("AMPHIBIOUS_LANDING_PENALTY") + model.edge_adjuster + model.edge_trait
            total = total - math.min(penalty, 0)
        end
        if flag(model.terrain) then total = total + model.terrain_effect + model.terrain_adjuster end
        total = total + trunc(model.fort_level / 1000) * military("BASE_FORT_PENALTY")
    elseif directions > 2 and not flag(model.isolated) then
        local penalty = (directions - 2) * military("ENVELOPMENT_PENALTY")
        total = total - math.max(0, scaled(penalty, model.envelopment_trait))
    end
    return total, false
end

local attack_odds

local function engagement(unit, attacking, follow)
    if not follow then return 1000 end
    local share_left = 1000
    if attacking then
        for _, attacker_share in ipairs(unit.pinned) do
            local left = 1000 - attacker_share
            share_left = product(share_left, left, 1000)
            if left < 500 then share_left = product(share_left, left, 1000) end
        end
    elseif unit.elsewhere ~= nil then
        local odds = unit.elsewhere
        if type(odds) == "table" then odds = attack_odds(odds, false) end
        local factor = odds == 0 and 10 or math.min(odds, 4000)
        share_left = trunc(factor / 4)
    end
    return share_left
end

local function figures(unit, attacking)
    local totals = { strength = 0, organisation = 0, soft = 0, hard = 0, softness = 0, tough = 0 }
    local count = #unit.parts
    if count ~= unit.count then error("incomplete unit") end
    for _, part in ipairs(unit.parts) do
        local strength, organisation = raw(part.strength), raw(part.organisation)
        totals.strength = totals.strength + strength
        totals.organisation = totals.organisation + organisation
        totals.softness = totals.softness + raw(part.softness)
        if part.width > 0 or (strength >= 100 and organisation >= 1000) then
            totals.soft = totals.soft + raw(part.soft)
            totals.hard = totals.hard + raw(part.hard)
            totals.tough = totals.tough + (attacking and 2 * raw(part.toughness) or raw(part.defensiveness))
        end
    end
    if count > 0 then
        totals.strength = floor(totals.strength / count) * 10
        totals.organisation = floor(totals.organisation / count) * 10
        totals.softness = floor(totals.softness / count)
    end
    return totals
end

local function native_term(model, key, value)
    if not value then return end
    if model[key] and model[key] ~= value then error("inconsistent model") end
    model[key] = value
end

local function model_for(unit)
    local model = {}
    for _, term in ipairs(unit.terms) do model[term.key] = term.value end
    if not model.first_look and model.not_a_number ~= 1 then
        native_term(model, "supplies", raw(only(unit.supplies)))
        native_term(model, "dissent", raw(only(unit.dissent)))
        if unit.experience and #unit.experience == unit.count then
            local total = 0
            for _, value in ipairs(unit.experience) do total = total + raw(math.max(0, value)) end
            native_term(model, "average_experience", unit.count == 0 and 0 or floor(total / unit.count))
        end
    end
    return model
end

local function side(units, attacking, directions, follow)
    local crowd = -3 * directions
    for _, unit in ipairs(units) do crowd = crowd + unit.count end
    local each = 1000 + military("BASE_STACKING_PENALTY")
    local left = 1000
    for counted = 1, math.min(99, crowd - 1) do left = product(left, each, 1000) end
    local result = { soft = 0, hard = 0, softness = 0, tough = 0, unordered = false }
    for _, unit in ipairs(units) do
        local model = unit.projection and unit.projection.model or model_for(unit)
        local half, unordered = combat_model(model, attacking, 1000 - left, directions)
        local totals = unit.projection and unit.projection.totals or figures(unit, attacking)
        local weight = product(totals.strength, totals.organisation, 1000000)
        weight = product(weight, engagement(unit, attacking, follow) + half, 1000)
        result.unordered = result.unordered or unordered
        result.soft = result.soft + product(scaled(totals.soft, model.soft_bonus), weight, 1000000)
        result.hard = result.hard + product(scaled(totals.hard, model.hard_bonus), weight, 1000000)
        result.softness = result.softness + totals.softness
        if model.native_half then
            if model.efficiency then result.tough = result.tough + product(totals.tough, model.efficiency, 1000) end
        elseif flag(model.has_products) then
            local defence = product(totals.tough, model.combat_defence, 1000)
            result.tough = result.tough + product(defence, model.landing_defence, 1000)
        end
    end
    result.softness = trunc(result.softness / #units)
    result.tough = trunc(result.tough / #units)
    return result
end

local function damage(from, against)
    local amount = from.soft * against.softness + from.hard * (1000 - against.softness)
    return product(1000 - trunc(against.tough / 100), amount, 1000000)
end

attack_odds = function(frame, follow, defenders)
    if #frame.ours == 0 then return 0 end
    if #frame.theirs == 0 then return 100000 end
    local positions, directions = {}, 0
    for _, unit in ipairs(frame.ours) do
        if not positions[unit.location] then
            positions[unit.location] = true
            directions = directions + 1
        end
    end
    local ours = side(frame.ours, true, directions, follow)
    local theirs = defenders and defenders[directions]
    if not theirs then
        theirs = side(frame.theirs, false, directions, follow)
        if defenders then defenders[directions] = theirs end
    end
    local incoming = damage(theirs, ours)
    if incoming <= 0 or theirs.unordered then return 50000 end
    return product(damage(ours, theirs), 1000, incoming)
end

local function agents_odds(frame)
    local ready, odds = pcall(attack_odds, frame, true)
    if not ready then return { ready = false } end
    return { ready = true, odds = odds }
end

local function attack_threshold(stance)
    return stance == 2 and 3000 or stance == 4 and 1100 or 1500
end

local function agents_attack(frame)
    if not frame.ours or not frame.theirs or #frame.ours ~= 1 or frame.defenders ~= #frame.theirs
        or frame.defenders < 1 or not frame.stance then return false end
    local trial = agents_odds(frame)
    return trial.ready and trial.odds >= attack_threshold(frame.stance)
end

local function single(value)
    if value == 0 then return 0 end
    local mantissa, exponent = math.frexp(abs(value))
    local bits = mantissa * 16777216
    local rounded = floor(bits)
    if bits - rounded > 0.5 or (bits - rounded == 0.5 and rounded % 2 == 1) then rounded = rounded + 1 end
    return math.ldexp(value < 0 and -rounded or rounded, exponent - 24)
end

local function commitment_factor(powers)
    if not powers then return nil end
    local ratio = powers.theirs < 0 and 1000 or powers.theirs == 0 and -1 or product(powers.ours, 1000, powers.theirs)
    if ratio > 2000 then return 700 end
    if ratio > 1500 then return 600 end
    if ratio < 250 then return 200 end
    if ratio < 500 then return 300 end
    return ratio < 750 and 400 or 500
end

local special = {
    police_brigade = 5, garrison_brigade = 5, militia_brigade = 5,
    bergsjaeger_brigade = 6, marine_brigade = 7, paratrooper_brigade = 8
}

local function classify(unit)
    local power, readiness, strength, organisation = 0, 0, 0, 0
    local softness, speed, narrow, role = 0, 0, 0, 9
    local count = #unit.parts
    if count ~= unit.count then return false end
    unit.ordered = true
    if count > 1 then
        table.sort(unit.parts, function(left, right)
            if left.line == right.line then return left.column < right.column end
            return left.line < right.line
        end)
        for index, part in ipairs(unit.parts) do
            local prior = unit.parts[index - 1]
            if part.line <= 0 or part.column <= 0 or prior and prior.line == part.line and prior.column == part.column then
                unit.ordered = false
            end
        end
    end
    for _, part in ipairs(unit.parts) do
        local state, stats, kind = only(part.fitness), only(part.stats), only(part.kinds)
        if not state or not stats or not kind then return false end
        local actual = share(state.strength, state.maximum)
        local current = share(state.organisation, state.ceiling)
        if not actual or not current then return false end
        power, readiness = power + actual, readiness + current
        strength = single(strength + single(actual / 1000))
        organisation = single(organisation + single(current / 1000))
        if kind == "hq_brigade" then role = 0 end
        role = math.min(role, special[kind] or 9)
        softness = softness + raw(stats.softness)
        speed = speed + raw(stats.speed)
        if raw(stats.width) < 1000 then narrow = narrow + 1 end
    end
    if count > 0 then
        power, readiness = floor(power / count), floor(readiness / count)
        strength, organisation = single(strength / count), single(organisation / count)
        if role ~= 0 and floor(softness / count) < 500 then role = 3 end
        if role == 9 then role = floor(speed / count) >= 6000 and 4 or narrow * 2 >= count and 1 or 2 end
    end
    unit.power, unit.readiness, unit.role = power, readiness, role
    unit.strength, unit.organisation = strength, organisation
    return true
end

local function largest_area(sites, regions)
    local largest, tied
    for _, site in ipairs(regions) do
        if not site.area then
            local queue, index = { site }, 1
            site.area = site.id
            while index <= #queue do
                local province = queue[index]
                index = index + 1
                for _, other in ipairs(province.edges) do
                    local beside = sites[other]
                    if beside and not beside.area then
                        beside.area = site.id
                        queue[#queue + 1] = beside
                    end
                end
            end
            if not largest or #queue > largest.size then
                largest, tied = { id = site.id, size = #queue }, false
            elseif #queue == largest.size then
                tied = true
            end
        end
    end
    if largest and not tied then return largest.id end
end

local function front_line(frame, result)
    local sites, assigned, targets = {}, {}, {}
    local covered, exposed, uncertain = 0, 0, false
    for _, province in ipairs(frame.assigned) do
        if assigned[province] then return nil end
        assigned[province] = true
    end
    local explicit = #frame.assigned > 0
    for _, site in ipairs(frame.regions) do
        if sites[site.id] or site.id <= 0 then return nil end
        sites[site.id] = site
        local held = explicit and assigned[site.id] or not explicit and site.infrastructure >= 0.2
        local large, unknown = false, false
        for _, other in ipairs(site.borders) do
            if other.war == 1 then
                site.frontier = true
                if held then
                    if not targets[other.id] and other.prepared and other.infrastructure >= 0.2 then
                        targets[other.id] = true
                        table.insert(result.hot_targets, other.id)
                    end
                    if other.same >= 5 then large = true elseif other.same > 0 then unknown = true end
                end
            elseif other.preparing == 1 then
                site.preparing = true
            end
        end
        if held and site.frontier then
            table.insert(result.hot_area, site.id)
            if large then
                exposed = exposed + 1
                if site.covered > 0 then covered = covered + 1 end
            elseif unknown then
                uncertain = true
            end
        end
    end
    for _, province in ipairs(frame.assigned) do
        if not sites[province] then return nil end
    end
    result.frontier_at_war = #result.hot_area > 0
    if explicit and not uncertain then
        result.coverage = #frame.units == 0 and 0 or exposed == 0 and 1000
            or floor(covered * 1000 / math.min(exposed, #frame.units))
    end
    return sites
end

local function surplus(divisions, area, stance)
    if divisions <= 10 then return -2 end
    local reserve = 0
    if divisions * 2 > area * 3 then
        local divisor = (stance == 4 or stance == 1) and 10 or stance == 3 and 7 or 5
        reserve = floor(divisions / divisor)
    end
    return math.min(reserve, divisions - area)
end

local function detach_score(unit, stance)
    local score = single(((1 - unit.organisation) + (1 - unit.strength)) * 5)
    if unit.delayed then score = single(score + 1) end
    if unit.role == 8 then score = single(score + single(0.9)) end
    if stance >= 3 then
        if unit.role == 3 then score = single(score - 2)
        elseif unit.role == 4 then score = single(score - 1.5) end
        if #unit.parts > 0 then
            local first = leading(unit.parts)
            if not first then return nil end
            local kind = only(first.kinds)
            if kind == "militia_brigade" then score = single(score + 2)
            elseif kind == "bergsjaeger_brigade" then score = single(score - 2) end
        end
    elseif unit.role == 4 then score = single(score + 2)
    elseif unit.role == 3 then score = single(score + 1) end
    return score
end

local function reserve(frame, sites, largest, previous)
    local committed, held, counted = {}, {}, {}
    local recallable, available = {}, {}
    local factor = commitment_factor(only(frame.powers))
    for ordinal, unit in ipairs(frame.units) do
        if unit.order == "support_attack" then unit.bound = {}
        elseif unit.order ~= "none" and #unit.bound == 0 then return nil end
        unit.order, unit.ordinal = oob_order(unit.key), ordinal
        unit.place = only(unit.places)
        unit.delayed = unit.ready_at > frame.hour
        if not unit.place or not classify(unit) or unit.reserved ~= 0 then return nil end
        if unit.role == 8 and frame.air_possible > 0 then return nil end
    end
    table.sort(frame.units, listed_before)
    for _, unit in ipairs(frame.units) do
        local site = sites[unit.place]
        local hold = false
        if site and site.area == largest then
            if previous[unit.key] or unit.role == 8 or unit.readiness < 300 or unit.power < 200 then
                hold = true
            elseif factor then
                hold = factor > unit.power
            elseif unit.power < 700 then
                return nil
            end
        end
        if hold then
            held[unit.key] = true
            counted[unit.place] = (counted[unit.place] or 0) + 1
            if not unit.ordered then return nil end
            if unit.strength >= single(0.75) and unit.organisation >= single(0.33) then
                local score = single(unit.strength + unit.organisation)
                unit.score = unit.role == 8 and single(score + 1) or score
                unit.rank = #recallable + 1
                table.insert(recallable, unit)
            end
        else
            committed[unit.key] = true
            table.insert(available, unit)
        end
    end
    local held_count = #frame.units - #available
    local area = #frame.assigned > 0 and #frame.assigned or frame.hot_count
    local limit = surplus(#available, area, frame.stance)
    local uncertain = #frame.assigned == 0 and #available > 10
    table.sort(recallable, function(left, right)
        if left.score == right.score then return left.rank < right.rank end
        return left.score > right.score
    end)
    for _, unit in ipairs(recallable) do
        if held_count <= limit + 2 then
            if uncertain then return nil end
            break
        end
        held[unit.key], committed[unit.key] = nil, true
        held_count = held_count - 1
        table.insert(available, unit)
    end
    if held_count < limit then
        local pool = {}
        for _, unit in ipairs(available) do
            local place = only(unit.bound) or unit.place
            local site = sites[place]
            if not site then return nil end
            if site and site.area == largest and not site.preparing
                and (not site.frontier or site.battle == 0 and site.multiple == 1) then
                if uncertain or not unit.ordered then return nil end
                unit.score = detach_score(unit, frame.stance)
                if not unit.score then return nil end
                unit.destination = site
                table.insert(pool, unit)
            end
        end
        while held_count < limit do
            local best, highest = nil, -100000
            for _, unit in ipairs(pool) do
                if committed[unit.key] then
                    local score = unit.score
                    if unit.destination.frontier then
                        score = single(score - (counted[unit.destination.id] or 0))
                    end
                    if score > highest then best, highest = unit, score end
                end
            end
            if not best then break end
            committed[best.key], held[best.key] = nil, true
            counted[best.place] = (counted[best.place] or 0) + 1
            held_count = held_count + 1
        end
    end
    return committed, held
end

local function agents_line(frame)
    if not frame.previous or not frame.assigned or not frame.regions or not frame.units
        or not frame.stance or not frame.hour then return { ready = false } end
    local previous = {}
    for _, key in ipairs(frame.previous) do previous[key] = true end
    local result = { hour = frame.hour, stance = frame.stance, ready = false, held = previous,
        committed = {}, hot_area = script.list(), hot_targets = script.list() }
    if frame.count ~= #frame.units or frame.region_count ~= #frame.regions
        or frame.area_count ~= #frame.assigned then return result end
    local sites = front_line(frame, result)
    if not sites or not result.frontier_at_war then return result end
    local largest = largest_area(sites, frame.regions)
    if not largest then return result end
    frame.hot_count = #result.hot_area
    local ok, committed, held = pcall(reserve, frame, sites, largest, previous)
    if ok and committed then
        result.ready, result.committed, result.held = true, committed, held
    end
    return result
end

local function cannot_damage(defender)
    local parts = defender.parts
    if not parts or #parts ~= defender.count then return false end
    if #parts == 0 then return true end
    local strength, organisation, no_attack = 0, 0, true
    for _, part in ipairs(parts) do
        local state = only(part.state)
        if not state then return false end
        local power, readiness = raw(state.strength), raw(state.organisation)
        if not power or not readiness then return false end
        strength = strength + power
        organisation = organisation + readiness
        local stats = only(part.stats)
        local width = stats and (stats.width or only(stats.widths))
        local spent = width and width <= 0 and (power < 100 or readiness < 1000)
        if not spent and (not stats or stats.soft ~= 0 or stats.hard ~= 0) then no_attack = false end
    end
    local mean_strength = floor(strength / #parts) * 10
    local mean_organisation = floor(organisation / #parts) * 10
    return no_attack or floor(mean_strength * mean_organisation / 1000000) == 0
end

local function agents_contact(frame)
    if not frame.defenders or #frame.defenders ~= frame.count then return "unresolved" end
    if frame.count == 0 then return "clear" end
    for _, defender in ipairs(frame.defenders) do
        if not cannot_damage(defender) then
            if frame.assessable == frame.count then return "contested" end
            return "unresolved"
        end
    end
    return "no_damage"
end

local function agents_front(frame)
    local guarded = frame.contact == "no_damage" or frame.contact == "contested"
    if not guarded and frame.contact ~= "clear" then return false end
    if guarded and (not frame.ready_at or not frame.hour or frame.ready_at > frame.hour) then return false end
    if not frame.parts or #frame.parts == 0 or not frame.stance or frame.stance < 0 or frame.stance > 4
        or not frame.approaches or frame.approaches < 1 or not frame.same_controller then return false end
    local isolated = frame.same_controller == 0
    if not isolated and frame.stance <= 1 then return false end
    if not isolated and frame.approaches == 1 then
        local onward = frame.stance >= 3 and 2 or 3
        if not frame.onward or frame.onward < onward then return false end
    end
    local strength, organisation = 0, 0
    for _, part in ipairs(frame.parts) do
        local state = only(part.fitness)
        local kind = only(part.kinds)
        if not state or not kind or kind == "paratrooper_brigade" then return false end
        local power = share(state.strength, state.maximum)
        local readiness = share(state.organisation, state.ceiling)
        if not power or not readiness then return false end
        strength = strength + power
        organisation = organisation + readiness
    end
    strength = floor(strength / #frame.parts)
    organisation = floor(organisation / #frame.parts)
    if frame.released ~= 1 and (strength < 700 or organisation < 300) then return false end
    if isolated or (not guarded and frame.stance >= 3) then return true end
    local strength_bar = frame.stance == 2 and 700 or frame.stance == 4 and 500 or 600
    if strength < strength_bar then return false end
    local minimum = frame.stance == 2 and 750 or frame.stance == 4 and 500 or 600
    return organisation >= minimum
end

local terrain_attack = {
    mountain = -400, forest = -200, woods = -100, marsh = -400, plains = 0,
    urban = -400, hills = -200, jungle = -300, desert = 0, arctic = 0
}

local garrison_points = {
    police_brigade = 100, garrison_brigade = 100, militia_brigade = 90, paratrooper_brigade = 75,
    marine_brigade = 75, infantry_brigade = 20, bergsjaeger_brigade = 10
}

local function signed(value)
    if value < 0 then return -raw(-value) end
    return raw(value)
end

local function agents_weather_keys(frame)
    return { page = tostring(floor((frame.target - 1) / 512)), cell = tostring(frame.target) }
end

local function weather_rule(key)
    return signed(defines.weather[key])
end

local function protection(resource)
    if not resource.evaluated or resource.missing then error("unknown resource access") end
    return product(raw(resource.share), signed(resource.effect), 1000)
end

local function land_weather(frame)
    local weather = only(frame.weather)
    if not weather or weather.id ~= frame.target or weather.terrain ~= frame.terrain then error("weather cell") end
    local rain = product(weather.precipitation, weather.wind + 5000, 1000)
    local effect = math.min(product(rain, weather_rule("LANDRAINIMPACTMODIFIER"), 1000), weather_rule("LANDRAINIMPACTCAP"))
    local low = weather_rule("LANDLOWTEMPERATURETHRESHOLD")
    if weather.temperature < low then
        local cold = product(trunc(-(low + weather.temperature) / 20), weather_rule("LANDLOWTEMPERATUREIMPACT"), 1000)
        effect = effect + product(cold, 1000 - protection(frame.winter), 1000)
    end
    if weather.temperature > weather_rule("LANDHIGHTEMPERATURETHRESHOLD") then
        local heat = weather_rule("LANDHIGHTEMPERATUREIMPACT")
        if require("dillen_weather_map").terrain[frame.terrain].humidity > 0 then
            heat = product(heat, 1000 - protection(frame.jungle), 1000)
        end
        effect = effect + heat
    end
    return effect
end

local function ratings(unit, attacking)
    local count = unit.count
    if count ~= #unit.parts then error("brigade projection") end
    local total, attack, movement, edge, score, fill, experience = 0, 0, 0, 0, 0, 0, 0
    for _, part in ipairs(unit.parts) do
        local figure = attacking and signed(part.terrain_attack) or signed(part.terrain_defence)
        if part.width > 0 or raw(part.strength) >= 100 and raw(part.organisation) >= 1000 then
            total = total + figure
            if attacking and unit.edge ~= "land" then
                edge = edge + signed(unit.edge == "river" and part.river or part.amphibious)
            end
        end
        if attacking then
            local kind, state = only(part.kinds), only(part.fitness)
            if not kind or not state then error("unit rating") end
            attack = attack + figure
            movement = movement + signed(part.terrain_movement)
            score = score + (garrison_points[kind] or 1)
            fill = fill + share(state.strength, state.maximum)
        end
        experience = experience + math.max(0, signed(part.experience) + part.residual_milli)
    end
    if count == 0 then return 0, 0, 0 end
    if attacking then
        local garrison = product(floor(score * 1000 / count) + (2 - count) * 20000, 2000 - floor(fill / count), 1000)
        unit.cost = unit.enemies * 10000 - 10 * (trunc(attack / count) + trunc(movement / count))
        if garrison > 95000 then unit.cost = unit.cost + 100000 end
    end
    return trunc(total / count), trunc(edge / count), floor(experience / count)
end

local function land_command_reach(frame)
    local function result(factor, limit, whole, missing)
        if not frame.details then return factor end
        return { factor = factor, radio_radius = limit, distance = whole, missing_input = missing }
    end
    local function unavailable(input)
        local report = rawget(_G, "dillen_diagnostic")
        if report then report("land_command_reach." .. input, "missing_input") end
        return result(0, nil, nil, input)
    end
    local parent, destination = frame.parent, frame.destination
    if parent then
        if parent.kind == "division" or #parent.places == 0 then return result(1000) end
        destination = only(parent.places)
    end
    local squared = squared_distance(frame.origin, destination)
    if not squared then
        if frame.details then return unavailable("locations") end
        error("command locations")
    end
    local limit = frame.radius
    if parent then
        if parent.unproven_order and parent.unproven_order > 0 then
            if squared == 0 then return result(1000) end
            return unavailable("radio_order")
        end
        limit = radius(parent, frame.radio)
        if not limit and squared ~= 0 then return unavailable("radio") end
    end
    if squared == 0 then return result(1000, limit, limit and 0) end
    if not limit then error("headquarters radio") end
    local whole = floor(math.sqrt(squared))
    if squared <= limit * limit then return result(1000, limit, whole) end
    if squared > 4 * limit * limit then return result(0, limit, whole) end
    if whole == 0 then return result(1001, limit, whole) end
    return result(1000 - trunc((whole - limit) * 1000 / whole), limit, whole)
end

local function command_reach(unit, parent, rules)
    if #unit.places == 0 then return 0 end
    if not rules[parent.kind] or #parent.places == 0 then return 1000 end
    return land_command_reach({ origin = only(unit.places), destination = only(parent.places),
        radius = radius(parent, rules) })
end

local minimum_rank = { theatre = 3, armygroup = 3, army = 2, corps = 1, division = 0 }

local function projected_command(frame, unit, attacking)
    local chain, parent, inherited = {}, nil, false
    local commander, theatre = 0, 0
    local doctrine = attacking and "offence_modifier" or "defence_modifier"
    for _, node in ipairs(unit.chain) do
        if #node.leaders > 1 then error("ambiguous commander") end
        local reach = inherited and command_reach(node, parent, frame.radio) or 0
        if reach == 0 then inherited = false end
        local leader, traits = only(node.leaders), {}
        commander = leader and leader.rank >= minimum_rank[node.kind] and leader.skill or 0
        if node.kind == "theatre" then theatre = leader and leader.skill or 0 end
        if leader then
            for _, key in ipairs(leader.traits) do
                local trait = frame.command_traits[key]
                if trait and (trait[doctrine] ~= 0 or trait.out_of_supply_modifier ~= 0
                    or unit.edge == "river" and trait.river_attack ~= 0) then
                    traits[#traits + 1] = trait
                    inherited = true
                end
            end
        end
        chain[#chain + 1] = { reach = reach, leaders = { traits } }
        parent = node
    end
    if not parent then error("empty command chain") end
    local effects = require("dillen_tactics").land_command_traits({ attacking = attacking, chain = chain })
    return commander, theatre, effects
end

local function projected_model(frame, unit, attacking, terrain, edge, experience)
    local owner = attacking and frame.attacker or frame.defender
    local commander, theatre, traits = projected_command(frame, unit, attacking)
    local model = {
        soft_bonus = signed(owner.soft_bonus), hard_bonus = signed(owner.hard_bonus),
        cooperation = signed(owner.cooperation), theatre_skill = theatre
    }
    if unit.previous then
        local retained = only(unit.defence)
        if not retained or retained.records ~= unit.records then error("stale combat product") end
        model.efficiency = retained.efficiency_milli
        if not model.efficiency or model.efficiency < 0 then error("invalid combat product") end
    elseif not unit.initialized or unit.records ~= 0 or unit.sequence ~= 0 then
        error("unknown combat products")
    end
    local supplies = only(unit.supplies)
    if not supplies and not unit.settled then supplies = frame.supply_satisfaction end
    local half = trunc(experience / 100) + terrain
    if commander > 0 then half = half + commander * military("COMBAT_LEADER_IMPACT") + traits.leader end
    half = half - product(military("COMBAT_DISSENT_IMPACT"), trunc(raw(owner.dissent) / 100), 1000)
    local lack = product(military("COMBAT_SUPPLY_LACK_IMPACT"), 1000 - raw(supplies), 1000)
    half = half - scaled(lack, traits.out_of_supply_modifier)
    if attacking then
        if not frame.land_weather then frame.land_weather = land_weather(frame) end
        half = half - frame.land_weather + terrain_attack[frame.terrain]
        if unit.edge == "river" then
            half = half + math.min(0, military("RIVER_CROSSING_PENALTY") + edge + traits.river_attack)
        elseif unit.edge == "sea" then
            half = half - math.min(0, military("AMPHIBIOUS_LANDING_PENALTY") + edge)
        elseif unit.edge ~= "land" then
            error("unknown connection")
        end
        local fort = unit.edge == "sea" and frame.coastal_fort or frame.land_fort
        half = half + floor(fort) * military("BASE_FORT_PENALTY")
    end
    model.native_half = half
    return model
end

local function prepare_estimate(frame, unit, attacking)
    local terrain, edge, experience = ratings(unit, attacking)
    local model
    if unit.snapshot == 1 then
        model = model_for(unit)
    else
        if unit.expeditions ~= 0 then error("unknown figures owner") end
        model = projected_model(frame, unit, attacking, terrain, edge, experience)
    end
    unit.projection = { model = model, totals = figures(unit, attacking) }
end

local function select_assault(frame)
    if frame.defenders ~= #frame.theirs or frame.defenders == 0 then error("incomplete defenders") end
    if frame.origin_count ~= #frame.origins then error("incomplete approaches") end
    local candidates, seen = {}, {}
    for _, launch in ipairs(frame.origins) do
        if launch.count ~= #launch.units then error("incomplete candidates") end
        for _, unit in ipairs(launch.units) do
            if seen[unit.key] then error("duplicate formation") end
            if unit.count ~= #unit.parts then error("incomplete candidate") end
            seen[unit.key] = true
            if agents_front({ contact = "contested", hour = frame.hour, ready_at = unit.ready_at,
                stance = frame.stance, approaches = frame.approaches, same_controller = frame.same_controller,
                onward = launch.onward, released = unit.released, parts = unit.parts }) then
                unit.location = launch.id
                unit.enemies = launch.enemies
                unit.edge = #launch.connections == 0 and "land" or only(only(launch.connections))
                unit.ordinal = #candidates + 1
                prepare_estimate(frame, unit, true)
                candidates[#candidates + 1] = unit
            end
        end
    end
    if #candidates == 0 then return script.list() end
    for _, unit in ipairs(frame.theirs) do prepare_estimate(frame, unit, false) end
    table.sort(candidates, function(left, right)
        if left.cost == right.cost then return left.ordinal < right.ordinal end
        return left.cost < right.cost
    end)
    local trial, odds, defenders = { ours = {}, theirs = frame.theirs }, 0, {}
    local enough = frame.stance == 2 and 5000 or frame.stance == 4 and 3000 or 4000
    for _, unit in ipairs(candidates) do
        if odds < enough or unit.enemies <= 1 then
            trial.ours[#trial.ours + 1] = unit
            local after = attack_odds(trial, true, defenders)
            if after < odds then trial.ours[#trial.ours] = nil else odds = after end
        end
    end
    local orders = script.list()
    if odds >= attack_threshold(frame.stance) then
        for _, unit in ipairs(trial.ours) do
            orders[#orders + 1] = { key = unit.key, origin = unit.location }
        end
    end
    return orders
end

local function agents_assault(frame)
    local ok, orders = pcall(select_assault, frame)
    if ok then return orders end
    return script.list()
end

local function agents_loss(frame)
    local seen, ring = {}, {}
    local size, enemy = 0, 0
    local function visit(area)
        if not area.id or area.id <= 0 then return false end
        if seen[area.id] then return true end
        size = size + 1
        if size > 3 or not area.edges or not area.enemies or not area.neighbors then return false end
        seen[area.id], ring[area.id] = true, true
        for _, province in ipairs(area.edges) do ring[province] = true end
        for _, count in ipairs(area.enemies) do enemy = enemy + count end
        for _, neighbor in ipairs(area.neighbors) do
            if not visit(neighbor) then return false end
        end
        return true
    end
    if not visit(frame) or enemy == 0 then return {} end
    local ids = script.list()
    for province in pairs(ring) do ids[#ids + 1] = province end
    table.sort(ids)
    return { need = 2 * enemy, ring = ids }
end

local function loss_candidate(unit, target)
    if unit.free ~= 1 or not unit.site or #unit.parts == 0 or #unit.parts ~= unit.count then return nil end
    local distance_to_target = distance(unit.site, target)
    if not distance_to_target then return nil end
    local strength, slowest, headquarters = 0, nil, false
    for _, part in ipairs(unit.parts) do
        local state = only(part.fitness)
        local speed = raw(only(part.speeds))
        local kind = only(part.kinds)
        if not state or not speed or not kind then return nil end
        local ratio = share(state.strength, state.maximum)
        if not ratio then return nil end
        strength = strength + ratio
        if not slowest or speed < slowest then slowest = speed end
        if kind == "hq_brigade" then headquarters = true end
    end
    local speed = floor(slowest / 1000)
    if floor(strength / #unit.parts) < 330 or speed <= 0 then return nil end
    local score = distance_to_target / speed
    if headquarters then score = score * 10 end
    return score
end

local function loss_score(unit, listed)
    local site = unit.site
    if site.foreign == 0 then return unit.score end
    if site.enemy_border == 0 then return nil end
    local idle, remaining = 0, 0
    for _, key in ipairs(site.idle) do
        if key ~= unit.key then
            idle = idle + 1
            if not listed[key] then remaining = remaining + 1 end
        end
    end
    if remaining < 1 or idle - site.enemies < 1 then return nil end
    return unit.score * math.max(10 - remaining, 1)
end

local function agents_response(frame)
    local area = frame.area
    if not area or not area.need or not area.ring or not frame.target or not frame.units or not frame.sites then return {} end
    local ring, seen, listed, candidates, orders = {}, {}, {}, {}, {}
    local need = area.need
    for _, province in ipairs(area.ring) do ring[province] = true end
    local sites = {}
    for _, site in ipairs(frame.sites) do sites[site.id] = site end
    for ordinal, unit in ipairs(frame.units) do
        if not unit.key or unit.key == "" or seen[unit.key] or not unit.route or not unit.count then return {} end
        seen[unit.key] = true
        local place = only(unit.places)
        unit.site = sites[place]
        local bound = unit.route[#unit.route] or only(unit.support) or place
        if ring[bound] then
            need = need - unit.count
            if need <= 0 then return {} end
            listed[unit.key] = true
        else
            unit.score = loss_candidate(unit, frame.target)
            if unit.score then
                unit.order, unit.ordinal = oob_order(unit.key), ordinal
                candidates[#candidates + 1] = unit
            end
        end
    end
    while need > 0 do
        local best, least = nil, 10000000
        for _, unit in ipairs(candidates) do
            if not listed[unit.key] then
                local score = loss_score(unit, listed)
                if score and (score < least or (best and score == least and listed_before(unit, best))) then
                    best, least = unit, score
                end
            end
        end
        if not best then break end
        listed[best.key], orders[best.key] = true, true
        need = need - best.count
    end
    return orders
end

local function agents_march(frame)
    local route = frame.route
    if not route or #route < 2 or not frame.parts or #frame.parts == 0 then return "none" end
    if not frame.redeploying and frame.adjacent == 0 then
        local slowest
        for _, part in ipairs(frame.parts) do
            local speed = raw(only(part.speeds))
            if not speed then return "none" end
            if not slowest or speed < slowest then slowest = speed end
        end
        local length = distance(frame.origin, route[#route])
        if not length or not frame.wars then return "none" end
        if length * 1000 >= floor(slowest / 4) * (frame.wars > 0 and 200 or 600) then
            return "strategic_redeployment"
        end
    end
    for index = 1, #route - 1 do
        local leg = route[index]
        if leg.enemy and leg.enemy > 0 and leg.infrastructure and leg.infrastructure > 0.1
            and leg.same_controller and leg.same_controller >= 3 then
            if frame.kind == "division" then return "move" end
            if levels[frame.kind] then return "halt" end
        end
    end
    return "none"
end

local front_targets = {
    SOV = " FIN ROM POL EST LAT LIT SWE HUN BUL TUR YUG SLO CZE AUS MAN JAP ",
    GER = " HOL BEL LUX POL DEN ",
    JAP = " CHC CHI CGX CSX KOR MAN MEN SIK CXB CYN "
}

local function front_candidate(tag, other)
    return front_targets[tag] and front_targets[tag]:find(" " .. other .. " ", 1, true) ~= nil
end

local function front_set(list, extra)
    local result = {}
    for _, tag in ipairs(list) do result[tag] = true end
    for _, tag in ipairs(extra or {}) do result[tag] = true end
    return result
end

local function frontier_tests(frame, peers, enemies)
    local country = peers[frame.actor]
    local bloc, master = only(country.factions), only(country.masters)
    local enemy_factions, preparing = {}, {}
    local friends = front_set(frame.fellows, frame.partners)
    local access = front_set(frame.access)
    local allies, partners = front_set(frame.allies), front_set(frame.master_allies)
    for tag in pairs(enemies) do
        local faction = peers[tag] and only(peers[tag].factions)
        if faction then enemy_factions[faction] = true end
    end
    for _, order in ipairs(frame.preparing) do
        local target = peers[order.tag]
        if target and target.owns > 0 and not target.exile then preparing[order.tag] = true end
    end
    local function worthy(tag)
        local passes = 0
        while tag ~= frame.actor and only(peers[tag].masters) do
            tag = only(peers[tag].masters)
            passes = passes + 1
            if passes > #frame.peers then return nil end
        end
        if tag == frame.actor then return false end
        if enemies[tag] then return true end
        local other = peers[tag]
        local faction = only(other.factions)
        if tag == master or master and only(other.masters) == master or bloc and faction == bloc
            or friends[tag] or allies[tag] then return false end
        if enemy_factions[faction] or preparing[tag] then return true end
        if access[tag] or partners[tag] then return false end
        if not bloc then
            if frame.actor == "FIN" then
                if tag == "NOR" or tag == "GER" then return false end
                if tag == "SOV" then return true end
            end
            if frame.actor == "JAP" and front_candidate(frame.actor, tag) then return true end
            if next(enemy_factions) then return false end
            local ideology = frame.groups[faction]
            if ideology and ideology:lower() ~= "democracy" or tag == "JAP" or tag == "ITA" then return true end
            local delta = floor((country.alignment.x - other.alignment.x) * 1000 + 0.5)
            local length = single(math.sqrt(single(2 * floor(delta * delta / 1000)) / 1000))
            return floor(single(single(length + 0.0005) * 1000)) >= 180000
        end
        if faction and faction ~= bloc then return true end
        if front_candidate(frame.actor, tag) then return true end
        if (frame.actor == "ENG" or frame.actor == "FRA") and tag == "ITA" then return true end
        if frame.actor == "FRA" and (tag == "BEL" or tag == "LUX") or frame.actor == "BEL" and tag == "LUX" then
            local germany = peers.GER
            return germany ~= nil and germany.owns > 0 and only(germany.factions) ~= bloc
                and not front_set(germany.attackers, germany.defenders)[tag]
        end
        return false
    end
    return worthy
end

local function objective_areas(frame, peers, enemies)
    local worthy = frontier_tests(frame, peers, enemies)
    local contacts, areas, seen = {}, {}, {}
    for _, neighbor in ipairs(frame.neighbors) do
        local consider = worthy(neighbor.tag)
        if consider == nil then return nil end
        local supplied = front_set(neighbor.supplied)
        for _, province in ipairs(neighbor.held) do
            contacts[province] = { enemy = enemies[neighbor.tag] }
        end
        if consider then
            for _, first in ipairs(neighbor.supplied) do
                if not seen[first] then
                    local waiting, area = {first}, {}
                    seen[first] = true
                    while #waiting > 0 do
                        local province = table.remove(waiting)
                        areas[province] = area
                        area[#area + 1] = province
                        for edge in service_map.sites[province]:gmatch("(%d+):%d+") do
                            local next_id = tonumber(edge)
                            if supplied[next_id] and not seen[next_id] then
                                seen[next_id] = true
                                waiting[#waiting + 1] = next_id
                            end
                        end
                    end
                end
            end
        end
    end
    for _, province in ipairs(frame.rebels) do contacts[province] = { enemy = true } end
    return areas, contacts
end

local function objectives_for(frame, head, areas, contacts, scores)
    local selected, ordered, hot = {}, {}, false
    for _, province in ipairs(frame.district) do
        if #frame.heads == 1 or head.district[tostring(province)] then
            for edge in service_map.sites[province]:gmatch("(%d+):%d+") do
                local beside = tonumber(edge)
                local contact, area = contacts[beside], areas[beside]
                if contact and contact.enemy then hot = true end
                if area and not selected[area] then
                    selected[area] = true
                    ordered[#ordered + 1] = area
                end
            end
        end
    end
    local objectives = script.list()
    if hot then
        for _, area in ipairs(ordered) do
            for _, province in ipairs(area) do
                local priority = (scores[province] or 0) + (frame.conquer[tostring(province)] or 0)
                if priority >= 1 then
                    objectives[#objectives + 1] = {province = tostring(province), priority = priority}
                end
            end
        end
    end
    if #head.previous ~= #objectives then return objectives end
    for index, previous in ipairs(head.previous) do
        local current = objectives[index]
        if tostring(previous.province) ~= current.province or previous.priority ~= current.priority then return objectives end
    end
end

local function agents_objectives(frame)
    local peers, scores, asked, result = {}, {}, {}, {}
    for _, peer in ipairs(frame.peers) do
        if peers[peer.tag] or #peer.factions > 1 or #peer.masters > 1 then return {} end
        peers[peer.tag] = peer
    end
    local actor = peers[frame.actor]
    local faction = only(actor.factions)
    local enemies = front_set(actor.attackers, actor.defenders)
    enemies.REB = true
    local areas, contacts = objective_areas(frame, peers, enemies)
    if not areas then return {} end
    for _, neighbor in ipairs(frame.neighbors) do
        for _, site in ipairs(neighbor.points) do scores[site.province] = 20 * floor(site.value) end
    end
    if actor.war > 0 and faction then
        for _, request in ipairs(frame.asked) do
            local partner = peers[request.tag]
            if partner and partner ~= actor and partner.war > 0 and only(partner.factions) == faction
                and not asked[request.province] then
                asked[request.province] = true
                scores[request.province] = (scores[request.province] or 0) + 100
            end
        end
    end
    for _, head in ipairs(frame.heads) do
        if #frame.heads == 1 or next(head.district) then
            result[head.key] = objectives_for(frame, head, areas, contacts, scores)
        end
    end
    return result
end

return {
    land_command_reach = land_command_reach,
    agents_loss = agents_loss,
    agents_response = agents_response,
    agents_service_districts = agents_service_districts,
    agents_orphans = agents_orphans,
    agents_organise = agents_organise,
    agents_line = agents_line,
    agents_objectives = agents_objectives,
    agents_weather_keys = agents_weather_keys,
    agents_assault = agents_assault,
    agents_odds = agents_odds,
    agents_attack = agents_attack,
    agents_contact = agents_contact,
    agents_front = agents_front,
    agents_march = agents_march
}
