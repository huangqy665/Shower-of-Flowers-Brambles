#!lua binary64
local squared = require("dillen_map_distance").squared
local floor, min, max, trunc = math.floor, math.min, math.max, math.modf
local kept = 10

local function even(value)
    local whole = floor(value)
    local fraction = value - whole
    if fraction > 0.5 or fraction == 0.5 and whole % 2 == 1 then return whole + 1 end
    return whole
end

local function single(value)
    if value % 1 == 0 and math.abs(value) <= 16777216 then return value end
    local mantissa, exponent = math.frexp(value)
    return math.ldexp(even(mantissa * 16777216), exponent - 24)
end

local function draw(model, value)
    local bound = max(5, even(single(value / 5)))
    return single(value + model.next() % bound)
end

local function inFaction(country)
    return country.faction and country.faction ~= ""
end

local function candidate(model, actor, holder, area)
    if not holder or not holder.enemy or holder.tag == "REB" or area.landlocked then return false end
    local tag = holder.tag
    if model.actor == "GER" and model.threatened and tag ~= "NOR" and tag ~= "SWE"
        and tag ~= "FIN" and tag ~= "DEN" then return false end
    if inFaction(actor) and inFaction(holder) then
        if tag == "FIN" then return false end
        if area.id == holder.home and (tag == "ROM" or tag == "BUL" or tag == "YUG") then return false end
    end
    return true
end

