#!lua binary64
local sites = require("dillen_weather_map").sites
local geography = require("dillen_map_distance")
local floor = math.floor

local function distance(first, second)
    return floor(math.sqrt(geography.squared(first, second)))
end

local function roundEven(value)
    local whole = floor(value)
    local fraction = value - whole
    if fraction > 0.5 or fraction == 0.5 and whole % 2 == 1 then return whole + 1 end
    return whole
end

local function single(value)
    if value == 0 then return 0 end
    local mantissa, exponent = math.frexp(value)
    return math.ldexp(roundEven(mantissa * 16777216), exponent - 24)
end

local closer = single(0.1)

local function mark(list, into)
    local result = into or {}
    for _, value in ipairs(list) do result[value] = true end
    return result
end

local function relations(frame)
    local enemies = mark(frame.attackers, mark(frame.defenders, { REB = true }))
    local partners = mark(frame.fellows, mark(frame.partners))
    local friends = mark(frame.allies, mark(frame.access))
    local permitted, regional = {}, {}
    local actor
    for _, country in ipairs(frame.countries) do
        if country.tag == frame.actor then actor = country end
    end
    local master, faction = actor.masters[1], actor.factions[1]
    for _, country in ipairs(frame.countries) do
        local tag, overlord = country.tag, country.masters[1]
        local sameSide = tag == frame.actor or overlord == frame.actor or tag == master or master and master == overlord
        permitted[tag] = tag ~= "REB" and (sameSide or partners[tag] and not enemies[tag])
        if permitted[tag] or faction and faction == country.factions[1] then friends[tag] = true end
    end
    for _, conflict in ipairs(frame.undeclared) do
        local opponent = conflict.attacker == frame.actor and conflict.defender or conflict.attacker
        for _, provinces in ipairs(conflict.regions) do
            regional[opponent] = mark(provinces, regional[opponent])
        end
    end
    local function enemy(tag, province)
        return enemies[tag] or regional[tag] and regional[tag][province]
    end
    return permitted, friends, enemy
end

local function edges(province)
    return sites[province]:gmatch("(%d+):%d+")
end

