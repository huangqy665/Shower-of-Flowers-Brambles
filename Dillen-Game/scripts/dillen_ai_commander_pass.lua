#!lua binary64
local floor = math.floor
local headquarters = {"corps", "army", "armygroup", "theatre"}

local function formationOrder(key)
    local prefix, suffix = key:match("^(dillen%.force%.%x+%.%x+%.0)%.([%d%.]+)$")
    if not prefix then return key end
    return prefix .. "." .. suffix:gsub("%d+", function(number) return string.format("%010d", tonumber(number)) end)
end

local function serviceOrder(left, right)
    if left.file ~= right.file then return left.file < right.file end
    if left.line ~= right.line then return left.line < right.line end
    return left.column < right.column
end

local function promote(frame, officers, orders)
    local vacant = {}
    for _, unit in ipairs(frame.units) do
        local post = frame.posts[unit.kind]
        if post and post.branch == "land" and unit.count >= post.minimum_subunits then
            vacant[unit.kind] = unit
        end
    end
    local nextOfficer = 1
    for _, kind in ipairs(headquarters) do
        local unit, first = vacant[kind], officers[nextOfficer]
        if unit and first and first.rank < frame.posts[kind].rank then
            orders[#orders + 1] = {unit = unit.id, officer = first.id, rank = frame.posts[kind].rank}
            nextOfficer = nextOfficer + 1
        end
    end
end

local combat = {surprise_chance = true, offence_modifier = true, defence_modifier = true,
    encirclement_bonus = true, envelopment_bonus = true}

local function effects(traits)
    local rules = {}
    for _, trait in ipairs(traits) do
        local factors, strong, ordinary = {}, 0, 0
        if trait.supply_consumption then factors[#factors + 1] = "consumption" end
        if trait.out_of_supply_modifier then factors[#factors + 1] = "shortage" end
        if trait.winter_attrition then factors[#factors + 1] = "winter" end
        for key, value in pairs(trait) do
            if combat[key] then
                strong = strong + 1
            elseif key == "terrain_attack" or key == "terrain_defence" or key == "terrain_speed" then
                ordinary = ordinary + #value
            elseif type(value) == "number" and key ~= "supply_consumption"
                and key ~= "out_of_supply_modifier" and key ~= "winter_attrition" then
                ordinary = ordinary + 1
            end
        end
        for index = 1, strong do factors[#factors + 1] = 1200 end
        for index = 1, ordinary do factors[#factors + 1] = 1100 end
        rules[string.lower(trait.source_key)] = factors
    end
    return rules
end

local function enqueue(pool, officer, rules)
    local base, factors = officer.max_skill * 100000, {}
    for _, name in ipairs(officer.traits) do
        local trait = rules[string.lower(name)]
        if trait then
            for _, factor in ipairs(trait) do
                if #factors == 0 and type(factor) == "number" then
                    base = floor(base * factor / 1000)
                else
                    factors[#factors + 1] = factor
                end
            end
        end
    end
    local signature = base .. ":" .. table.concat(factors, ":")
    local queue = pool[signature]
    if not queue then
        queue = {base = base, factors = factors, first = 1}
        pool[signature], pool[#pool + 1] = queue, queue
    end
    queue[#queue + 1] = officer
end

local function milli(value)
    return floor(value * 1000 + 0.5)
end

local function conditions(unit, post)
    local consumption, softness, garrison, head = 0, 0, false, false
    for _, part in ipairs(unit.parts) do
        consumption = consumption + milli(part.supplies) + milli(part.fuel)
        softness = softness + milli(part.softness)
        if part.key == "hq_brigade" then head = true end
        if part.key == "police_brigade" or part.key == "garrison_brigade" or part.key == "militia_brigade" then
            garrison = true
        end
    end
    local site = unit.weather[1]
    local cold = #unit.weather == 1 and site.province > 0 and site.cell.source_id == site.province
        and site.cell.picture and site.cell.picture ~= 0 and site.cell.temperature and site.cell.temperature < -5000
    return {
        consumption = unit.count > 0 and floor(floor(consumption / unit.count) / 2) or 0,
        shortage = unit.received >= 0 and milli(unit.received) ~= 1000 and 1500 or 1100,
        winter = cold and 1500 or 1100,
        halve = post.branch == "land" and garrison and not head and softness >= 500 * unit.count
    }
end

local function pick(pool, context)
    local chosen, threshold = nil, 1250
    for index, queue in ipairs(pool) do
        local fit = queue.base
        for _, factor in ipairs(queue.factors) do
            fit = floor(fit * (context[factor] or factor) / 1000)
        end
        if context.halve then fit = floor(fit / 2) end
        if fit >= threshold then
            chosen, threshold = index, floor(fit * 1250 / 1000)
        end
    end
    if not chosen then return end
    local queue = table.remove(pool, chosen)
    local officer = queue[queue.first]
    queue.first = queue.first + 1
    local following = queue[queue.first]
    if following then
        while pool[chosen] and pool[chosen][pool[chosen].first].order < following.order do
            chosen = chosen + 1
        end
        table.insert(pool, chosen, queue)
    end
    return officer.id
end

local function assign(frame, officers, orders)
    local pools, wildcard, rules = {}, {}, effects(frame.traits)
    for _, post in pairs(frame.posts) do
        if post.rank == 0 then wildcard[post.branch] = true end
    end
    for order, officer in ipairs(officers) do
        if officer.max_skill > 0 then
            local key = officer.branch .. ":" .. (wildcard[officer.branch] and 0 or officer.rank)
            pools[key] = pools[key] or {}
            officer.order = order
            enqueue(pools[key], officer, rules)
        end
    end
    for _, unit in ipairs(frame.units) do unit.order = formationOrder(unit.key) end
    table.sort(frame.units, function(left, right)
        if left.order ~= right.order then return left.order < right.order end
        return left.id < right.id
    end)
    for _, unit in ipairs(frame.units) do
        local post = frame.posts[unit.kind]
        local pool = post and pools[post.branch .. ":" .. post.rank]
        if pool and #pool > 0 and unit.count >= post.minimum_subunits and #unit.parts == unit.count then
            local selected = pick(pool, conditions(unit, post))
            if selected then orders[#orders + 1] = {unit = unit.id, officer = selected} end
        end
    end
end

local function commanderPass(frame)
    local officers, orders = {}, script.list()
    for _, officer in ipairs(frame.officers) do
        local file = officer.path:match("([^/\\]+%.txt)$")
        if file and not file:find("[\128-\255]") and officer.line > 0 and officer.column >= 0
            and officer.rank > 0 and (frame.action == "assign" or officer.branch == "land") then
            officer.file = file
            officers[#officers + 1] = officer
        end
    end
    table.sort(officers, serviceOrder)
    for index = 2, #officers do
        local prior, current = officers[index - 1], officers[index]
        if prior.file == current.file and (prior.path ~= current.path or not serviceOrder(prior, current)) then
            return orders
        end
    end
    if frame.action == "promote" then promote(frame, officers, orders)
    elseif frame.action == "assign" then assign(frame, officers, orders) end
    return orders
end

return {ai_commander_pass = commanderPass}
