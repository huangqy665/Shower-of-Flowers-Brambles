#!lua binary64
local map = require("dillen_weather_map")
local floor = math.floor

local function mark(entries, marked)
    local result = marked or {}
    for _, entry in ipairs(entries) do result[entry] = true end
    return result
end

local function straight(first, last)
    local startX, startY = map.sites[first]:match("^(%d+) (%d+) ")
    local endX, endY = map.sites[last]:match("^(%d+) (%d+) ")
    local across = math.abs(tonumber(endX) - tonumber(startX))
    local rise = tonumber(endY) - tonumber(startY)
    across = math.min(across, map.width - across)
    return floor(math.sqrt(across * across + rise * rise))
end

local function diplomacy(frame)
    local countries, wars, friends, sharing = {}, {}, {}, {}
    local access = mark(frame.access)
    local allies = mark(frame.allies)
    local partners = mark(frame.partners, mark(frame.fellows))
    for _, peer in ipairs(frame.peers) do
        countries[peer.tag] = peer
        wars[peer.tag] = mark(peer.attackers, mark(peer.defenders))
    end
    local actor = countries[frame.actor]
    if not actor then return end
    local function enemy(first, second)
        return first and second and first ~= second and (first == "REB" or second == "REB"
            or wars[first] and wars[first][second])
    end
    for _, peer in ipairs(frame.peers) do
        local tag = peer.tag
        sharing[tag] = tag == frame.actor or allies[tag] or peer.masters[1] == frame.actor
            or actor.masters[1] == tag or actor.factions[1] and actor.factions[1] == peer.factions[1]
        friends[tag] = sharing[tag] or access[tag] or actor.masters[1] and actor.masters[1] == peer.masters[1]
            or partners[tag] and not enemy(frame.actor, tag)
    end
    return enemy, friends, sharing, access, wars[frame.actor]
end

local function routeRules(frame)
    local enemy, friends, sharing, access, opponents = diplomacy(frame)
    if not enemy then return end
    local owners, holders, supplied, occupied, seen = {}, {}, {}, {}, {}
    for _, peer in ipairs(frame.peers) do
        for _, province in ipairs(peer.owned) do owners[province] = peer.tag end
        for _, province in ipairs(peer.held) do holders[province] = peer.tag end
        mark(peer.supplied, supplied)
        mark(peer.present, occupied)
        if sharing[peer.tag] then mark(peer.present, seen) end
    end
    for _, province in ipairs(frame.rebels) do holders[province] = "REB" end
    mark(frame.rebel_supply, supplied)
    mark(frame.rebel_units, occupied)
    for _, locations in ipairs(frame.observed) do mark(locations, seen) end
    local boardable = {}
    for _, locations in ipairs(frame.boardable) do mark(locations, boardable) end
    local closed = {}
    for _, edge in ipairs(frame.crossings) do
        if edge.kind == "impassable" or enemy(frame.actor, holders[edge.through]) then
            for _, other in ipairs(edge.destinations) do
                closed[edge.origin] = closed[edge.origin] or {}
                closed[other] = closed[other] or {}
                closed[edge.origin][other], closed[other][edge.origin] = true, true
            end
        end
    end

    local function enter(province)
        local owner, holder = owners[province], holders[province]
        return not owner or enemy(frame.actor, owner) or enemy(frame.actor, holder)
            or friends[holder] or friends[owner] and not enemy(owner, holder)
    end
    local trespassing = not enter(frame.origin)
    local function stand(province)
        return boardable[province] or supplied[province] and (holders[province] == holders[frame.origin]
            or trespassing and owners[province] == owners[frame.origin] or enter(province))
    end
    if not stand(frame.destination) then return end
    local function visible(province)
        if seen[province] or sharing[holders[province]] then return true end
        for neighbor in map.sites[province]:gmatch("(%d+):%d+") do
            if sharing[holders[tonumber(neighbor)]] then return true end
        end
        return false
    end
    return function(previous, province, length)
        if closed[previous] and closed[previous][province] or not stand(province) then return end
        local holder = holders[province]
        if not enemy(frame.actor, holder) then return length end
        if not frame.enemy_ready then return end
        local through = holders[previous]
        if access[through] and opponents[holder] and not enemy(through, holder) then return end
        if occupied[province] and visible(province) then return length * 2 end
        return floor(length * 1100 / 1000)
    end
end

local function axis(frame)
    local origin, goal = frame.origin, frame.destination
    local result = { found = false, path = script.list() }
    if not map.sites[origin] or not map.sites[goal] then return result end
    local stepCost = routeRules(frame)
    if not stepCost then return result end
    local cost, estimate, previous, following = { [origin] = 0 }, {}, {}, {}
    local head = origin
    while head do
        local current = head
        head = following[current]
        if current == goal then
            local reverse = {}
            while current ~= origin do
                reverse[#reverse + 1] = current
                current = previous[current]
            end
            for index = #reverse, 1, -1 do
                local province = reverse[index]
                result.path[#result.path + 1] = { id = province, key = tostring(province) }
            end
            result.found = true
            return result
        end
        for endpoint, distance in map.sites[current]:gmatch("(%d+):%d+/(%d+)") do
            local nextProvince = tonumber(endpoint)
            if not cost[nextProvince] and map.sites[nextProvince] then
                local step = stepCost(current, nextProvince, tonumber(distance))
                if step then
                    cost[nextProvince] = cost[current] + step
                    previous[nextProvince] = current
                    estimate[nextProvince] = cost[nextProvince] + straight(nextProvince, goal) * 1250
                    local before, after = nil, head
                    while after and estimate[nextProvince] > estimate[after] do
                        before, after = after, following[after]
                    end
                    following[nextProvince] = after
                    if before then following[before] = nextProvince else head = nextProvince end
                end
            end
        end
    end
    return result
end

return { military_plan_axis = axis }
