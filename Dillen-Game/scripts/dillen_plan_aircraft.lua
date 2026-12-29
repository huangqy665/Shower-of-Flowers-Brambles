#!lua binary64
local marine = require("dillen_marine")
local floor = math.floor

local function sides(frame)
    local result = {}
    local function entry(tag)
        if not result[tag] then result[tag] = {} end
        return result[tag]
    end
    for _, list in ipairs(frame.opposed) do
        for _, tag in ipairs(list) do entry(tag).enemy = 0 end
    end
    entry(frame.tag).friendly = true
    for _, list in ipairs(frame.fellows) do
        for _, tag in ipairs(list) do
            if tag ~= frame.tag and tag ~= "REB" and frame.tag ~= "REB" and not result[tag] then
                entry(tag).friendly = true
            end
        end
    end
    local nextTarget = 0
    local function append(tag)
        if tag and entry(tag).enemy == nil then
            nextTarget = nextTarget + 1
            entry(tag).enemy = nextTarget
        end
    end
    for _, region in ipairs(frame.undeclared) do
        if region.attacker == frame.tag then append(region.defender)
        elseif region.defender == frame.tag then append(region.attacker) end
    end
    for _, tag in ipairs(frame.targets) do append(tag) end
    return result
end

local function available(frame)
    local activated, usable = {}, {}
    for _, grant in ipairs(frame.grants) do
        for _, key in ipairs(grant) do activated[string.lower(key)] = true end
    end
    for _, model in ipairs(frame.aircraft) do
        local allowed = #model.usable_by == 0
        for _, tag in ipairs(model.usable_by) do
            if string.upper(tag) == frame.tag then allowed = true end
        end
        local key = string.lower(model.key)
        if allowed and (model.active or activated[key]) then usable[key] = true end
    end
    return usable
end

local function roundEven(numerator, divisor)
    local whole = floor(numerator / divisor)
    local twice = (numerator - whole * divisor) * 2
    if twice > divisor or twice == divisor and whole % 2 ~= 0 then return whole + 1 end
    return whole
end

local function minimum(assessment, usable, naval)
    local want = floor((assessment.land_brigades + 3 * assessment.division_need) / 40)
    local result, tactical = {}, 0
    local function set(key, amount)
        if usable[key] and amount ~= 0 then result[key] = amount end
    end
    set("interceptor", want)
    if usable.tactical_bomber then
        tactical = want
        set("tactical_bomber", want)
    else
        set("cas", want)
    end
    set("naval_bomber", roundEven(naval, 1000))
    set("multi_role", roundEven(tactical * 1000 + naval, 2000))
    return result
end

local function same(previous, proposed)
    for key, count in pairs(previous) do
        if count ~= (proposed[key] or 0) then return false end
    end
    for key, count in pairs(proposed) do
        if previous[key] ~= count then return false end
    end
    return true
end

local function weight(ship, enemy)
    if ship.key == "heavy_cruiser" then return 70 end
    if ship.capital then return 150 end
    if enemy and ship.sub or not enemy and ship.transport then return 0 end
    return 20
end

