#!lua binary64
local floor = math.floor

local function single(value)
    if value == 0 then return 0 end
    local fraction, exponent = math.frexp(value)
    local scaled = math.ldexp(fraction, 24)
    local whole = floor(scaled)
    if scaled - whole > 0.5 or scaled - whole == 0.5 and whole % 2 == 1 then whole = whole + 1 end
    return math.ldexp(whole, exponent - 24)
end

local function include(set, tags)
    for _, tag in ipairs(tags) do set[tag] = true end
end

local function review(frame)
    local result = { plans = script.list(), survey = script.list() }
    local settled = true
    for _, head in ipairs(frame.heads) do
        if head.locations ~= 1 then return result end
        if not head.settled then settled = false end
    end
    if settled and frame.hour ~= frame.offset + 17 and frame.hour ~= frame.offset - 7 then return result end
    table.sort(frame.heads, function(left, right) return left.order < right.order end)
    local wars, enemies, count = {}, {}, 0
    include(wars, frame.attackers)
    include(wars, frame.defenders)
    local least, minimum, ranked = nil, 10000000000, true
    local undeclared = false
    for _, conflict in ipairs(frame.undeclared) do
        if conflict.attacker == frame.tag or conflict.defender == frame.tag then undeclared = true end
    end
    for _, head in ipairs(frame.heads) do
        local seen, power = {}, 0
        if not head.known and (head.hot or #head.enemies > 0 or next(wars) or undeclared) then
            head.unknown = true
            if #head.enemies > 0 then ranked = false end
        end
        if head.frontier then
            for _, tag in ipairs(head.enemies) do
                if not enemies[tag] then
                    count = count + 1
                    enemies[tag] = count
                end
                if not seen[tag] and (wars[tag] or tag == "REB" or frame.tag == "REB") then
                    if head.theirs < 0 then ranked = false end
                    power = power + head.theirs
                end
                seen[tag] = true
            end
        end
        if power < minimum then least, minimum = head, power end
    end
    local weigh, complete = false, true
    for _, head in ipairs(frame.heads) do
        local stance = 5
        if head.unknown then
            complete = false
        elseif not head.frontier then
            if head.area > 0 then stance = 1 end
        elseif head.area == 0 or head.coverage < 0 or head.theirs < 0 or head.theirs > 0 and head.ours < 0 or not ranked then
            complete = false
        else
            local ratio = head.theirs == 0 and 10000 or floor(head.ours * 1000 / head.theirs)
            if count > 1 and head ~= least then ratio = floor(ratio / 2) end
            local score = floor(head.coverage * ratio / 1000)
            stance = score < 990 and 2 or score < 1980 and 3 or 4
            if stance >= 3 then weigh = true end
        end
        result.plans[#result.plans + 1] = {
            id = head.id, current = head.stance, desired = stance, settled = head.settled,
            air_stance = head.air == 2 and 3 or 2, naval_stance = head.naval == 2 and 3 or 2
        }
    end
    result.complete = complete
    if weigh and count > 0 then result.survey[1] = { enemies = enemies, wars = wars } end
    return result
end

local function sides(frame)
    local friendly = { [frame.tag] = true }
    for _, group in ipairs(frame.friends) do include(friendly, group) end
    for _, group in ipairs(frame.together) do
        for _, tag in ipairs(group) do
            if not frame.wars[tag] and tag ~= "REB" and frame.tag ~= "REB" then friendly[tag] = true end
        end
    end
    local roster, friends, count = {}, {}, 0
    table.sort(frame.borders, function(left, right) return frame.enemies[left.tag] < frame.enemies[right.tag] end)
    for _, border in ipairs(frame.borders) do
        local neighbours = {}
        for _, controllers in ipairs(border.adjacent) do
            for _, peer in ipairs(controllers) do neighbours[peer.tag] = peer.position end
        end
        local ordered = {}
        for tag in pairs(neighbours) do
            if tag ~= border.tag and friendly[tag] and not friends[tag] then ordered[#ordered + 1] = tag end
        end
        table.sort(ordered, function(left, right)
            if neighbours[left] == neighbours[right] then return left < right end
            return neighbours[left] < neighbours[right]
        end)
        for _, tag in ipairs(ordered) do
            count = count + 1
            friends[tag] = count
            roster[tag] = true
        end
    end
    for tag in pairs(frame.enemies) do roster[tag] = true end
    return { roster = roster, friends = friends, enemies = frame.enemies }
end

local function milli(value)
    local magnitude = floor(math.abs(value) * 1000 + 0.5)
    return value < 0 and -magnitude or magnitude
end

local function batches(frame)
    local groups = script.list()
    local batch, used
    local function append(source, index, size)
        if not batch or used + size > 512 then
            batch, used = {}, 0
            groups[#groups + 1] = batch
        end
        if not batch[source] then batch[source] = { first = index - 1 } end
        batch[source].limit = index
        used = used + size
    end
    for index = 1, frame.parts do append("parts", index, 1) end
    for index, count in ipairs(frame.lent) do append("lent", index, count) end
    for index, count in ipairs(frame.waiting) do append("waiting", index, count) end
    return groups
end

local function combatValue(frame)
    local cache, total = {}, 0
    local function add(part)
        if #part.designs ~= 1 or not part.known and part.model >= 0 then return false end
        local design = part.designs[1]
        local base = frame.types[design] or frame.other[design]
        if not base then return false end
        local model = cache[design]
        if not model then
            model = {}
            cache[design] = model
        end
        local installed = {}
        for key in pairs(part.levels) do installed[#installed + 1] = key end
        table.sort(installed)
        for _, key in ipairs(installed) do
            local level = part.levels[key]
            if not model[key] then model[key] = {} end
            if not model[key][level] then model[key][level] = {} end
            model = model[key][level]
        end
        if not model[0] then
            local stats = {}
            for key, amount in pairs(base) do
                if key ~= "branch" then stats[key] = milli(amount) end
            end
            for _, key in ipairs(installed) do
                local technology = frame.technologies[key]
                if not technology then return false end
                for _, block in ipairs(technology[string.lower(design)] or {}) do
                    for stat, amount in pairs(block) do
                        if stats[stat] then
                            local times = part.levels[key] * (stat == "toughness" and 2 or 1)
                            stats[stat] = stats[stat] + times * milli(amount)
                        end
                    end
                end
            end
            if stats.soft_attack then
                local attack = stats.soft_attack + stats.hard_attack + stats.ap_attack
                local defence = floor((stats.defensiveness + stats.toughness) / 10)
                model[0] = floor((attack + defence + stats.armor_value) * (2000 - stats.softness) / 1000)
            elseif base.branch == "air" then
                model[0] = 500 + stats.air_attack + stats.air_defence
            else
                model[0] = floor((500 + stats.sea_attack + stats.sea_defence) * stats.hull / 1000)
            end
        end
        total = total + model[0]
        return true
    end
    for _, part in ipairs(frame.parts) do if not add(part) then return -1 end end
    for _, group in ipairs(frame.lent) do
        for _, part in ipairs(group) do if not add(part) then return -1 end end
    end
    for _, group in ipairs(frame.waiting) do
        for _, part in ipairs(group) do if not add(part) then return -1 end end
    end
    return total
end

local function outweighed(survey)
    if not survey then return false end
    local function sum(tags)
        local ordered, total = {}, 0
        for tag, rank in pairs(tags) do
            local pieces = survey.values[tag]
            if not pieces then return nil end
            local value = 0
            for _, subtotal in ipairs(pieces) do
                if subtotal < 0 then return nil end
                value = value + subtotal
            end
            ordered[rank] = single(single(value) / 1000)
        end
        for _, value in ipairs(ordered) do total = single(total + value) end
        return total
    end
    local enemies = sum(survey.sides.enemies)
    if not enemies then return nil end
    if enemies <= 0 then return false end
    local friends = sum(survey.sides.friends)
    if not friends then return nil end
    return single(friends / enemies) < single(0.9)
end

local function update(frame)
    local orders = {}
    local drop = outweighed(frame.strength[1])
    for _, plan in ipairs(frame.review.plans) do
        local stance = plan.desired
        if stance == 3 or stance == 4 then
            if drop == nil then stance = 5 elseif drop then stance = stance - 1 end
        end
        if stance == plan.current then stance = 5 end
        local settle = frame.review.complete and drop ~= nil and not plan.settled
        if settle or stance ~= 5 or plan.air_stance ~= 3 or plan.naval_stance ~= 3 then
            orders[plan.id] = { stance = stance, air_stance = plan.air_stance,
                naval_stance = plan.naval_stance, settle = settle }
        end
    end
    return orders
end

return { ai_plan_stance_review = review, ai_plan_stance_sides = sides,
    ai_plan_stance_batches = batches, ai_plan_stance_value = combatValue, ai_plan_stance_update = update }