local function network(frame)
    local holders, areas, sizes, unassigned = {}, {}, {}, {}
    local function register(tag, land)
        for _, province in ipairs(land) do
            local site = province.id
            holders[site] = tag
            if province.area > 0 then
                areas[site] = province.area
            elseif province.infra * frame.road > 0.1 then
                unassigned[#unassigned + 1] = site
            end
        end
    end
    for _, country in ipairs(frame.countries) do register(country.tag, country.land) end
    register("REB", frame.rebels)
    local pending = mark(unassigned)
    for _, start in ipairs(unassigned) do
        if pending[start] then
            local members, seed = { start }, nil
            pending[start] = nil
            local cursor = 1
            while cursor <= #members do
                local province = members[cursor]
                for edge in edges(province) do
                    local other = tonumber(edge)
                    if holders[other] == holders[start] then
                        if pending[other] then
                            pending[other] = nil
                            members[#members + 1] = other
                        elseif areas[other] then
                            seed = areas[other]
                        end
                    end
                end
                cursor = cursor + 1
            end
            for _, member in ipairs(members) do areas[member] = seed or start end
        end
    end
    local nearby, home = {}, areas[frame.here]
    for site, area in pairs(areas) do
        sizes[area] = (sizes[area] or 0) + 1
        if area == home then
            nearby[area] = true
            for edge in edges(site) do
                local neighbour = areas[tonumber(edge)]
                if neighbour then nearby[neighbour] = true end
            end
        end
    end
    return holders, areas, sizes, nearby
end

local function candidateFronts(frame, permitted, holders)
    local result = {}
    for _, country in ipairs(frame.countries) do
        if permitted[country.tag] then
            local theatres = {}
            for _, theatre in ipairs(country.theatres) do theatres[#theatres + 1] = theatre end
            table.sort(theatres, function(first, second) return first.order < second.order end)
            for _, theatre in ipairs(theatres) do
                local district = mark(theatre.area)
                for _, sector in ipairs(theatre.sectors) do
                    local front = { home = district[frame.here], provinces = {}, members = {} }
                    for _, cell in ipairs(sector.provinces) do
                        local province = tonumber(cell)
                        if district[province] and holders[province] == country.tag and not front.members[province] then
                            front.provinces[#front.provinces + 1] = province
                            front.members[province] = true
                        end
                    end
                    if #front.provinces > 0 then result[#result + 1] = front end
                end
            end
        end
    end
    return result
end

local function choose(frame, fronts, holders, areas, nearby, friends, enemy)
    local closed = {}
    for _, edge in ipairs(frame.impassable) do
        for _, other in ipairs(edge.destinations) do
            closed[edge.origin] = closed[edge.origin] or {}
            closed[other] = closed[other] or {}
            closed[edge.origin][other], closed[other][edge.origin] = true, true
        end
    end
    local function faces(province, target)
        local holder = holders[target]
        for edge in edges(province) do
            local nextSite = tonumber(edge)
            if areas[nextSite] and not (closed[province] and closed[province][nextSite]) then
                local neighbour = holders[nextSite]
                if neighbour == holder or enemy(holder, target) and enemy(neighbour, nextSite) then return true end
            end
        end
        return false
    end
    local best, chosen, least
    local collected = {}
    for _, target in ipairs(frame.objectives) do
        if not friends[holders[target]] then
            for _, front in ipairs(fronts) do
                for _, province in ipairs(front.provinces) do
                    if faces(province, target) then
                        if not front.collected then
                            front.collected = true
                            collected[#collected + 1] = front
                        end
                        local score = distance(province, target) + 10
                        if front.home then score = single(score * closer) end
                        if nearby[areas[province]] then score = single(score * closer) end
                        if not least or score < least then best, chosen, least = front, province, score end
                    end
                end
            end
        end
    end
    return best, chosen, collected
end

local function strength(frame, front, areas)
    local units, balance = {}, {}
    for _, unit in ipairs(frame.units) do units[unit.key] = unit end
    local divisions, others = 0, 0
    for _, unit in ipairs(frame.units) do
        local current, highest = unit, nil
        local depth = 0
        while current do
            depth = depth + 1
            assert(depth <= #frame.units, "cyclic chain of command")
            if current.kind ~= "division" and current.active then highest = current.key end
            current = units[current.parents[1]]
        end
        local own = highest == frame.headquarters
        if own and unit.kind == "division" then divisions = divisions + 1 end
        if highest and unit.children == 0 then
            local area = areas[unit.location]
            if area then balance[area] = (balance[area] or 0) + (own and 1 or -1) end
            local destination = unit.route[#unit.route]
            local order = unit.order == "none" and unit.mission or unit.order
            if not destination and order ~= "none" and order ~= "move" and order ~= "tactical_move" then
                destination = unit.destination[1]
            end
            if not own and (front.members[unit.location] or front.members[destination]) then
                others = others + 1
            end
        end
    end
    local density = single((divisions + others) / #front.provinces)
    local share = density > 0 and math.max(1, roundEven(single(divisions / density))) or 1
    return math.min(share, divisions), balance
end

local function take(frame, front, chosen, collected, areas, append)
    local share, balance = strength(frame, front, areas)
    append(chosen)
    if share > 1 then
        local rest = {}
        for index, province in ipairs(front.provinces) do
            if province ~= chosen then
                rest[#rest + 1] = { site = province, distance = distance(chosen, province), order = index }
            end
        end
        table.sort(rest, function(first, second)
            if first.distance == second.distance then return first.order < second.order end
            return first.distance < second.distance
        end)
        for index = 1, math.min(share - 1, #rest) do append(rest[index].site) end
    end
    for _, other in ipairs(collected) do
        if other ~= front then
            for _, province in ipairs(other.provinces) do
                local area = areas[province]
                if area and (balance[area] or 0) >= 0 then append(province) end
            end
        end
    end
end

local function fallback(frame, fronts, permitted, holders, areas, sizes, append)
    if frame.previous > 0 then return end
    for _, target in ipairs(frame.objectives) do
        local area = areas[target]
        if area and permitted[holders[target]] then
            for _, front in ipairs(fronts) do
                for _, province in ipairs(front.provinces) do
                    if areas[province] == area and distance(province, target) <= 600 then
                        for edge in edges(province) do
                            local neighbour = areas[tonumber(edge)]
                            if neighbour and neighbour ~= area and sizes[neighbour] < 5 then
                                append(province)
                                break
                            end
                        end
                    end
                end
            end
        end
    end
end

local function delegated_area(frame)
    local result, seen = { area = script.list() }, {}
    if #frame.objectives == 0 then return result end
    local function append(province)
        if not seen[province] then
            seen[province] = true
            result.area[#result.area + 1] = tostring(province)
        end
    end
    local permitted, friends, enemy = relations(frame)
    local holders, areas, sizes, nearby = network(frame)
    local fronts = candidateFronts(frame, permitted, holders)
    local best, chosen, collected = choose(frame, fronts, holders, areas, nearby, friends, enemy)
    if best then
        take(frame, best, chosen, collected, areas, append)
    else
        fallback(frame, fronts, permitted, holders, areas, sizes, append)
    end
    return result
end

return { delegated_area = delegated_area }
