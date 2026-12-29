#!lua binary64
local marine = require("dillen_marine")
local geometry = require("dillen_weather_map")
local distance = require("dillen_map_distance")
local floor, max, min = math.floor, math.max, math.min
local inland, black = {}, {}
for _, id in ipairs(geometry.mediterranean) do inland[id] = true end
for _, id in ipairs(geometry.black_sea) do inland[id], black[id] = true, true end

local ratings = {
    police_brigade = 100, garrison_brigade = 100, militia_brigade = 90,
    paratrooper_brigade = 75, marine_brigade = 75, infantry_brigade = 20, bergsjaeger_brigade = 10
}
local roles = {
    hq_brigade = 0, police_brigade = 5, garrison_brigade = 5, militia_brigade = 5,
    bergsjaeger_brigade = 6, marine_brigade = 7, paratrooper_brigade = 8
}

local function classify(unit)
    local score, fill, softness, speed, role = 0, 0, 0, 0, 9
    local count = #unit.parts
    if count == 0 then return end
    for _, part in ipairs(unit.parts) do
        if part.maximum <= 0 then return end
        score = score + (ratings[part.type] or 1)
        fill = fill + floor(part.strength * 1000 / part.maximum + 0.000001)
        softness = softness + floor(part.softness * 1000 + 0.5)
        speed = speed + floor(part.speed * 1000 + 0.5)
        role = min(role, roles[part.type] or 9)
    end
    if role ~= 0 and softness < 500 * count then role = 3 end
    if role == 9 then role = speed >= 6000 * count and 4 or 2 end
    unit.role = role
    unit.rating = min(100, max(1, (score / count + (2 - count) * 20) * (2 - fill / count / 1000)))
    unit.fitness = min(100, floor(fill / count) / 10)
end

local function routeOpen(state, origin, goal)
    if not state.at_war then return true end
    if not origin then return false end
    for _, from in ipairs(origin.ports) do
        for _, to in ipairs(goal.ports) do
            if (not state.sealed or inland[from.sea] == inland[to.sea])
                and (not state.black or black[from.sea] == black[to.sea]) then return true end
        end
    end
    return false
end

local function mayShip(head, unit, goal)
    local own, bound = unit.here, unit.standing
    if not goal or not unit.role or not unit.available or unit.withdrawing or unit.battles > 0 then return false end
    if not own or own.group == goal.group or not bound or bound.enemy or #bound.ports == 0 then return false end
    local guards = own.guards[tostring(unit.location)]
    if guards and (head.idle[unit.location] or 0) - (unit.idle and 1 or 0) < guards then return false end
    if goal.enemy and (unit.role == 0 or unit.role == 5) then return false end
    if not goal.enemy and (unit.role == 3 or unit.role == 4)
        and (goal.isolated and not goal.capital or own.hot) then return false end
    return routeOpen(head.lift, own, goal)
end

local function report(unit, target)
    local old = unit.anchor
    if old and unit.division then old.have = old.have - 1 end
    unit.target, unit.anchor = target, target or unit.here
    if unit.anchor and unit.division then unit.anchor.have = unit.anchor.have + 1 end
    if unit.parent then
        local family = unit.parent.family
        if old then family[old] = family[old] - 1 end
        if unit.anchor then family[unit.anchor] = (family[unit.anchor] or 0) + 1 end
    end
end

