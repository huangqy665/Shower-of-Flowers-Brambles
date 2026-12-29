#!lua binary64
local geography = require("dillen_map_distance")
local sites = require("dillen_weather_map").sites
local agents = require("dillen_agents")

local function edges(province)
    return sites[province]:gmatch("(%d+):%d+")
end

local function walk(start, seen, accepts, take)
    local stack = { edges(start) }
    seen[start] = true
    take(start)
    while #stack > 0 do
        local province = tonumber((stack[#stack]()))
        if not province then
            stack[#stack] = nil
        elseif not seen[province] and accepts(province) then
            seen[province] = true
            take(province)
            stack[#stack + 1] = edges(province)
        end
    end
end

local function supply(frame)
    local result, eligible, seen = script.list(), {}, {}
    for _, province in ipairs(frame.provinces) do eligible[province] = true end
    for _, province in ipairs(frame.provinces) do
        if not seen[province] then
            local members = script.list()
            walk(province, seen, function(other) return eligible[other] end, function(member)
                members[#members + 1] = member
            end)
            result[#result + 1] = members
        end
    end
    return result
end

local function network(frame, relations)
    local map = { actor = frame.actor, relations = relations, holders = {}, supplied = {}, areas = {}, home = {} }
    local function register(tag, held, supplied)
        for _, province in ipairs(held) do
            if not sites[province] or map.holders[province] and map.holders[province] ~= tag then return false end
            map.holders[province] = tag
        end
        for _, provinces in ipairs(supplied) do
            local area = { order = #map.areas + 1, provinces = provinces, holder = tag }
            map.areas[area.order] = area
            if tag == frame.actor then map.home[#map.home + 1] = area end
            for _, member in ipairs(provinces) do map.supplied[member] = area end
        end
        return true
    end
    if not register(frame.actor, frame.held, frame.supplied) then return nil end
    for _, neighbor in ipairs(frame.neighbors) do
        if not register(neighbor.tag, neighbor.held, neighbor.supplied) then return nil end
    end
    for _, province in ipairs(frame.borderlands) do
        if not map.holders[province] then map.holders[province] = false end
    end
    for _, province in ipairs(frame.rebels) do map.holders[province] = "REB" end
    return map
end

local function borders(map, province)
    for edge in edges(province) do
        local other = tonumber(edge)
        if map.holders[other] ~= nil and map.holders[other] ~= map.actor then return true end
    end
    return false
end

local function touch(members, province)
    for edge in edges(province) do
        if members[tonumber(edge)] then return true end
    end
    return false
end

local function appendFront(front, other)
    for _, province in ipairs(other.provinces) do
        front.provinces[#front.provinces + 1] = province
        front.members[province] = true
    end
    front.hot = front.hot or other.hot
end

local function placeFront(map, made, province)
    local enemy, hot = nil, false
    for edge in edges(province) do
        local tag = map.holders[tonumber(edge)]
        if tag ~= nil and tag ~= map.actor then
            if not enemy or map.relations.worthy[tag] or not map.relations.worthy[enemy] then enemy = tag end
            if map.relations.enemies[tag] then
                hot = true
                break
            end
        end
    end
    local joined = {}
    for index, front in ipairs(made) do
        if (hot and front.hot or front.enemy == enemy) and touch(front.members, province) then
            joined[#joined + 1] = index
        end
    end
    local first = made[joined[1]]
    if not first then
        first = { enemy = enemy, hot = hot, provinces = script.list(), members = {} }
        made[#made + 1] = first
    end
    for index = #joined, 2, -1 do appendFront(first, table.remove(made, joined[index])) end
    first.provinces[#first.provinces + 1] = province
    first.members[province] = true
end

local function countryFronts(map, area)
    local made, seen = script.list(), {}
    local function eligible(province)
        return map.supplied[province] == area and borders(map, province)
    end
    for _, province in ipairs(area.provinces) do
        if not seen[province] and eligible(province) then
            walk(province, seen, eligible, function(member) placeFront(map, made, member) end)
        end
    end
    for _, front in ipairs(made) do
        if front.hot then
            local counts, most = {}, 0
            for _, province in ipairs(front.provinces) do
                for edge in edges(province) do
                    local other = map.supplied[tonumber(edge)]
                    if other and other ~= area then counts[other] = (counts[other] or 0) + 1 end
                end
            end
            for _, other in ipairs(map.areas) do
                if (counts[other] or 0) > most then front.faces, most = other, counts[other] end
            end
        end
    end
    local cursor = 1
    while cursor <= #made do
        local front, joined = made[cursor], false
        if front.hot then
            for _, other in ipairs(made) do
                if other ~= front and other.hot and other.faces == front.faces then
                    appendFront(other, front)
                    table.remove(made, cursor)
                    joined = true
                    break
                end
            end
        end
        if not joined then cursor = cursor + 1 end
    end
    return made
end

local function chain(provinces)
    local pending, put, ordered = {}, {}, script.list()
    for _, id in ipairs(provinces) do pending[id] = true end
    while #ordered < #provinces do
        local first, least
        for _, id in ipairs(provinces) do
            if not put[id] then
                local count = 0
                for edge in edges(id) do
                    local other = tonumber(edge)
                    if pending[other] then count = count + 1 end
                end
                if not first or count < least then first, least = id, count end
                if count < 2 then break end
            end
        end
        if not first then break end
        walk(first, put, function(other)
            return pending[other]
        end, function(member) ordered[#ordered + 1] = member end)
    end
    return ordered
end

local function district()
    return { provinces = script.list(), members = {}, fronts = script.list(), hot = false }
end

local function give(zone, province)
    if zone.members[province] then return end
    zone.members[province] = true
    zone.provinces[#zone.provinces + 1] = province
end

local function attachFront(zone, front, provinces)
    local ordered = chain(provinces)
    zone.fronts[#zone.fronts + 1] = { enemy = front.enemy, hot = front.hot, provinces = ordered }
    for _, province in ipairs(ordered) do give(zone, province) end
end

local function warrantsDistrict(map, area, front)
    if not front.enemy or front.enemy == "REB" or not map.relations.worthy[front.enemy] then return false end
    local seen, spill = {}, 0
    for _, province in ipairs(front.provinces) do
        for edge in edges(province) do
            local other = map.supplied[tonumber(edge)]
            if other and other.holder == front.enemy and not seen[other] then
                seen[other] = true
                spill = spill + #other.provinces
            end
        end
    end
    return spill >= 8 or spill * 1000 >= #area.provinces * 250
end

local function outline(map, area, building)
    local anchors, seats, batches = script.list(), script.list(), script.list()
    local fronts = countryFronts(map, area)
    local taken = {}
    for _, front in ipairs(fronts) do
        front.members, front.faces = nil, nil
        front.own = building and warrantsDistrict(map, area, front)
        if front.own then
            anchors[#anchors + 1] = front.provinces
            for _, province in ipairs(front.provinces) do taken[province] = true end
        end
    end
    local function seat(province)
        if map.supplied[province] ~= area or taken[province] then return end
        for edge in edges(province) do
            local other = map.supplied[tonumber(edge)]
            if other and map.relations.enemies[other.holder] then return end
        end
        anchors[#anchors + 1] = { province }
        seats[#seats + 1] = province
        taken[province] = true
    end
    if building and map.actor == "GER" then
        if #anchors < 2 then seat(2613) end
        if #anchors == 1 then seat(1928) end
    elseif building and map.actor == "USA" then
        seat(3658)
        seat(4530)
    end
    if #anchors > 1 then
        local batch
        for _, province in ipairs(area.provinces) do
            if not taken[province] then
                if not batch or #batch == 96 then
                    batch = script.list()
                    batches[#batches + 1] = batch
                end
                batch[#batch + 1] = province
            end
        end
    end
    return { provinces = area.provinces, fronts = fronts, seats = seats, anchors = anchors, batches = batches }
end

local function prepare(frame)
    local result = { actor = frame.actor, mode = frame.mode, played = frame.played, held = frame.held,
        heads = frame.heads, areas = script.list(), available = false, building = false }
    local historical, prior = false, false
    for _, head in ipairs(frame.heads) do
        head.placeholder = head.origin == "startup_theatre" and head.formed == 0 and head.order == 0
        if not head.placeholder then
            historical = true
            prior = prior or head.order > 0 or #head.area > 0 or #head.gaps > 0
        end
        if #head.locations == 1 then head.site = head.locations[1] end
    end
    if not historical then return result end
    local relations = agents.agents_theatre_frontiers(frame)
    local map = relations and network(frame, relations)
    if not map then return result end
    result.available = true
    result.building = frame.mode == "build" or frame.mode == "refresh" and not prior
    result.relations = { worthy = relations.worthy, at_war = relations.at_war }
    for _, area in ipairs(map.home) do
        result.areas[#result.areas + 1] = outline(map, area, result.building)
    end
    return result
end

local function coordinate(province, rank)
    local _, across, rise = geography.squared(province, 0, true)
    return { across, rise, rank }
end

local function envelope(points)
    local first = points[1]
    local west, east, south, north = first[1], first[1], first[2], first[2]
    for index = 2, #points do
        local point = points[index]
        if point[1] < west then west = point[1] elseif point[1] > east then east = point[1] end
        if point[2] < south then south = point[2] elseif point[2] > north then north = point[2] end
    end
    local branch = { west = west, east = east, south = south, north = north, size = #points }
    if #points <= 6 or west == east and south == north then
        branch.points = points
    else
        local across = east - west >= north - south
        local axis = across and 1 or 2
        local midpoint = across and (west + east) / 2 or (south + north) / 2
        local lower, upper = {}, {}
        for _, point in ipairs(points) do
            local side = point[axis] <= midpoint and lower or upper
            side[#side + 1] = point
        end
        branch.lower, branch.upper = envelope(lower), envelope(upper)
    end
    return branch
end

local width = geography.width

local function bound(first, second)
    local across, rise = 0, 0
    if first.east < second.west then
        across = math.min(second.west - first.east, width + first.west - second.east)
    elseif second.east < first.west then
        across = math.min(first.west - second.east, width + second.west - first.east)
    end
    if first.north < second.south then rise = second.south - first.north
    elseif second.north < first.south then rise = first.south - second.north end
    return across * across + rise * rise
end

local function closest(first, second, least, rank)
    if first.points and second.points then
        for _, one in ipairs(first.points) do
            for _, other in ipairs(second.points) do
                local across, rise = math.abs(one[1] - other[1]), one[2] - other[2]
                if across * 2 > width then across = width - across end
                local squared = across * across + rise * rise
                local owner = one[3] or other[3]
                if squared < least or squared == least and rank and owner < rank then
                    least, rank = squared, owner
                end
            end
        end
        return least, rank
    end
    if first.points or not second.points and first.size < second.size then first, second = second, first end
    local near, far = first.lower, first.upper
    local before, after = bound(near, second), bound(far, second)
    if before > after then before, after, near, far = after, before, far, near end
    if before < least or rank and before == least then least, rank = closest(near, second, least, rank) end
    if after < least or rank and after == least then least, rank = closest(far, second, least, rank) end
    return least, rank
end

local function nearest(frame)
    local points, choices = {}, script.list()
    for rank, group in ipairs(frame.anchors) do
        for _, province in ipairs(group) do points[#points + 1] = coordinate(province, rank) end
    end
    local tree = envelope(points)
    for _, province in ipairs(frame.provinces) do
        local _, rank = closest(tree, envelope({ coordinate(province) }), 1000000000 / 16)
        choices[#choices + 1] = rank or 0
    end
    return choices
end

local function spread(made, placed, pending, preferred)
    local position, neighbours, rounds = {}, {}, {}
    local queue, first, last = {}, 1, 0
    for index, province in ipairs(pending) do position[province] = index end
    for _, province in ipairs(pending) do
        local rank = preferred and preferred[province]
        local adjacent = {}
        for edge in edges(province) do
            local other = tonumber(edge)
            if placed[other] then
                if not rounds[province] and (not preferred or placed[other] == rank) then
                    rounds[province] = 1
                    last = last + 1
                    queue[last] = province
                end
            elseif position[other] and (not preferred or preferred[other] == rank) then
                adjacent[#adjacent + 1] = other
            end
        end
        neighbours[province] = adjacent
    end
    while first <= last do
        local province = queue[first]
        first = first + 1
        local adjacent = neighbours[province]
        if adjacent then
            neighbours[province] = nil
            for _, other in ipairs(adjacent) do
                local deferred = position[other] < position[province]
                local round = rounds[province] + (deferred and 1 or 0)
                if not rounds[other] or round < rounds[other] then
                    rounds[other] = round
                    if deferred then
                        last = last + 1
                        queue[last] = other
                    else
                        first = first - 1
                        queue[first] = other
                    end
                end
            end
        end
    end
    local passes, remaining = {}, {}
    for _, province in ipairs(pending) do
        local round = rounds[province]
        if round then
            local pass = passes[round] or {}
            passes[round] = pass
            pass[#pass + 1] = province
        else
            remaining[#remaining + 1] = province
        end
    end
    for _, pass in ipairs(passes) do
        for _, province in ipairs(pass) do
            local rank = preferred and preferred[province]
            if not rank then
                for edge in edges(province) do
                    local other = placed[tonumber(edge)]
                    if other and (not rank or other < rank) then rank = other end
                end
            end
            placed[province] = rank
            give(made[rank], province)
        end
    end
    return remaining
end

local function layout(frame)
    local area, made, placed = frame.area, script.list(), {}
    if not frame.building then return made end
    for _, front in ipairs(area.fronts) do
        if front.own then
            local zone = district()
            zone.hot = front.hot
            attachFront(zone, front, front.provinces)
            made[#made + 1] = zone
            for _, province in ipairs(zone.provinces) do placed[province] = #made end
        end
    end
    for _, seat in ipairs(area.seats) do
        local zone = district()
        give(zone, seat)
        made[#made + 1] = zone
        placed[seat] = #made
    end
    if #made == 0 then
        made[1] = district()
        for _, province in ipairs(area.provinces) do
            give(made[1], province)
            placed[province] = 1
        end
    else
        local pending, preferred = {}, {}
        for batch, choices in ipairs(frame.choices) do
            for offset, rank in ipairs(choices) do preferred[area.batches[batch][offset]] = rank end
        end
        for _, province in ipairs(area.provinces) do
            if not placed[province] then
                pending[#pending + 1] = province
                if #made == 1 then preferred[province] = 1 end
            end
        end
        local remaining = spread(made, placed, pending, preferred)
        if #remaining > 0 then spread(made, placed, remaining) end
    end
    for _, front in ipairs(area.fronts) do
        if not front.own then
            local portions = {}
            for _, province in ipairs(front.provinces) do
                local rank = placed[province]
                if rank then
                    local part = portions[rank] or {}
                    portions[rank] = part
                    part[#part + 1] = province
                end
            end
            for rank, zone in ipairs(made) do
                if portions[rank] then
                    local part = { enemy = front.enemy, hot = front.hot and placed[front.provinces[1]] == rank }
                    attachFront(zone, part, portions[rank])
                end
            end
        end
    end
    for _, zone in ipairs(made) do zone.members = nil end
    return made
end

local function describe(map, zone)
    local areas, enemies = {}, {}
    zone.largest, zone.enemy_count, zone.enemies, zone.ends = nil, 0, enemies, {}
    for _, province in ipairs(zone.provinces) do
        local area = map.supplied[province]
        if area then areas[area] = true end
    end
    for _, area in ipairs(map.home) do
        if areas[area] and (not zone.largest or #area.provinces > #zone.largest.provinces) then zone.largest = area end
    end
    for _, front in ipairs(zone.fronts) do
        if map.relations.worthy[front.enemy] then
            if not enemies[front.enemy] then
                enemies[front.enemy] = true
                zone.enemy_count = zone.enemy_count + 1
            end
            zone.ends[front.provinces[1]] = true
            zone.ends[front.provinces[#front.provinces]] = true
        end
    end
end

local function candidate(small, other, overLimit)
    if #small.provinces < 30 or overLimit then return true end
    if small.largest ~= other.largest or small.enemy_count == 0 then return false end
    if small.enemy_count == other.enemy_count then
        local shared = 0
        for tag in pairs(small.enemies) do
            if other.enemies[tag] then shared = shared + 1 end
        end
        if shared == small.enemy_count then return true end
    end
    for province in pairs(other.ends) do
        if touch(small.ends, province) then return true end
    end
    return false
end

local function region(zone)
    if not zone.region then
        local points = {}
        for _, province in ipairs(zone.provinces) do points[#points + 1] = coordinate(province) end
        zone.region = envelope(points)
    end
    return zone.region
end

local function distance(first, second, ceiling)
    if ceiling <= 0 then return ceiling end
    local left, right = region(first), region(second)
    local threshold = math.min(100000000, ceiling * ceiling) / 16
    local least = threshold
    if bound(left, right) < threshold then least = closest(left, right, threshold) end
    return math.floor(math.sqrt(least * 16))
end

local function merge(map, made, limit)
    for _, zone in ipairs(made) do describe(map, zone) end
    while #made > 1 do
        local index = 1
        for position, zone in ipairs(made) do
            if #zone.provinces < #made[index].provinces then index = position end
        end
        local small = made[index]
        local best, least = nil, 0x540be400
        for _, other in ipairs(made) do
            if other ~= small and candidate(small, other, #made > limit) then
                local size = #small.provinces + #other.provinces
                local score = (distance(small, other, least / 1000 - size) + size) * 1000
                if score < least then best, least = other, score end
            end
        end
        if not best then return end
        for _, front in ipairs(small.fronts) do
            best.fronts[#best.fronts + 1] = front
            best.hot = best.hot or front.hot
        end
        for _, province in ipairs(small.provinces) do give(best, province) end
        local first, second = region(best), region(small)
        best.region = { lower = first, upper = second, size = first.size + second.size,
            west = math.min(first.west, second.west), east = math.max(first.east, second.east),
            north = math.max(first.north, second.north), south = math.min(first.south, second.south) }
        describe(map, best)
        table.remove(made, index)
    end
end

local function previous(frame)
    local zones, stamped, occupying = {}, {}, {}
    local function restore(provinces, head, order)
        local zone = district()
        zone.head, zone.order = head, order
        zones[#zones + 1] = zone
        for _, province in ipairs(provinces) do
            if stamped[province] or not sites[province] then return false end
            give(zone, province)
            stamped[province] = zone
        end
        return true
    end
    for position, head in ipairs(frame.heads) do
        if not head.placeholder then
            if head.order > 0 or #head.area > 0 then
                if not restore(head.area, head, head.order > 0 and head.order or position) then return nil end
                for _, province in ipairs(head.positions) do
                    if not occupying[province] then occupying[province] = zones[#zones] end
                end
            end
            for _, gap in ipairs(head.gaps) do
                if not restore(gap.provinces, nil, gap.order) then return nil end
            end
        end
    end
    table.sort(zones, function(left, right) return left.order < right.order end)
    return zones, stamped, occupying
end

local function build(frame, map, old, plans)
    local made = {}
    for _, plan in ipairs(plans) do
        for _, zone in ipairs(plan) do
            zone.members = {}
            for _, province in ipairs(zone.provinces) do zone.members[province] = true end
            made[#made + 1] = zone
        end
    end
    local limit = frame.played > 0 and map.relations.at_war and #old > 0 and #old or 100000
    merge(map, made, limit)
    for _, zone in ipairs(made) do
        for index, before in ipairs(old) do
            local shared = 0
            for _, province in ipairs(zone.provinces) do
                if before.members[province] then shared = shared + 1 end
            end
            if #before.provinces > 0 and shared * 1000 >= 500 * #before.provinces then
                zone.head = before.head
                table.remove(old, index)
                break
            end
        end
    end
    return made
end

local function place(map, zones, stamped, occupying, province)
    local area = map.supplied[province]
    if not area then return end
    local best = #area.provinces == 1 and occupying[province] or nil
    if not best then
        local counts, most = {}, 0
        for edge in edges(province) do
            local other = tonumber(edge)
            local zone = stamped[other]
            if zone and map.holders[other] == map.actor then counts[zone] = (counts[zone] or 0) + 1 end
        end
        for _, zone in ipairs(zones) do
            if (counts[zone] or 0) > most then best, most = zone, counts[zone] end
        end
    end
    if not best then
        local least = 0x4876e800
        for _, zone in ipairs(zones) do
            for _, other in ipairs(zone.provinces) do
                local squared = geography.squared(province, other)
                local separation = math.floor(math.sqrt(squared)) * 1000
                if separation < least then best, least = zone, separation end
            end
        end
    end
    if best then
        give(best, province)
        stamped[province] = best
    end
end

local function refresh(frame, map, zones, stamped, occupying)
    if frame.mode ~= "refresh_keep" then
        for _, province in ipairs(frame.held) do
            if not stamped[province] then place(map, zones, stamped, occupying, province) end
        end
    end
    for _, zone in ipairs(zones) do
        local before = zone.provinces
        zone.members, zone.provinces = {}, {}
        for _, province in ipairs(before) do
            if frame.mode == "refresh_keep" or map.holders[province] == map.actor then give(zone, province) end
        end
        for _, area in ipairs(map.home) do
            for _, front in ipairs(area.fronts) do
                local section = {}
                for _, province in ipairs(front.provinces) do
                    if zone.members[province] then section[#section + 1] = province end
                end
                if #section > 0 then
                    attachFront(zone, front, section)
                    zone.hot = zone.hot or front.hot
                end
            end
        end
    end
    return zones
end

local function record(status)
    return { status = status, order = 0, hot = false, missing = 0, gaps = script.list(),
        service = {}, area = script.list(), sectors = script.list() }
end

local function coverage(previous, assigned, missing)
    local old, current = previous.heads or {}, {}
    local changed = previous.status == "waiting" or previous.status == "ready"
    for _, head in ipairs(assigned) do
        current[head.key] = true
        if not old[head.key] then changed = true end
    end
    for key in pairs(old) do
        if not current[key] then changed = true end
    end
    local status = "stable"
    if changed then
        if missing > 0 then status = "waiting"
        elseif #assigned > 0 then status = "ready" end
    end
    return { heads = current, status = status }
end

local function publish(frame, zones, previousCoverage)
    local result, claimed, assigned, anchor = {}, {}, {}, nil
    for _, head in ipairs(frame.heads) do
        result[head.key] = record(head.placeholder and "empty_oob" or zones and "unassigned" or "unavailable")
        if not head.placeholder and not anchor then anchor = result[head.key] end
    end
    if not zones or not anchor then
        result.coverage = coverage(previousCoverage, {}, zones and #zones or 1)
        if not anchor and #frame.heads > 0 then result.coverage.awaiting_roster = true end
        return result
    end
    for _, zone in ipairs(zones) do
        if zone.head then claimed[zone.head] = true end
    end
    local missing = 0
    for order, zone in ipairs(zones) do
        if not zone.head and frame.mode ~= "refresh_keep" then
            for _, head in ipairs(frame.heads) do
                if not head.placeholder and not claimed[head] and zone.members[head.site] then
                    zone.head, claimed[head] = head, true
                    break
                end
            end
        end
        if zone.head then
            local state = result[zone.head.key]
            state.status, state.order, state.hot = "ready", order, zone.hot
            assigned[#assigned + 1] = { key = zone.head.key, area = zone.provinces }
            for _, province in ipairs(zone.provinces) do
                state.area[#state.area + 1] = tostring(province)
            end
            for _, front in ipairs(zone.fronts) do
                if front.enemy then
                    local cells = script.list()
                    for _, province in ipairs(front.provinces) do cells[#cells + 1] = tostring(province) end
                    state.sectors[#state.sectors + 1] = {
                        id = front.provinces[1], enemy = front.enemy, hot = front.hot, provinces = cells
                    }
                end
            end
        else
            local cells = script.list()
            for _, province in ipairs(zone.provinces) do cells[#cells + 1] = province end
            anchor.gaps[#anchor.gaps + 1] = {
                order = order, provinces = cells, status = "unavailable", reason = "missing_headquarters"
            }
            missing = missing + 1
        end
    end
    local controlled = frame.held
    if frame.mode == "refresh_keep" then
        controlled = {}
        for _, head in ipairs(assigned) do
            for _, province in ipairs(head.area) do controlled[#controlled + 1] = province end
        end
    end
    local service = agents.agents_service_districts({ heads = assigned, controlled = controlled })
    for key, state in pairs(result) do
        state.missing = missing
        state.service = service[key] or {}
    end
    result.coverage = coverage(previousCoverage, assigned, missing)
    return result
end

local function partition(input)
    local frame = input.frame
    if not frame.available then return publish(frame, nil, input.coverage) end
    local old, stamped, occupying = previous(frame)
    if not old then return publish(frame, nil, input.coverage) end
    local map = { actor = frame.actor, relations = frame.relations, supplied = {}, holders = {}, home = frame.areas }
    for _, area in ipairs(map.home) do
        for _, province in ipairs(area.provinces) do map.supplied[province] = area end
    end
    if frame.building then
        return publish(frame, build(frame, map, old, input.plans), input.coverage)
    end
    for _, province in ipairs(frame.held) do map.holders[province] = map.actor end
    return publish(frame, refresh(frame, map, old, stamped, occupying), input.coverage)
end

return { theatre_supply = supply, theatre_prepare = prepare, theatre_nearest = nearest,
    theatre_layout = layout, theatre_partition = partition }