local function sectors(frame)
    local result = {}
    for index, head in ipairs(frame.heads) do
        local sector = {head = head, ordinal = index, ports = {}, ships = 0, capital = false,
            report = {enemy_fleets = script.list(), friendly_fleets = script.list(), enemy_sightings = script.list(),
                enemy_ships = 0, friendly_ships = 0, naval_score = 0}}
        for _, site in ipairs(head.sites) do
            if site.area == frame.capital[1] then sector.capital = true end
            if site.level > 0 then sector.ports[#sector.ports + 1] = site end
        end
        result[#result + 1] = sector
    end
    table.sort(result, function(left, right)
        if left.head.order ~= right.head.order then return left.head.order < right.head.order end
        return left.ordinal < right.ordinal
    end)
    return result
end

local function routeOrigin(fleet)
    if marine.ports[fleet.location] or marine.waters[fleet.location] then return fleet.location end
    return fleet.outlet
end

local function origins(owners)
    local result, seen, batch, size = script.list(), {}, nil, 0
    for _, owner in ipairs(owners) do
        for _, fleet in ipairs(owner.fleets) do
            if fleet.location > 0 then
                local origin = routeOrigin(fleet)
                local key = tostring(origin)
                if not seen[key] then
                    if not batch or size == 64 then
                        batch, size = {}, 0
                        result[#result + 1] = batch
                    end
                    seen[key], batch[key], size = true, {id = origin}, size + 1
                end
            end
        end
    end
    return result
end

local function assign(theatres, fleet, enemy, routes)
    if fleet.location <= 0 then return end
    local sector = marine.fleetOwner(theatres, {count = enemy and #fleet.ships or 0, location = fleet.location,
        distances = routes[tostring(routeOrigin(fleet))]})
    if not sector then return end
    local best = sector.report
    if enemy then
        sector.ships = sector.ships + #fleet.ships
        best.enemy_fleets[#best.enemy_fleets + 1] = fleet.id
        best.enemy_sightings[#best.enemy_sightings + 1] = fleet.location
        best.enemy_ships = best.enemy_ships + #fleet.ships
    else
        best.friendly_fleets[#best.friendly_fleets + 1] = fleet.id
        best.friendly_ships = best.friendly_ships + #fleet.ships
    end
    for _, ship in ipairs(fleet.ships) do
        local score = weight(ship, enemy)
        best.naval_score = best.naval_score + (enemy and score or -score)
    end
end

local function formationOrder(key)
    local prefix, suffix = key:match("^(dillen%.force%.%x+%.%x+%.0)%.([%d%.]+)$")
    if not prefix then return key end
    return prefix .. "." .. suffix:gsub("%d+", function(number) return string.format("%010d", tonumber(number)) end)
end

local function fleetOrder(fleet)
    local path = {}
    for index = #fleet.lineage, 1, -1 do
        path[#path + 1] = formationOrder(fleet.lineage[index])
    end
    return table.concat(path, "/")
end

local function update(frame)
    local theatres, routes = sectors(frame), {}
    for _, batch in ipairs(frame.routes) do
        for key, distances in pairs(batch) do routes[key] = distances end
    end
    local enemies, friends = {}, {}
    for _, owner in ipairs(frame.owners) do
        if owner.side.enemy ~= nil then enemies[#enemies + 1] = owner end
        if owner.side.friendly then friends[#friends + 1] = owner end
        for _, fleet in ipairs(owner.fleets) do fleet.order = fleetOrder(fleet) end
        table.sort(owner.fleets, function(left, right)
            if left.order ~= right.order then return left.order < right.order end
            return left.id < right.id
        end)
    end
    table.sort(enemies, function(left, right)
        if left.side.enemy ~= right.side.enemy then return left.side.enemy < right.side.enemy end
        return left.position < right.position
    end)
    table.sort(friends, function(left, right)
        if left.tag == frame.tag then return right.tag ~= frame.tag end
        if right.tag == frame.tag then return false end
        return left.position < right.position
    end)
    for _, owner in ipairs(enemies) do
        for _, fleet in ipairs(owner.fleets) do assign(theatres, fleet, true, routes) end
    end
    for _, sector in ipairs(theatres) do sector.ships = 0 end
    for _, owner in ipairs(friends) do
        for _, fleet in ipairs(owner.fleets) do assign(theatres, fleet, false, routes) end
    end
    local usable, result = available(frame), {}
    for _, sector in ipairs(theatres) do
        local head = sector.head
        local assessment = head.assessment
        if assessment.land_brigades ~= nil and assessment.division_need ~= nil then
            local wanted = minimum(assessment, usable, sector.report.naval_score)
            local proposal = {report = sector.report}
            if not same(head.previous, wanted) then proposal.min = wanted end
            result[head.id] = proposal
        end
    end
    return result
end

local function mark(list, result)
    result = result or {}
    for _, key in ipairs(list) do result[key] = true end
    return result
end

local function warFront(frame)
    local enemies = mark(frame.attackers, mark(frame.defenders, {REB = true}))
    local friends = mark(frame.allies, mark(frame.fellows, mark(frame.partners)))
    local preparing, opposed, regional, closed = {}, {}, {}, {}
    local actor
    for _, peer in ipairs(frame.peers) do
        if peer.tag == frame.tag then actor = peer end
        if enemies[peer.tag] and peer.factions[1] then opposed[peer.factions[1]] = true end
    end
    for _, target in ipairs(frame.targets) do preparing[target.tag] = true end
    for _, conflict in ipairs(frame.undeclared) do
        local tag
        if conflict.attacker == frame.tag then tag = conflict.defender
        elseif conflict.defender == frame.tag then tag = conflict.attacker end
        if tag then
            regional[tag] = regional[tag] or {}
            regional[tag][conflict.region] = true
        end
    end
    local master, faction = actor.masters[1], actor.factions[1]
    for _, peer in ipairs(frame.peers) do
        local tag, owner = peer.tag, peer.masters[1]
        local friend = friends[tag] or tag == frame.tag or owner == frame.tag or tag == master
            or master and master == owner or faction and faction == peer.factions[1]
        if not friend and (opposed[peer.factions[1]] or preparing[tag] and peer.owns > 0 and not peer.exile) then
            enemies[tag] = true
        end
    end
    for _, edge in ipairs(frame.impassable) do
        for _, other in ipairs(edge.destinations) do
            closed[edge.origin] = closed[edge.origin] or {}
            closed[other] = closed[other] or {}
            closed[edge.origin][other], closed[other][edge.origin] = true, true
        end
    end
    return function(head)
        for _, site in ipairs(head.area) do
            for _, beside in ipairs(site.borders) do
                if not (closed[site.id] and closed[site.id][beside.id]) then
                    local tag = beside.holders[1]
                    if beside.rebels > 0 or enemies[tag] then return true end
                    if regional[tag] then
                        for _, region in ipairs(beside.regions) do
                            if regional[tag][region] then return true end
                        end
                    end
                end
            end
        end
        return false
    end
end

local listed = {"tactical_bomber", "strategic_bomber", "naval_bomber", "transport_plane", "paratrooper_brigade"}

local function adjust(head, counts, sign)
    for key, amount in pairs(counts) do
        head.difference[key] = head.difference[key] + sign * amount
    end
end

local function distribute(frame)
    local facing, heads, orders = warFront(frame), {}, script.list()
    for ordinal, head in ipairs(frame.heads) do
        heads[head.id] = head
        head.ordinal, head.front = ordinal, facing(head)
        head.capital = mark(head.jurisdiction)[frame.capital[1]]
        head.allowed, head.difference = mark(head.legal), {}
        for _, key in ipairs(listed) do head.difference[key] = head.min[key] or 0 end
    end
    table.sort(frame.heads, function(left, right)
        if left.order ~= right.order then return left.order < right.order end
        return left.ordinal < right.ordinal
    end)
    local included = mark(listed)
    for ordinal, unit in ipairs(frame.units) do
        unit.ordinal, unit.counts = ordinal, {}
        unit.order = formationOrder(unit.key)
        for _, key in ipairs(unit.parts) do
            if included[key] then unit.counts[key] = (unit.counts[key] or 0) + 1 end
        end
        for _, ancestor in ipairs(unit.lineage) do
            local head = heads[ancestor]
            if head then
                unit.current = unit.current or head
                adjust(head, unit.counts, -1)
            end
        end
    end
    table.sort(frame.units, function(left, right)
        if left.order ~= right.order then return left.order < right.order end
        return left.ordinal < right.ordinal
    end)
    for _, head in ipairs(frame.heads) do
        for _, unit in ipairs(frame.units) do
            local current, counts = unit.current, unit.counts
            if not unit.moved and current ~= head and head.allowed[unit.id] then
                local pull = head.capital and (counts.transport_plane or counts.paratrooper_brigade)
                local gain = 0
                for key, amount in pairs(counts) do
                    local theirs = current and current.difference[key] or -1000
                    gain = gain + head.difference[key] - amount - (theirs + amount)
                end
                local war = unit.kind == "air" and counts.tactical_bomber and head.front and current and not current.front
                if pull or gain > 1 or war then
                    if not pull then
                        adjust(head, counts, -1)
                        if current then adjust(current, counts, 1) end
                    end
                    unit.moved = true
                    orders[#orders + 1] = {unit = unit.id, head = head.id}
                end
            end
        end
    end
    return orders
end

return {plan_aircraft_sides = sides, plan_aircraft_origins = origins,
    plan_aircraft_update = update, plan_aircraft_distribute = distribute}