local function release(head)
    local embark = head.byPort[head.prior.embark]
    for _, area in ipairs(head.lift.regions) do
        if not area.external and area.have > area.need and area.inbound then
            local candidates = {}
            for _, unit in ipairs(area.inbound) do
                if unit.division and #unit.carriers == 0 and unit.standing and unit.standing.need > 0 then
                    local port = embark and head.prior.embark or unit.old
                    unit.range = embark and unit.here ~= embark and 10000
                        or floor(math.sqrt(distance.squared(unit.location, port) or 0))
                    candidates[#candidates + 1] = unit
                end
            end
            table.sort(candidates, function(left, right)
                if left.range == right.range then return left.index < right.index end
                return left.range > right.range
            end)
            for _, unit in ipairs(candidates) do
                if area.have <= area.need then break end
                report(unit, nil)
            end
        end
    end
    local stranded = 0
    for _, unit in ipairs(head.land) do
        if unit.target then
            if not mayShip(head, unit, unit.target) and #unit.carriers == 0 then report(unit, nil) end
        elseif unit.division and unit.standing and unit.standing.external and unit.standing.owned then
            unit.stranded = true
            stranded = stranded + 1
        end
    end
    return stranded
end

local function separated(source, target)
    for _, border in ipairs(source.foes) do
        if target.beside[border] then return true end
    end
    return false
end

local function best(head, target, deficit)
    local choice, highest = nil, 0
    for _, unit in ipairs(head.land) do
        local own = unit.standing
        if unit.division and not unit.target and #unit.carriers == 0 and (unit.stranded or deficit > 0)
            and own and (own.need == 0 or own.have > own.need) and not (unit.role == 8 and head.airborne)
            and mayShip(head, unit, target) and not separated(own, target) then
            local score = own.have - own.need + (unit.stranded and 10000 or 0)
            if target.enemy then score = score + unit.fitness
            elseif not target.hot and own.hot then score = score + unit.rating
            elseif target.hot and not own.hot then score = score + 101 - unit.rating end
            if target.isolated then score = score + 2 * unit.rating end
            if unit.parent then
                if unit.parent.anchor == target then score = score + 100 end
                score = score + 50 * (unit.parent.family[target] or 0)
            end
            if own.hot then
                if unit.role == 5 then score = score * 2
                elseif head.active[unit.bound] then score = score / 4 end
            end
            if score > highest then choice, highest = unit, score end
        end
    end
    return choice
end

local function fill(head, stranded)
    local ordered = {}
    for _, area in ipairs(head.lift.regions) do
        if not area.external then
            area.deficit = area.need - area.have
            ordered[#ordered + 1] = area
        end
    end
    table.sort(ordered, function(left, right)
        if left.owned ~= right.owned then return not left.owned end
        if left.deficit ~= right.deficit then
            if left.owned then return left.deficit > right.deficit end
            return left.deficit < right.deficit
        end
        if not left.owned then return left.ordinal > right.ordinal end
        if left.size ~= right.size then return left.size > right.size end
        return left.ordinal < right.ordinal
    end)
    for index, area in ipairs(ordered) do
        local deficit = area.deficit
        local extra = not area.enemy and stranded > deficit and (area.hot or area == head.largest) and stranded or 0
        local want = max(extra, deficit)
        if want > 0 and (area.enemy and area.landing > 0 or not area.enemy and #area.ports > 0) then
            local following = ordered[index + 1] and ordered[index + 1].deficit or 0
            while want >= 0 and (want >= following or area.enemy and want > 0) do
                local unit = best(head, area, deficit)
                if not unit then break end
                report(unit, area)
                unit.old = nil
                if unit.stranded then
                    unit.stranded, extra = false, extra - 1
                else
                    deficit = deficit - 1
                end
                want = max(extra, deficit)
            end
        end
    end
    for _, unit in ipairs(head.land) do
        if not unit.division and not unit.target and unit.kind ~= "theatre" and #unit.carriers == 0 then
            local goal, most = unit.here, 0
            if goal then most = unit.children[goal] or 0 end
            for _, area in ipairs(head.lift.regions) do
                local count = unit.children[area] or 0
                if count > most then goal, most = area, count end
            end
            if goal and goal ~= unit.here and not goal.enemy and #goal.ports > 0 then
                unit.target, unit.later, unit.old = goal, true, nil
            end
        end
    end
end

local function listPorts(area)
    local result = script.list()
    for _, port in ipairs(area.ports) do result[#result + 1] = port.id end
    return result
end

local function prepare(head)
    local work = { home = 0, fleets = head.fleets, prior = head.prior, requests = script.list(),
        land = script.list(), regions = {}, aims = script.list() }
    if head.largest and #head.largest.ports > 0 then work.home = head.largest.ports[1].id end
    for _, aim in ipairs(head.objectives) do work.aims[#work.aims + 1] = aim.province end
    if #work.aims == 0 then work.aims = head.area end
    if #work.aims == 0 and head.location then work.aims[1] = head.location end
    local sources, goals, needed = {}, {}, {}
    for _, unit in ipairs(head.land) do
        if unit.target then
            local here, goal = unit.here, unit.target
            local target = unit.old or (goal.enemy and goal.landing or 0)
            local listed = not unit.later and #unit.carriers == 0
            work.land[#work.land + 1] = { key = unit.key, source = here and here.id or 0, at = unit.location,
                region = goal.id, target = target, weight = listed and floor(unit.weight) or 0, listed = listed }
            if here then sources[here] = true end
            goals[goal] = true
            if target == 0 and #goal.ports > 1 then needed[goal] = true end
        end
    end
    local function request(port, candidates)
        local wanted = script.list()
        for id in pairs(candidates) do
            if marine.ports[id] or marine.waters[id] then wanted[#wanted + 1] = id end
        end
        if #wanted > 0 then work.requests[#work.requests + 1] = { port = port, targets = wanted } end
    end
    for _, region in ipairs(head.lift.regions) do
        if goals[region] or sources[region] then
            local ports = listPorts(region)
            work.regions[tostring(region.id)] = { ports = ports, owned = region.owned,
                evacuate = not region.external and region.need < 1 }
            local candidates = {}
            if needed[region] then
                for _, id in ipairs(work.aims) do candidates[id] = true end
            end
            if head.fleets and sources[region] then
                for _, entry in ipairs(work.land) do
                    if entry.listed and entry.source == region.id then
                        if entry.target > 0 then candidates[entry.target] = true
                        else
                            for _, port in ipairs(head.byId[entry.region].ports) do candidates[port.id] = true end
                        end
                        if #ports > 1 then candidates[entry.at] = true end
                    end
                end
            end
            for _, port in ipairs(ports) do request(port, candidates) end
        end
    end
    return work
end

local function bind(head, units, idle)
    head.idle, head.byPort, head.byId, head.active = idle, {}, {}, {}
    for _, id in ipairs(head.area) do head.active[id] = true end
    for _, area in ipairs(head.lift.regions) do
        head.byId[area.id] = area
        for _, port in ipairs(area.ports) do head.byPort[port.id] = area end
        if area.landing > 0 then head.byPort[area.landing] = area end
        if not area.external and (not head.largest or area.size > head.largest.size) then head.largest = area end
        area.beside, area.have = {}, 0
        for _, id in ipairs(area.foes) do area.beside[id] = true end
    end
    for index, unit in ipairs(head.land) do
        unit.index, unit.family, unit.children = index, {}, {}
        unit.here, unit.standing = head.byId[unit.origin], head.byId[unit.destination]
        unit.old = (head.prior.targets or {})[unit.key]
        unit.target = head.byPort[unit.old]
        classify(unit)
        if unit.target and unit.target.external and (unit.role ~= 0 or not unit.target.owned) then unit.target = nil end
        if unit.target then
            local goal = unit.target
            goal.inbound = goal.inbound or {}
            goal.inbound[#goal.inbound + 1] = unit
        end
        unit.anchor = unit.target or unit.standing
        if unit.anchor and unit.division then unit.anchor.have = unit.anchor.have + 1 end
    end
    for _, unit in ipairs(head.land) do
        local parent = units[unit.parents[1]]
        if parent and parent.family then
            unit.parent = parent
            if unit.anchor then parent.family[unit.anchor] = (parent.family[unit.anchor] or 0) + 1 end
            if unit.here then parent.children[unit.here] = (parent.children[unit.here] or 0) + 1 end
        end
    end
end

local function orders(frame)
    local heads, units, idle, result = {}, {}, {}, {}
    for _, head in ipairs(frame.heads) do
        head.land, head.fleets, head.airborne = {}, false, false
        heads[head.key] = head
    end
    for _, unit in ipairs(frame.units) do
        units[unit.key] = unit
        local site = unit.places[1]
        if site then
            local destination = unit.route[1] or site
            unit.location, unit.origin = site.id, site.area
            unit.bound, unit.destination = destination.id, destination.area
            unit.division = unit.kind == "division"
            unit.idle = unit.division and #unit.route == 0 and #unit.carriers == 0
            if unit.idle then idle[site.id] = (idle[site.id] or 0) + 1 end
        end
    end
    for _, unit in ipairs(frame.units) do
        if unit.location then
            local ancestor, visited = unit, {}
            while ancestor and not heads[ancestor.key] and not visited[ancestor.key] do
                visited[ancestor.key] = true
                ancestor = units[ancestor.parents[1]]
            end
            local head = ancestor and heads[ancestor.key]
            if head then
                if unit.kind == "navy" then
                    if unit.capacity >= 1 then head.fleets = true end
                elseif unit.kind == "air" then
                    if unit.capacity >= 1 then head.airborne = true end
                else
                    head.land[#head.land + 1] = unit
                    if unit.key == head.key then head.location = unit.location end
                end
            end
        end
    end
    for _, head in ipairs(frame.heads) do
        if head.lift.regions then
            bind(head, units, idle)
            fill(head, release(head))
            result[head.key] = prepare(head)
        end
    end
    return result
end

local function harbor(frame)
    local targets = frame.targets
    local stops = #targets == 1 and { [targets[1]] = 1 } or nil
    local measured, result = marine.distances(frame.port, math.huge, stops), {}
    for _, id in ipairs(targets) do
        if measured[id] then result[tostring(id)] = measured[id] end
    end
    return { key = tostring(frame.port), value = result }
end

local function nearest(ports, aims, chart, required)
    local best, least = 0, math.huge
    if #aims == 0 then return best end
    for _, id in ipairs(ports) do
        local distances = chart[tostring(id)] or {}
        if not required or distances[tostring(required)] then
            local sum = 0
            for _, aim in ipairs(aims) do sum = sum + (distances[tostring(aim)] or 0) end
            local average = floor(sum / #aims)
            if average < least then best, least = id, average end
        end
    end
    return best
end

local function most(left, right)
    if left.votes == right.votes then return left.order < right.order end
    return left.votes > right.votes
end

local function pair(frame)
    local work, chart = frame.work, frame.chart
    local result = {port = 0, weight = 0, embark = 0, debark = 0, targets = {}}
    local goals, votes, routes = {}, {}, {}
    for _, item in ipairs(work.land) do
        local target, source = work.regions[tostring(item.region)], work.regions[tostring(item.source)]
        local port = item.target
        if port == 0 then
            if not goals[item.region] then goals[item.region] = nearest(target.ports, work.aims, chart) end
            port = goals[item.region]
        end
        if port > 0 then
            result.targets[item.key] = port
            result.weight = result.weight + item.weight
            if source and item.listed and item.source ~= item.region then
                local route = votes[port]
                if not route then
                    route = { port = port, votes = 0, order = #routes + 1, sources = {}, candidates = {} }
                    votes[port], routes[#routes + 1] = route, route
                end
                route.votes = route.votes + (source.evacuate and 4 or 1) + (target.owned and 0 or 10)
                local boarding = route.sources[item.source]
                if not boarding then
                    boarding = { ports = source.ports, troops = {}, votes = 0, order = #route.candidates + 1 }
                    route.sources[item.source], route.candidates[#route.candidates + 1] = boarding, boarding
                end
                boarding.troops[#boarding.troops + 1], boarding.votes = item.at, boarding.votes + 1
                if (work.prior.embark or 0) > 0 and port == work.prior.debark then
                    for _, origin in ipairs(source.ports) do
                        if origin == work.prior.embark then result.embark, result.debark = origin, port end
                    end
                end
            end
        end
    end
    if result.weight > 0 then result.port = work.home end
    if not work.fleets or result.weight == 0 or result.embark > 0 then return result end
    table.sort(routes, most)
    for _, route in ipairs(routes) do
        table.sort(route.candidates, most)
        for _, candidate in ipairs(route.candidates) do
            local port = nearest(candidate.ports, candidate.troops, chart, route.port)
            if port > 0 then
                result.embark, result.debark = port, route.port
                return result
            end
        end
    end
    return result
end

return { sealift_orders = orders, sealift_harbor = harbor, sealift_pair = pair }