local function indexAreas(model, actor)
    local targets, england = {}, model.peers.ENG
    local reach = {ports = {}, own = {}, allowed = {}, range = model.threatened and 2000 or 5000}
    for _, seed in ipairs(model.ordered) do
        local area = model.areas[seed]
        local holder = model.peers[area.tag]
        local own = area.tag == model.actor
        if own or not model.threatened and holder and holder.together then
            for _, port in ipairs(area.ports) do
                reach.ports[#reach.ports + 1] = port
                if own then reach.own[#reach.own + 1] = port end
                if own or england and england.home == seed then reach.allowed[port] = true end
            end
        end
        if candidate(model, actor, holder, area) then
            local areas = targets[area.tag]
            if not areas then areas = {}; targets[area.tag] = areas end
            areas[#areas + 1] = area
        end
    end
    return targets, reach
end

local function ownReach(model, reach, port)
    local own, range, distance, open = reach.own, reach.range, model.distance, model.open
    for index = 1, #own do
        local home = own[index]
        local length = distance(home, port)
        if length >= 0 and length < range and open(home, port) then return true end
    end
    return false
end

local function reachable(model, reach, area)
    local ports, allowed, range = reach.ports, reach.allowed, reach.range
    local distance, open = model.distance, model.open
    for _, port in ipairs(area.ports) do
        for index = 1, #ports do
            local home = ports[index]
            local ready = allowed[home]
            if ready ~= false then
                local length = distance(port, home)
                if length >= 0 and length < range and open(port, home) then
                    if ready == nil then
                        ready = ownReach(model, reach, home)
                        allowed[home] = ready
                    end
                    if ready then return true end
                end
            end
        end
    end
    return false
end

local function mayInvade(model, actor, holder, area)
    local first = model.cells[area.ids[1]]
    if first and first.owner == model.actor then return true end
    if inFaction(actor) and not actor.leader and (actor.ic < 50 or model.lift <= 0) then return false end
    if not holder.prunes or not inFaction(holder) or holder.tag == "JAP" or actor.faction ~= "allies"
        or holder.home ~= area.id then return true end
    for _, tag in ipairs(holder.neighbors) do
        local other = model.peers[tag]
        if other and tag ~= model.actor and not other.exile and other.enemies[holder.tag] then return true end
    end
    return false
end

local function enemyIn(model, country, tag, province)
    if model.enemyIn then return model.enemyIn(country.tag, tag, province) end
    return country.tag == "REB" or tag == "REB" or country.enemies[tag]
end

local function stage(staging, area)
    if staging.seen[area.id] then return end
    staging.seen[area.id] = true
    staging.areas[#staging.areas + 1] = area
end

local function supporting(model, actor, holder, beside, capital)
    local friend = model.peers[beside.tag]
    if not friend or not friend.friend or beside.tag == holder.tag or #beside.ids == 0
        or beside.tag == model.player or capital and beside.group and beside.group == capital.group
        or inFaction(actor) and inFaction(friend) and friend.faction ~= actor.faction then return false end
    if friend.master ~= model.actor and (friend.master or model.actor == "JAP" or friend.tag == "JAP"
        or friend.tag == "POL" or friend.tag == "DEN") then return false end
    return enemyIn(model, friend, holder.tag, beside.ids[1])
end

local function touches(model, actor, holder, area, capital, staging)
    local touched = false
    for _, seed in ipairs(area.neighbors) do
        local beside = model.areas[seed]
        if not beside.landlocked then
            if beside.tag == model.actor then
                touched = true
                if seed ~= actor.home then stage(staging, beside) end
            elseif area.id == holder.home and supporting(model, actor, holder, beside, capital) then
                touched = true
                stage(staging, beside)
            end
        end
    end
    return touched
end

local function besideEnoughEnemyLand(model, actor, area)
    local provinces, needed = 0, 40
    for _, seed in ipairs(area.neighbors) do
        local beside = model.areas[seed]
        if beside.tag ~= model.actor and #beside.ids > 0 and enemyIn(model, actor, beside.tag, beside.ids[1]) then
            provinces = provinces + #beside.ids
            local holder = model.peers[beside.tag]
            if holder and holder.home == seed then needed = 25 end
            if provinces >= needed then return true end
        end
    end
    return false
end

local function sameSide(actor, holder)
    return actor.tag == holder.tag or actor.master == holder.tag or holder.master == actor.tag
        or actor.master and actor.master == holder.master
end

local function priorities(model)
    local priority, ordered = {}, {}
    for _, id in ipairs(model.priority) do
        local cell = model.cells[id]
        local area = cell and model.areas[cell.area]
        if area and not priority[area.id] then
            priority[area.id] = true
            ordered[#ordered + 1] = area
        end
    end
    return priority, ordered
end

local function addStaging(model, actor, capital, staging, priority, ordered, ranked)
    for _, area in ipairs(ordered) do
        local holder = model.peers[area.tag]
        if #area.ids > 0 and area.tag ~= "REB" and holder and (sameSide(actor, holder)
            or holder.together and not holder.enemy) then stage(staging, area) end
    end
    local count = #ranked
    for _, area in ipairs(staging.areas) do
        local seed = area.id
        if not model.failed[seed] then
            local open = not model.at_war
            if capital then open = model.route(capital.id, seed) end
            if not open then
                model.failed[seed] = true
            elseif area.tag ~= model.actor or besideEnoughEnemyLand(model, actor, area) then
                local value = single(draw(model, priority[seed] and 10500 or 500) - 5 * #area.ids)
                local holder = model.peers[area.tag]
                if holder and holder.home == seed then value = single(value * 2) end
                ranked[#ranked + 1] = {area = seed, score = even(value)}
            end
        end
    end
    if #ranked > count then
        local order = {}
        for index, entry in ipairs(ranked) do order[entry] = index end
        table.sort(ranked, function(left, right)
            if left.score == right.score then return order[left] < order[right] end
            return left.score > right.score
        end)
    end
end

local function sovietsBeaten(soviets)
    if not soviets or soviets.owns <= 0 then return false end
    return soviets.surrender ~= nil and soviets.surrender > 300
        or soviets.manpower ~= nil and single(single(soviets.manpower * 1000) / 1000) < 90
end

local function areaValue(model, holder, area, priority, beaten)
    local small = #area.ids < 5 and #area.neighbors == 0
    local ports, value = 0, 1
    if not priority and small and model.naval then
        for _, port in ipairs(area.ports) do ports = ports + trunc(model.cells[port].naval / 1000) end
    end
    if priority then
        value = 100001
    elseif ports >= 1 then
        value = model.actor == "GER" and model.year < 1944 and -99 or single(ports * 10 + 51)
    elseif area.id == holder.home then
        value = min(#area.ids, 100) + 1
        if holder.master then value = value * 0.5 end
    end
    if holder.tag == "GER" and beaten and model.major and area.id == holder.home then
        value = single(value + 900)
    end
    if model.actor == "USA" and holder.tag == "JAP" and not beaten then
        value = single(value + 200)
        if small then value = single(value + 600) end
    elseif model.actor == "JAP" then
        if holder.tag == "USA" and small then value = single(value + 600) end
        if holder.tag == "HOL" then value = single(value + 200) end
        if holder.tag == "PHI" then value = single(value + 100) end
    end
    return value
end

local function blocker(model, id)
    if not id or id <= 0 then return end
    local cell = model.cells[floor(id)]
    return cell and cell.area
end

local function provinceValue(model, area)
    local value = 0
    if model.actor == "ENG" or model.actor == "USA" then
        local rules = defines and defines.map or {}
        if blocker(model, rules.GIBRALTAR_BLOCKER) == area.id then value = 120 end
        if blocker(model, rules.SUEZ_BLOCKER) == area.id then value = value + 120 end
    end
    for index = 1, min(#area.ids, 60) do
        local cell = model.cells[area.ids[index]]
        if model.naval then value = single(value + 8 * trunc(cell.naval / 1000)) end
        if cell.points > 0 then value = single(value + 40) end
        if cell.resource then value = single(value + 30) end
        if cell.strategic then value = single(value + 40) end
        if cell.owner == model.actor then value = single(value + 5) end
    end
    local twenties = floor(min(#area.ids, 61) / 20)
    if twenties > 1 then value = single(value / twenties) end
    return value
end

local function portDivisor(area, capital)
    local least = 1000000 * 1000000
    for _, port in ipairs(area.ports) do
        for _, home in ipairs(capital.ports) do
            local distance = squared(port, home)
            if distance and distance < least then
                least = distance
                if least < 200 * 200 then return 0 end
            end
        end
    end
    return floor(math.sqrt(least) / 200)
end

local function score(model, holder, area, capital, priority, beaten)
    local total = single(areaValue(model, holder, area, priority, beaten) + provinceValue(model, area))
    local value = draw(model, total)
    if capital then
        local divisor = portDivisor(area, capital)
        if divisor > 0 then value = single(value / divisor) end
    end
    return even(value)
end

local function insert(ranked, seed, value)
    if #ranked == kept and ranked[kept].score >= value then return end
    local index = min(#ranked + 1, kept)
    while index > 1 and ranked[index - 1].score < value do
        ranked[index] = ranked[index - 1]
        index = index - 1
    end
    ranked[index] = {area = seed, score = value}
end

local function rank(model)
    local ranked = script.list()
    if model.lift < 4 * model.infantry then return ranked end
    local actor = model.peers[model.actor]
    local capital = model.areas[actor.home]
    local targets, reach = indexAreas(model, actor)
    local priority, ordered = priorities(model)
    local staging = {areas = {}, seen = {}}
    local beaten = sovietsBeaten(model.peers.SOV)
    for _, tag in ipairs(model.countries) do
        local areas = targets[tag]
        if areas then
            local holder = model.peers[tag]
            for _, area in ipairs(areas) do
                local seed = area.id
                local touched = touches(model, actor, holder, area, capital, staging)
                if not model.failed[seed] then
                    if touched or not mayInvade(model, actor, holder, area) or not reachable(model, reach, area) then
                        model.failed[seed] = true
                    else
                        insert(ranked, seed, score(model, holder, area, capital, priority[seed], beaten))
                    end
                end
            end
        end
    end
    addStaging(model, actor, capital, staging, priority, ordered, ranked)
    if #ranked > 1 then
        local cutoff = trunc(ranked[1].score / 10)
        while #ranked > 1 and ranked[#ranked].score < cutoff do ranked[#ranked] = nil end
    end
    return ranked
end

return {rank = rank}
