#!lua binary64
local geometry = require("dillen_weather_map")
local floor, min, max, trunc = math.floor, math.min, math.max, math.modf

local function terrain()
    local sea = {}
    for _, id in ipairs(geometry.waters) do sea[id] = false end
    for _, id in ipairs(geometry.waters) do
        for token in geometry.sites[id]:gmatch("(%d+):") do
            if sea[tonumber(token)] ~= nil then
                sea[id] = true
                break
            end
        end
    end
    local first, links, coast = {}, {}, {}
    for id, row in ipairs(geometry.sites) do
        first[id] = #links + 1
        if sea[id] == nil then
            local offset = 1
            while true do
                local _, last, token = row:find("(%d+):", offset)
                if not last then break end
                local target = tonumber(token)
                if sea[target] == nil then
                    links[#links + 1] = target
                elseif sea[target] then
                    coast[id] = true
                end
                offset = last + 1
            end
        end
    end
    first[#geometry.sites + 1] = #links + 1
    return first, links, coast
end

local first, links, coast = terrain()

local function sectorGroups(territory, capital)
    local seeds, original, unassigned = {}, {}, script.list()
    for key, site in pairs(territory) do
        local id = tonumber(key)
        if site.area > 0 then
            seeds[#seeds + 1], original[id] = id, site.area
        else
            unassigned[#unassigned + 1] = id
        end
    end
    table.sort(seeds)
    local result, visited = script.list(), {}
    if #unassigned > 0 then
        table.sort(unassigned)
        result[1] = {id = 0, ids = unassigned}
    end
    for _, start in ipairs(seeds) do
        if not visited[start] then
            local ids, index, retained = script.list(), 1, nil
            ids[1], visited[start] = start, true
            while index <= #ids do
                local id = ids[index]
                if id == capital or original[id] == id and retained ~= capital and (not retained or id < retained) then
                    retained = id
                end
                for offset = first[id], first[id + 1] - 1 do
                    local nextId = links[offset]
                    if original[nextId] and not visited[nextId] then
                        ids[#ids + 1], visited[nextId] = nextId, true
                    end
                end
                index = index + 1
            end
            table.sort(ids)
            result[#result + 1] = {id = retained or start, ids = ids}
        end
    end
    table.sort(result, function(left, right) return left.id < right.id end)
    return result
end

local function enemy(peers, tag, other)
    if tag == other then return false end
    if tag == "REB" or other == "REB" then return true end
    local holder = peers[tag]
    return holder ~= nil and holder.enemies[other] == true
end

local function armies(m, forces)
    local occupied, defence, theirs, friends = {}, {}, {}, {}
    for tag, positions in pairs(forces) do
        local peer = m.peers[tag]
        local hostile = tag ~= m.actor and (peer and peer.enemy or enemy(m.peers, m.actor, tag))
        local friendly = tag == m.actor or peer and peer.friend
        if hostile or friendly then
            for id, force in pairs(positions) do
                if hostile and force.formations > 0 then occupied[id] = true end
                local cell = m.cells[id]
                if cell then
                    local seed, count = cell.area, force.fighting_brigades
                    if hostile then
                        defence[id] = (defence[id] or 0) + force.defence
                        if seed > 0 then theirs[seed] = (theirs[seed] or 0) + count end
                    end
                    if friendly and seed > 0 and count > 0 then
                        local support = friends[seed]
                        if not support then
                            support = {}
                            friends[seed] = support
                        end
                        support[tag] = (support[tag] or 0) + count
                    end
                end
            end
        end
    end
    m.enemiesAt = function(id) return occupied[id] == true end
    return defence, theirs, friends
end

local function borders(m, defence)
    local cells, areas, peers = m.cells, m.areas, m.peers
    local owners = {}
    for tag, peer in pairs(peers) do
        owners[tag] = {}
        peer.neighbors = {}
    end
    local function survey(id, cell, area, contacts)
        local start, finish = first[id] or 1, (first[id + 1] or 1) - 1
        if cell.naval > 0 then
            cell.coastal = coast[id] or false
            if cell.coastal then cell.adjacent = {unpack(links, start, finish)} end
            local strength = defence[id]
            cell.defence = strength and trunc(strength * (1000 + trunc((cell.fort or 0) / 5)) / 1000) or 0
        end
        local owner, holder = cell.owner, cell.tag
        local provinces, bordersByOwner = cells, owners
        local closed = m.impassable and m.impassable[id]
        local front = false
        for index = start, finish do
            local target = links[index]
            local beside = provinces[target]
            if beside then
                local other = beside.owner
                if owner ~= other and other == beside.tag then
                    local found = bordersByOwner[other]
                    if found then found[owner] = true end
                end
                local seed = beside.area
                local opposed = contacts[seed]
                if opposed == nil and areas[seed] then
                    opposed = enemy(peers, holder, beside.tag)
                    if area then
                        contacts[seed] = opposed
                        area.neighbors[#area.neighbors + 1] = seed
                        if opposed then area.hot = true end
                    end
                end
                if opposed and not (closed and closed[target]) then front = true end
            end
        end
        if cell.naval > 0 then cell.front = front and owner ~= "" and peers[holder] ~= nil end
    end
    for _, seed in ipairs(m.ordered) do
        local area = areas[seed]
        local contacts = {[seed] = false, [0] = false}
        area.neighbors, area.hot, area.group = {}, false, nil
        for _, id in ipairs(area.ids) do
            local cell = cells[id]
            if cell then survey(id, cell, area, contacts) end
        end
    end
    local unassigned = {[0] = false}
    for id, cell in pairs(cells) do
        if not areas[cell.area] then survey(id, cell, nil, unassigned) end
    end
    for _, tag in ipairs(m.countries) do
        local found = owners[tag]
        if found then
            for owner in pairs(found) do
                local peer = peers[owner]
                if peer then
                    local neighbors = peer.neighbors
                    neighbors[#neighbors + 1] = tag
                end
            end
        end
    end
    local capital = areas[peers[m.actor].home]
    m.threatened = capital and capital.hot or false
end

local function belongs(m, root, other)
    if not root or not other or root.tag == "REB" or other.tag == "REB" then return false end
    if root.tag == other.tag or root.master == other.tag or other.master == root.tag
        or root.master and root.master == other.master then return true end
    local together = root.cowar and root.cowar[other.tag] or other.cowar and other.cowar[root.tag]
        or root.tag == m.actor and other.together or other.tag == m.actor and root.together
    return together and not enemy(m.peers, root.tag, other.tag)
end

local function groups(m)
    local order = 0
    for _, seed in ipairs(m.ordered) do
        local start = m.areas[seed]
        if start.group == nil then
            local root, members, index, hot = m.peers[start.tag], {start}, 1, false
            start.group = order
            while index <= #members do
                local area = members[index]
                if area.hot then hot = true end
                for _, neighbor in ipairs(area.neighbors) do
                    local beside = m.areas[neighbor]
                    if beside.group == nil and belongs(m, root, m.peers[beside.tag]) then
                        beside.group = order
                        members[#members + 1] = beside
                    end
                end
                index = index + 1
            end
            for _, member in ipairs(members) do member.group_hot = hot end
            order = order + 1
        end
    end
end

local function supporting(peers, holder, support)
    if not support then return 0 end
    local count = 0
    for tag, brigades in pairs(support) do
        if enemy(peers, holder, tag) then count = count + brigades end
    end
    return count
end

local function enemyCount(m, area, ports, brigades, friends)
    if not brigades or brigades <= 0 then return 0 end
    local count = max(1, floor(brigades / 3))
    if #area.ids < 4 and ports == 1 then return 2 * count end
    local holder = m.peers[area.tag]
    if not holder then return count end
    local ours = supporting(m.peers, area.tag, friends[area.id])
    for _, seed in ipairs(area.neighbors) do
        if friends[seed] and enemy(m.peers, area.tag, m.areas[seed].tag) then
            ours = ours + supporting(m.peers, area.tag, friends[seed])
        end
    end
    local cut, remainder = floor(ours / 4), ours % 4
    if remainder > 2 or remainder == 2 and cut % 2 == 1 then cut = cut + 1 end
    if cut >= count then return 0 end
    local bound = holder.home == area.id and count >= 5 and 5 or 1
    return max(bound, count - cut)
end

local function loans(m)
    if not m.lent then return end
    local byHolder = {}
    for tag, units in pairs(m.lent) do
        if tag ~= m.actor then
            local byGroup = {}
            byHolder[tag] = byGroup
            for _, unit in ipairs(units) do
                local cell = m.cells[unit.location]
                local area = cell and m.areas[cell.area]
                if area and not unit.removed then
                    local list = byGroup[area.group]
                    if not list then
                        list = {}
                        byGroup[area.group] = list
                    end
                    list[#list + 1] = {supply = unit.supply}
                end
            end
        end
    end
    return byHolder
end

local function build(m, forces)
    local defence, theirs, friends = armies(m, forces)
    borders(m, defence)
    groups(m)
    local borrowed = loans(m)
    for _, seed in ipairs(m.ordered) do
        local area = m.areas[seed]
        local ports = 0
        for _, id in ipairs(area.ports) do
            local cell = m.cells[id]
            if cell and cell.owner ~= "" and cell.outlet > 0 and cell.naval > 0 then ports = ports + 1 end
        end
        area.landlocked = ports == 0
        local count = enemyCount(m, area, ports, theirs[seed], friends)
        area.uncapped, area.enemies = count, min(count, 10)
        if borrowed or area.tag == m.actor then
            local held = borrowed and borrowed[area.tag]
            area.lent = held and held[area.group] or {}
        else
            area.lent = nil
        end
    end
end

return {build = build, groups = sectorGroups}
