#!lua binary64
local floor, ceil = math.floor, math.ceil

local function milli(value)
    local scaled = value * 1000
    return scaled < 0 and ceil(scaled - 0.5) or floor(scaled + 0.5)
end

local function multiply(left, right)
    local product = left * right / 1000
    return product < 0 and ceil(product) or floor(product)
end

local randomSource = require("dillen_random").source

local function combatStream(seed)
    local function step()
        seed = (seed * 214013 + 2531011) % 4294967296
        return floor(seed / 65536) % 32768
    end
    return function(sides)
        if sides <= 0 then return 0 end
        local first = step()
        return (first * step()) % sides
    end
end

local function prepareFront(front, tactic)
    for _, group in ipairs(front) do
        local full, present = 0, 0
        for _, brigade in ipairs(group.brigades) do
            brigade.capacity = milli(brigade.maximum)
            brigade.current = milli(brigade.strength)
            brigade.pending, brigade.disruption = 0, 0
            full = full + brigade.capacity
            present = present + brigade.current
        end
        local share = full > 0 and floor(present * 1000 / full) or 0
        group.factor = 1000 + milli(tactic) + 100 * math.max(1, floor(share / 100))
        group.defences, group.out = 0, #group.brigades == 0
        if full > 0 then
            group.evenly = floor(1000 / #group.brigades)
            for _, brigade in ipairs(group.brigades) do
                brigade.share = floor(brigade.capacity * 1000 / full)
            end
        end
    end
end

local function noteHit(target, strength, organisation)
    if not target.evenly then return end
    local disruption = multiply(organisation, target.evenly)
    target.out = true
    for _, brigade in ipairs(target.brigades) do
        brigade.pending = brigade.pending + multiply(brigade.share, strength)
        brigade.disruption = brigade.disruption + disruption
        if brigade.current >= floor(brigade.pending / 100) then target.out = false end
    end
end

local function settleFront(front, losses)
    for _, group in ipairs(front) do
        for _, brigade in ipairs(group.brigades) do
            local strength = math.min(brigade.current, floor(brigade.pending / 100))
            local organisation = math.min(milli(brigade.organisation), floor(brigade.disruption / 100))
            if strength > 0 or organisation > 0 then
                losses[brigade.id] = { strength = strength, organisation = organisation }
            end
        end
    end
end

local function landFire(group, target, attacking, stream, draw, result)
    local rules = defines.military
    local softness = milli(target.softness)
    local hard = multiply(1000 - softness, milli(group.hard_attack))
    local soft = multiply(softness, milli(group.soft_attack))
    local attack = multiply(group.attack, hard + soft)
    local shots = floor(attack / 1000)
    if stream(100) < floor(attack % 1000 / 10) then shots = shots + 1 end
    local defence = multiply(target.defence, milli(attacking and target.defensiveness or target.toughness))
    local armoured = milli(group.armour) > milli(target.piercing)
    local deflected = milli(group.piercing) < milli(target.armour)
    local strengthDice = floor(armoured and rules.LAND_COMBAT_STR_ARMOR_ON_SOFT_DICE_SIZE or rules.LAND_COMBAT_STR_DICE_SIZE)
    local orgDice = floor(armoured and rules.LAND_COMBAT_ORG_ARMOR_ON_SOFT_DICE_SIZE or rules.LAND_COMBAT_ORG_DICE_SIZE)
    for shot = 1, shots do
        if target.out then break end
        result.shots = result.shots + 1
        local slots = floor(defence / 1000)
        if draw(100) < floor(defence % 1000 / 10) then slots = slots + 1 end
        local avoid = rules.CHANCE_TO_AVOID_HIT_AT_NO_DEF
        if slots > target.defences then
            avoid = rules.BASE_CHANCE_TO_AVOID_HIT + (target.ground_defence_effiency or 0)
            target.defences = target.defences + 1
        end
        if draw(100) >= math.min(99, floor(avoid)) then
            result.hits = result.hits + 1
            local organisation = (stream(orgDice) + 1) * group.factor
            local strength = (stream(strengthDice) + 1) * group.factor
            if deflected then
                strength = multiply(milli(rules.LAND_COMBAT_STR_ARMOR_DEFLECTION_FACTOR), strength)
                organisation = multiply(milli(rules.LAND_COMBAT_ORG_ARMOR_DEFLECTION_FACTOR), organisation)
            end
            noteHit(target, multiply(milli(rules.LAND_COMBAT_STR_DAMAGE_MODIFIER), strength),
                multiply(milli(rules.LAND_COMBAT_ORG_DAMAGE_MODIFIER), organisation))
        end
    end
end

local function land_volley(frame)
    local draw = randomSource(frame.seed)
    local result = { shots = 0, hits = 0, losses = {} }
    local function fire(front, opponents, attacking)
        local stream = combatStream(draw())
        if #opponents == 0 then return end
        for _, group in ipairs(front) do
            landFire(group, opponents[stream(#opponents) + 1], attacking, stream, draw, result)
        end
    end
    prepareFront(frame.attackers, frame.attacker)
    prepareFront(frame.defenders, frame.defender)
    fire(frame.attackers, frame.defenders, true)
    fire(frame.defenders, frame.attackers, false)
    settleFront(frame.attackers, result.losses)
    settleFront(frame.defenders, result.losses)
    return result
end

local function shatterThreshold(ratio, skill, experience)
    local ceiling = ratio and math.min(500, 1000 - multiply(500, milli(ratio))) or 500
    return ceiling - skill * 10 - multiply(experience, 3)
end

local function land_casualties(frame)
    local count = #frame.parts
    local lost, left, full, peak = 0, 0, 0, 0
    local manpower, officers, experience = 0, 0, 0
    for _, part in ipairs(frame.parts) do
        local present = milli(part.strength)
        local damage = math.min(present, milli(part.pending))
        lost = lost + damage
        left = left + present - damage
        full = full + milli(part.maximum)
        peak = peak + math.max(present, milli(part.highest[1] or 0))
        officers = officers + milli(part.officers)
        manpower = manpower + milli(part.manpower)
        experience = experience + math.max(0, milli(part.experience))
        if part.pride then experience = experience + milli(defines.military.PRIDE_BONUS_EXP) end
    end
    local men = lost * 100
    local result = { officers = 0, manpower = 0, removal = 0, shatter = false }
    if men <= 0 or count == 0 then return result end
    local replacement = multiply(manpower, men)
    if full > 0 then replacement = floor(replacement * 1000 / full) end
    local trickleback = math.max(0, milli(frame.technology) + milli(frame.strategic) + milli(frame.triggered))
    result.manpower = floor(multiply(trickleback, replacement) / 100)
    local share = floor(multiply(men, officers) / (count * 100))
    result.officers = multiply(share, milli(defines.military.OFFICER_COMBAT_LOSS))
    local ratio = frame.ratio[1]
    if ratio then
        local fraction = peak == 0 and -1 or floor(left * 1000 / peak)
        result.shatter = fraction < shatterThreshold(ratio, frame.skill[1] or 0, floor(experience / count))
        if result.shatter and full > 0 then
            result.removal = multiply(milli(ratio), multiply(floor(left * 1000 / full), officers))
        end
    end
    return result
end

local function land_weather_keys(frame)
    return { page = tostring(floor((frame.province - 1) / 512)), cell = tostring(frame.province) }
end

local function land_combat_weather(frame)
    local military, weather = defines.military, defines.weather
    local result = { leader_impact = milli(military.COMBAT_LEADER_IMPACT), available = false }
    local cell = frame.cells[1]
    if not cell or cell.id ~= frame.province or cell.terrain ~= frame.terrain then return result end
    local terrain = require("dillen_weather_map").terrain[cell.terrain]
    if not terrain then return result end

    local rain = multiply(cell.precipitation, cell.wind + 5000)
    result.available = true
    result.rain = math.min(multiply(rain, milli(weather.LANDRAINIMPACTMODIFIER)), milli(weather.LANDRAINIMPACTCAP))
    result.night = cell.night and milli(military.BASE_NIGHT_PENALTY) or 0
    result.thermal, result.resource, result.rate = 0, "", 0
    local low = milli(weather.LANDLOWTEMPERATURETHRESHOLD)
    if cell.temperature < low then
        local cold = -(low + cell.temperature) / 20
        result.thermal = multiply(cold < 0 and ceil(cold) or floor(cold), milli(weather.LANDLOWTEMPERATUREIMPACT))
        result.resource, result.rate = "fur", milli(frame.winter_effects)
    elseif cell.temperature > milli(weather.LANDHIGHTEMPERATURETHRESHOLD) then
        result.thermal = milli(weather.LANDHIGHTEMPERATUREIMPACT)
        if terrain.humidity > 0 then
            result.resource, result.rate = "cinchona", milli(frame.jungle_effects)
        end
    end
    return result
end

local scale15 = 32768
local hundredth15 = 328
local skill_floors = { 0, 1000, 2000, 4000, 8000, 12000, 18000, 25000, 33000, 43000, 60000, 100000000 }

local function fifteen(raw)
    local value = raw * scale15 / 1000
    return value < 0 and ceil(value) or floor(value)
end

local function land_experience_enemy(frame)
    local enemy, organisation = 0, 0
    for _, groups in ipairs({ frame.attack, frame.defence }) do
        for _, opponents in ipairs(groups) do
            local count, weighted = 0, 0
            for _, members in ipairs(opponents) do
                local sum = 0
                for _, member in ipairs(members) do sum = sum + milli(member) end
                if #members > 0 then weighted = weighted + #members * floor(sum / #members) end
                count, organisation = count + #members, organisation + sum
            end
            if count > 0 then enemy = enemy + count * fifteen(floor(weighted / count)) end
        end
    end
    return { intensity15 = floor(enemy * hundredth15 / scale15), organisation = organisation }
end

local function land_experience_gain(frame)
    local size = math.max(0, math.min(6 * scale15, floor(frame.intensity15 / 4)))
    local figure = floor(size / 3) + frame.roll * scale15
    figure = floor(fifteen(milli(frame.land)) * figure / scale15)
    figure = floor((scale15 + fifteen(frame.trait)) * figure / scale15)
    figure = floor(figure * hundredth15 / scale15)
    return {
        unit_milli = multiply(floor(figure * 1000 / scale15), milli(frame.division)),
        leader15 = floor(fifteen(milli(frame.leader)) * figure / scale15)
    }
end

local function land_leader_gain(frame)
    local skill = frame.skill
    local function threshold(level)
        return skill_floors[math.min(math.max(level + 1, 1), #skill_floors)] * scale15
    end
    local experience = frame.experience15
    if experience < 0 or floor(experience * 100 / scale15 + 0.5) ~= floor(frame.experience * 100 + 0.5) then
        experience = math.max(threshold(skill), fifteen(milli(frame.experience)))
        while skill < #skill_floors - 1 and experience > threshold(skill + 1) do skill = skill + 1 end
    end
    if skill < 12 then
        local below = frame.max_skill - skill
        local factor = floor(below * below * scale15 / 5) + scale15
        if skill >= frame.max_skill then factor = floor(factor / 3) end
        experience = experience + floor(factor * frame.gain15 / scale15)
        if experience > threshold(skill + 1) then skill = skill + 1 end
    end
    return { experience15 = experience, skill = skill }
end

local function command_effects(frame)
    local doctrine = frame.attacking and "offence_modifier" or "defence_modifier"
    local ground = frame.attacking and "terrain_attack" or "terrain_defence"
    local effects = { [doctrine] = 0, [ground] = 0, night_attack = 0, river_attack = 0,
        fort_attack = 0, out_of_supply_modifier = 0, combined_arms_bonus = 0, surprise_chance = 0 }
    for _, node in ipairs(frame.chain) do
        for key, amount in pairs(effects) do
            local inherited = multiply(amount, math.max(0, node.reach))
            effects[key] = inherited < 0 and ceil(inherited / 2) or floor(inherited / 2)
        end
        for _, traits in ipairs(node.leaders) do
            for _, trait in ipairs(traits) do
                for key, amount in pairs(effects) do
                    if key == ground then
                        for _, entry in ipairs(trait[key] or {}) do
                            if entry.type == frame.terrain then amount = amount + milli(entry.value) end
                        end
                    elseif trait[key] then
                        amount = amount + milli(trait[key])
                    end
                    effects[key] = amount
                end
            end
        end
    end
    effects.leader = effects[doctrine] + effects[ground]
    return effects
end

local terrain_attack = {
    mountain = -400, forest = -200, woods = -100, marsh = -400,
    urban = -400, hills = -200, jungle = -300
}

local function adjuster(parts, key)
    if #parts == 0 then return 0 end
    local sum = 0
    for _, part in ipairs(parts) do
        if part.width > 0 or milli(part.strength) >= 100 and milli(part.organisation) >= 1000 then
            local modifiers = part.ground or part
            sum = sum + milli(modifiers[key] or 0)
        end
    end
    local mean = sum / #parts
    return mean < 0 and ceil(mean) or floor(mean)
end

local function counts_for_stacking(unit)
    if unit.frontline then return true end
    local strength, organisation, count = 0, 0, 0
    for _, part in ipairs(unit.parts) do
        strength = strength + milli(part.strength)
        organisation = organisation + milli(part.organisation)
        count = count + 1
    end
    return count > 0 and strength >= count * 100 and organisation >= count * 1000
end

local function land_stacking(frame)
    local seen, directions = {}, 0
    for _, unit in ipairs(frame.attackers) do
        if not seen[unit.location] then
            seen[unit.location] = true
            directions = directions + 1
        end
    end
    local factor = 1000 + milli(defines.military.BASE_STACKING_PENALTY)
    local function penalty(units)
        local crowd = -3 * directions
        for _, unit in ipairs(units) do
            if counts_for_stacking(unit) then crowd = crowd + 1 end
        end
        local left = 1000
        for _ = 1, math.min(99, crowd - 1) do left = multiply(left, factor) end
        return 1000 - left
    end
    return { attacker = penalty(frame.attackers), defender = penalty(frame.defenders) }
end

local function land_command_effects(frame)
    local effects = command_effects(frame)
    local military = defines.military
    local received = frame.received and frame.received[1] or frame.satisfaction
    local lack = multiply(milli(military.COMBAT_SUPPLY_LACK_IMPACT), 1000 - milli(received))
    effects.supply = -multiply(lack, 1000 + effects.out_of_supply_modifier)
    local penalty = frame.stacking and frame.stacking[frame.attacking and "attacker" or "defender"] or 0
    effects.stacking = 0
    if penalty > 0 then
        local relief = milli(frame.cooperation or 0)
        for _, node in ipairs(frame.chain) do
            relief = relief + (node.theatre_skill or 0) * 10
        end
        effects.stacking = math.min(0, relief - penalty)
    end
    local ground = frame.attacking and terrain_attack[frame.terrain] or 0
    effects.ground = ground + adjuster(frame.ground_parts or {}, frame.attacking and "attack" or "defence")
    effects.river, effects.fort = 0, 0
    local origin = frame.origins[1]
    if frame.attacking and origin then
        local edge = origin.river > 0 and "river" or origin.connections[1] and origin.connections[1][1]
        local landing = origin.sea ~= 0 and origin.rebel == 0 or edge == "sea"
        if edge == "river" then
            effects.river = math.min(0, milli(military.RIVER_CROSSING_PENALTY)
                + effects.river_attack + adjuster(origin.parts, "river"))
        end
        local level = floor(landing and origin.coastal_fort or origin.land_fort)
        if level > 0 then
            effects.fort = math.min(0, level * milli(military.BASE_FORT_PENALTY)
                + effects.fort_attack + adjuster(origin.parts, "fort"))
        end
    end
    return effects
end

local function allowed(rule, kind)
    if not rule.allowed_leader or #rule.allowed_leader == 0 then return true end
    for _, candidate in ipairs(rule.allowed_leader) do
        if candidate == kind then return true end
    end
    return false
end

local function trait_condition(frame, conditions, any)
    for key, wanted in pairs(conditions) do
        local holds = false
        if key == "or" or key == "and" then
            holds = trait_condition(frame, wanted, key == "or")
        elseif key == "terrain" then
            if type(wanted) == "table" then
                for _, terrain in ipairs(wanted) do
                    if terrain == frame.terrain then holds = true end
                end
            else
                holds = wanted == frame.terrain
            end
        elseif key == "province_temperature" then
            local cell = frame.cells and frame.cells[1]
            holds = cell ~= nil and cell.id == frame.province and cell.temperature < wanted * 1000
        elseif key == "has_combined_arms" then
            holds = frame.combat == "land_combat" and frame.has_combined_arms == true
        elseif key == "has_combat_modifier" then
            local modifier = frame.modifiers and frame.modifiers[wanted]
            holds = modifier == true or modifier == 1
        elseif key == "is_winner" then
            holds = frame.ended == true and frame.is_winner == wanted
        elseif key == "is_attacker" or key == "is_convoy" then
            holds = frame[key] == wanted
        end
        if holds == any then return any end
    end
    return not any
end

local function commander_trait_count(frame)
    local progress, traits = frame.progress, frame.traits
    local owned, rules = {}, {}
    for _, trait in ipairs(traits) do owned[string.lower(trait)] = true end
    for _, rule in ipairs(frame.rules) do
        if rule.combat == frame.combat and allowed(rule, frame.kind) then
            rules[#rules + 1] = rule
        end
    end
    table.sort(rules, function(left, right) return left.source_order < right.source_order end)
    local whole = 100000
    for _, rule in ipairs(rules) do
        local key = rule.combat .. ":" .. rule.trait
        local amount = progress[key] or 0
        if frame.duration > 0 and amount < whole and not owned[string.lower(rule.trait)]
            and (not rule.trigger or trait_condition(frame, rule.trigger, false)) then
            local share = rule.hours_required > 0 and floor(frame.duration * 1000 / rule.hours_required) or 1000
            amount = math.min(whole, amount + floor(whole * share / 1000))
            progress[key] = amount
            if amount == whole then
                traits[#traits + 1] = rule.trait
                owned[string.lower(rule.trait)] = true
            end
        end
    end
    return { current_hour = frame.current_hour, duration = 0, progress = progress,
        traits = #traits > 0 and traits or script.list() }
end

local function has_trait(side, wanted)
    if type(wanted) == "table" then
        for _, name in ipairs(wanted) do
            if has_trait(side, name) then return true end
        end
        return false
    end
    for _, name in ipairs(side.traits) do
        if string.lower(name) == string.lower(wanted) then return true end
    end
    return false
end

local function matches(side, conditions, any)
    for key, wanted in pairs(conditions) do
        local holds = false
        if key == "or" or key == "and" then
            holds = matches(side, wanted, key == "or")
        elseif key == "trait" then
            holds = has_trait(side, wanted)
        elseif key == "skill" or key == "skill_advantage" then
            holds = side[key] >= wanted
        elseif key == "is_attacker" or key == "frontage_full" or key == "reserves"
            or key == "has_armour_unit" or key == "tag" then
            holds = side[key] == wanted
        end
        if holds == any then return any end
    end
    return not any
end

local function weight(frame, side, tactic, bonus, favoured, aggression)
    if not matches(side, tactic.trigger, false) then return 0 end
    local amount = milli(tactic.base) + bonus * 1000
    if side.skill_advantage > 0 and string.lower(tactic.source_key) == favoured then
        amount = multiply(amount, 1000 + frame.counter_advantage * side.skill_advantage)
    end
    local distance = math.min(1000, math.abs(aggression - milli(tactic.aggressiveness or 0)))
    return multiply(amount, 1000 - multiply(distance, frame.aggression_impact))
end

local function pool(frame, side, favoured)
    local options, total = {}, 0
    for index, tactic in ipairs(frame.tactics) do
        local bonus = side.bonuses[index] or 0
        local amount = weight(frame, side, tactic, bonus, favoured, side.aggression)
        if amount > 0 then
            total = total + amount
            options[#options + 1] = { threshold = total, choice = tactic, weight = amount, technology = bonus }
        end
    end
    return { options = options, total = total }
end

local function pick(candidates, condition_roll, roll)
    local side = { condition_roll = condition_roll, roll = roll, total = candidates.total }
    if candidates.total == 0 then return side end
    local draw = roll % candidates.total
    for _, option in ipairs(candidates.options) do
        if draw < option.threshold then
            side.choice, side.weight, side.technology = option.choice, option.weight, option.technology
            return side
        end
    end
end

local function counter(side)
    return side.choice and string.lower(side.choice.countered_by or "") or ""
end

local function record(result, prefix, side, other)
    local choice = side.choice
    local countered = other.choice ~= nil and counter(side) == string.lower(other.choice.source_key)
    result[prefix .. "_tactic"] = choice and choice.source_key or ""
    result[prefix .. "_picture"] = choice and choice.picture or ""
    result[prefix .. "_countered"] = countered
    result[prefix .. "_condition_roll"] = side.condition_roll
    result[prefix .. "_roll"] = side.roll
    result[prefix .. "_total"] = side.total
    result[prefix .. "_weight"] = side.weight or 0
    result[prefix .. "_technology"] = side.technology or 0
    if choice and not countered then
        for _, field in ipairs({ "attacker", "defender", "combat_width", "movement_speed" }) do
            result[field] = result[field] + milli(choice[field] or 0)
        end
    end
end

local function contestant(profile)
    return setmetatable({ bonuses = {}, aggression = milli(profile.aggressiveness) }, { __index = profile })
end

local function finish(first, second, first_attacks, surprise_roll, surprised)
    local attacker, defender = first, second
    if not first_attacks then attacker, defender = second, first end
    local result = { attacker = 0, defender = 0, combat_width = 0, movement_speed = 0,
        surprise_roll = surprise_roll, surprise_taken = surprised }
    record(result, "attacker", attacker, defender)
    record(result, "defender", defender, attacker)
    return result
end

local function land_tactics_pick(frame)
    if frame.pending then
        local pending = frame.pending
        local second = pick(pending.pool, frame.second_condition, frame.second_roll)
        return finish(pending.first, second, pending.first_attacks, pending.surprise_roll, false)
    end
    local attacker, defender = contestant(frame.attacker), contestant(frame.defender)
    for _, doctrine in ipairs(frame.doctrines) do
        for index, amount in ipairs(doctrine.effects) do
            if amount ~= 0 then
                attacker.bonuses[index] = (attacker.bonuses[index] or 0) + amount * doctrine.attacker_level
                defender.bonuses[index] = (defender.bonuses[index] or 0) + amount * doctrine.defender_level
            end
        end
    end
    local first, second = attacker, defender
    if attacker.skill > defender.skill then first, second = defender, attacker end
    local selected = pick(pool(frame, first, ""), frame.first_condition, frame.first_roll)
    local favoured = counter(selected)
    local surprise_roll = -1
    if (frame.surprise_chance or 0) > 0 and favoured ~= "" then
        for index, tactic in ipairs(frame.tactics) do
            if string.lower(tactic.source_key) == favoured then
                surprise_roll = frame.second_condition % 1000
                local bonus = second.bonuses[index] or 0
                local amount = weight(frame, second, tactic, bonus, "", 0)
                if surprise_roll < frame.surprise_chance and amount > 0 then
                    local forced = { choice = tactic, technology = bonus, weight = amount,
                        condition_roll = -1, roll = -1, total = 0 }
                    return finish(selected, forced, first == attacker, surprise_roll, true)
                end
                break
            end
        end
    end
    local candidates = pool(frame, second, favoured)
    if frame.second_roll < 0 then
        return { pending = { first = selected, first_attacks = first == attacker,
            pool = candidates, surprise_roll = surprise_roll } }
    end
    local other = pick(candidates, frame.second_condition, frame.second_roll)
    return finish(selected, other, first == attacker, surprise_roll, false)
end

local function land_enemy_entry(frame)
    local initial = not frame.settled and frame.status == "uninitialized" and frame.day == -1
    if not initial then
        for _, resource in ipairs({ "supplies", "fuel" }) do
            local exempt = resource == "supplies" and frame.aboard > 0 and frame.stage == "order"
            local received = frame.settled and frame.satisfaction[resource]
            local demand = frame.demand_known and frame.demand[resource]
            if not exempt and not (received and milli(received) > 0) and not (demand and milli(demand) <= 0) then
                return false
            end
        end
    end

    if #frame.parts == 0 then return false end
    local strength, highest, experience_floor = 0, 0, 0
    for _, part in ipairs(frame.parts) do
        if not part.strength[1] or not part.highest[1] then return false end
        strength = strength + milli(part.strength[1])
        highest = highest + milli(part.highest[1])
        local rating = part.experience[1]
        if rating and rating >= 0 then
            experience_floor = experience_floor + milli(rating)
        elseif frame.opening == 1 and frame.training[1] and part.reserve[1] ~= nil then
            local trained = milli(frame.training[1])
            if not part.reserve[1] then
                experience_floor = experience_floor + math.max(0, math.min(100000, trained))
            elseif frame.penalty[1] then
                local adjusted = multiply(trained, 1000 + milli(frame.penalty[1]))
                experience_floor = experience_floor + math.max(0, math.min(100000, adjusted))
            end
        end
        if part.pride then experience_floor = experience_floor + milli(defines.military.PRIDE_BONUS_EXP) end
    end

    local ratio = frame.officers[1]
    if frame.lender[1] then ratio = frame.lender[1][1] end
    if #frame.leaders > 1 then return false end
    local skill = 0
    if frame.leaders[1] then
        skill = frame.leaders[1][1]
        if not skill then return false end
    end
    local share = highest == 0 and -1 or floor(strength * 1000 / highest)
    return share >= shatterThreshold(ratio, skill, floor(experience_floor / #frame.parts))
end

return {
    land_volley = land_volley,
    land_casualties = land_casualties,
    land_enemy_entry = land_enemy_entry,
    land_experience_enemy = land_experience_enemy,
    land_experience_gain = land_experience_gain,
    land_leader_gain = land_leader_gain,
    land_command_effects = land_command_effects,
    land_stacking = land_stacking,
    land_command_traits = command_effects,
    commander_trait_count = commander_trait_count,
    land_tactics_pick = land_tactics_pick,
    land_weather_keys = land_weather_keys,
    land_combat_weather = land_combat_weather
}
