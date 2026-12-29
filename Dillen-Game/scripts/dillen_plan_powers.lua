#!lua binary64
local agents = require("dillen_agents")
local sites = require("dillen_weather_map").sites
local mapDistance = require("dillen_map_distance")
local floor, min, max = math.floor, math.min, math.max

local function tags(first, second)
    local result = {}
    for _, tag in ipairs(first) do result[tag] = true end
    for _, tag in ipairs(second or {}) do result[tag] = true end
    return result
end

local function edges(id)
    return sites[id]:gmatch("(%d+):%d+")
end

local function even(value, divisor)
    local whole = floor(value / divisor)
    local twice = 2 * (value % divisor)
    if twice > divisor or twice == divisor and whole % 2 == 1 then return whole + 1 end
    return whole
end

local function young(frame, start)
    if not start then return false end
    local cycle = 0
    for _, length in ipairs(frame.days) do cycle = cycle + length end
    local day = floor(start / frame.hours) % cycle
    local month = 1
    while day >= frame.days[month] do
        day = day - frame.days[month]
        month = month + 1
    end
    local cutoff = start
    for _ = 1, floor(defines.diplomacy.NAP_UNBREAKABLE_MONTHS * 2 / 3) do
        cutoff = cutoff + frame.days[month] * frame.hours
        month = month % #frame.days + 1
    end
    return frame.now < cutoff
end

local function beaten(country)
    if country.exile then return false end
    if country.surrender[1] then return country.surrender[1] > 10 end
    if country.controlled == 0 then return true end
    local unity = floor(floor(1000 * (country.unity[1] or 1) + 0.5) / 100)
    if unity == 0 then return true end
    local owned = floor(country.total * 1000 + 0.5)
    local held = floor(country.held * 1000 + 0.5)
    local lost = owned > 0 and 1000 - min(1000, floor(held * 1000 / owned)) or 0
    return floor(lost * 1000 / unity) > 100
end

local function sameSide(first, other)
    return other.tag ~= "REB" and (first == other or first.master == other.tag
        or other.master == first.tag or first.master and first.master == other.master)
end

local function alliedArea(first, other)
    return first.tag ~= "REB" and other.tag ~= "REB"
        and (sameSide(first, other) or first.together[other.tag] and not first.enemies[other.tag])
end

local function diplomacy(frame, index)
    local tests = assert(agents.agents_theatre_frontiers(frame))
    local opposed, preparing = {}, {}
    local allies, access = tags(frame.allies), tags(frame.access)
    for _, peer in ipairs(frame.peers) do
        peer.master, peer.faction = peer.masters[1], peer.factions[1]
        peer.together = tags(peer.fellows, peer.partners)
        peer.enemies = tags(peer.attackers, peer.defenders)
        peer.enemies.REB = true
        index[peer.tag] = peer
    end
    local actor = index[frame.actor]
    for tag in pairs(tests.enemies) do
        if index[tag] and index[tag].faction then opposed[index[tag].faction] = true end
    end
    for _, target in ipairs(frame.preparing) do
        local peer = index[target.tag]
        if peer and peer.owns > 0 and not peer.exile then preparing[target.tag] = true end
    end
    for tag, peer in pairs(index) do
        local enemy = tests.enemies[tag]
        local member = sameSide(actor, peer)
        local comrade = actor.together[tag] and not enemy
        peer.hostile = not (member or comrade)
        peer.friend = member or actor.faction and actor.faction == peer.faction or allies[tag] or comrade
        peer.may_enter = peer.friend or access[tag]
        peer.worthy = tests.worthy[tag]
        peer.candidate = enemy or not peer.friend and (opposed[peer.faction] or preparing[tag])
        local threat = peer.threats[frame.actor] or 0
        if not tests.at_war then threat = threat + (frame.antagonists[tag] or 0) end
        peer.near = not (peer.friend or access[tag]) and (threat >= 100 or peer.worthy)
    end
    for _, country in ipairs(frame.neighbors) do
        local peer = index[country.tag]
        peer.capital = country.capital[1]
        peer.leader = country.leader
        peer.nap = country.nap[1] or country.incoming_nap[1]
        peer.young = young(frame, peer.nap)
        country.exile = peer.exile
        peer.halved = not peer.candidate and beaten(country)
        if peer == actor then
            local britain = index.ENG
            actor.full = not (frame.actor == "USA" and tests.at_war and britain and not britain.exile
                and britain.owns > 0 and country.total - country.held < 2)
        end
    end
    actor.prunes = frame.major or (frame.base[1] or 0) > 100
    return actor
end

local function indexMap(frame, peers)
    local cells, areas, ordered = {}, {}, {}
    for _, country in ipairs(frame.neighbors) do
        local controller = peers[country.tag]
        for key, site in pairs(country.territory) do
            local id = tonumber(key)
            cells[id] = site
            site.controller = controller
            local seed = site.area
            if seed > 0 then
                local area = areas[seed]
                if not area then
                    area = { seed = seed, holder = controller, cells = {}, ids = {}, adjacent = {}, borders = {},
                        ports = 0, levels = 0, brigades = 0, fronts = {}, scores = {} }
                    areas[seed] = area
                    ordered[#ordered + 1] = area
                end
                site.area = area
                area.cells[#area.cells + 1] = site
                area.ids[#area.ids + 1] = id
                if (frame.sealift or 0) > 0 and site.naval_raw then
                    area.bases = area.bases or {}
                    area.bases[#area.bases + 1] = id
                end
                if site.port then
                    area.ports = area.ports + 1
                    area.levels = area.levels + site.naval_raw
                end
                if controller.capital == id then controller.home = area end
            else
                site.area = nil
            end
        end
    end
    local rebel = peers.REB or {tag = "REB", near = true, candidate = true}
    for _, id in ipairs(frame.rebels) do
        if not cells[id] then cells[id] = { id = id, controller = rebel } end
    end
    for _, army in ipairs(frame.armies) do
        local owner = peers[army.tag]
        for key, stationed in pairs(army.roster) do
            local site = cells[tonumber(key)]
            if site and site.area then
                site.forces = site.forces or {}
                site.forces[army.tag] = stationed
                if army.tag == frame.actor and (frame.sealift or 0) > 0 then
                    local area = site.area
                    area.stationed = area.stationed or {}
                    area.stationed[#area.stationed + 1] = tonumber(key)
                end
                if owner.hostile then
                    site.units = (site.units or 0) + stationed.formations
                    site.strength = (site.strength or 0) + stationed.power
                end
                if owner == site.controller then
                    site.area.brigades = site.area.brigades + stationed.brigades
                end
            end
        end
    end
    table.sort(ordered, function(first, second)
        local left, right = frame.positions[first.holder.tag], frame.positions[second.holder.tag]
        if left ~= right then return left < right end
        return first.seed < second.seed
    end)
    return cells, ordered
end

local function mapBorders(cells, ordered, actor)
    for _, area in ipairs(ordered) do
        for index, province in ipairs(area.cells) do
            for edge in edges(area.ids[index]) do
                local other = cells[tonumber(edge)]
                if other and other.controller ~= province.controller then
                    if other.controller.near then province.near = true end
                    local beside = other.area
                    if beside and not area.adjacent[beside.seed] then
                        area.adjacent[beside.seed] = beside
                        area.borders[#area.borders + 1] = beside
                        if area.holder.enemies[beside.holder.tag] or area.holder.tag == "REB" then area.hot = true end
                    end
                    if other.controller == actor and other.head then
                        local order = other.head.order
                        area.scores[order] = (area.scores[order] or 0) + 1
                        if not area.best or area.scores[order] > area.scores[area.best]
                            or area.scores[order] == area.scores[area.best] and order < area.best then
                            area.best = order
                        end
                    end
                end
            end
        end
        table.sort(area.borders, function(first, second) return first.seed < second.seed end)
    end
    for _, seed in ipairs(ordered) do
        if not seed.group then
            local group = { areas = {}, size = 0 }
            local stack = { seed }
            while #stack > 0 do
                local current = table.remove(stack)
                if not current.group then
                    current.group = group
                    group.size = group.size + #current.cells
                    group.areas[#group.areas + 1] = current
                    for index = #current.borders, 1, -1 do
                        local neighbor = current.borders[index]
                        if not neighbor.group and alliedArea(seed.holder, neighbor.holder) then
                            stack[#stack + 1] = neighbor
                        end
                    end
                end
            end
        end
    end
end

local function holdValue(site, actor, peers, frame, head)
    if site.infra < 200 then return 0 end
    local worth = site.near and site.fort and 3000 * site.fort or 0
    if actor.full then
        if site.coastal and site.coastal > 0 then worth = worth + 5000 * (site.coastal + 1) end
        local naval = site.naval_raw or 0
        if naval > 0 and (actor.tag == "GER" or actor.tag == "ITA") then
            naval = 10 * naval + 30000
            if naval > 100000 then naval = 90000 + floor((naval - 100000) / 5) end
        end
        local bases = (site.air_raw or 0) + naval
        if site.area ~= site.controller.home and #site.area.cells < 15 then bases = 2 * bases end
        worth = worth + bases
        if site.strategic then worth = worth + 60000 end
    end
    if site.vp and site.vp > 0 then
        local plain = (2 * site.vp + 5) * 1000
        if site.owner == actor.tag then
            worth = worth + max(plain, floor(site.vp * 100000 / frame.owned_vp))
        elseif site.controller == actor and peers[site.owner] and not peers[site.owner].exile then
            worth = worth + plain
        end
    end
    if site.id == actor.capital then worth = worth + 100000 end
    return worth + floor((site.ic or 0) / 2) + (head.priority[site.id] or 0) * 250
end

local function deployment(areas, head, actor)
    local added, groups, focus = {}, {}, {}
    for _, area in ipairs(areas) do
        local group = area.group
        if group.size > 1 and not added[group] then
            groups[#groups + 1] = group
            added[group] = true
        end
    end
    local any = false
    for _, group in ipairs(groups) do
        local members, waiting = {}, {}
        focus[group] = members
        for _, area in ipairs(group.areas) do
            if area.holder ~= actor and not (actor.faction and area.holder.faction and actor.faction ~= area.holder.faction) then
                if area.best == head.order or not area.best and any then
                    members[#members + 1] = area
                    any = true
                elseif not area.best then
                    waiting[#waiting + 1] = area
                end
            end
        end
        if any then
            for _, later in ipairs(waiting) do members[#members + 1] = later end
        end
    end
    return focus
end

local function frontProvinces(head, cells)
    local seen, fronts = {}, {}
    for _, id in ipairs(head.area) do
        for edge in edges(id) do
            local key = tonumber(edge)
            local site = cells[key]
            if site and site.area and site.infra >= 200 and site.controller.worthy
                and not site.controller.young and not seen[key] then
                seen[key] = true
                local faces = {}
                for other in edges(key) do
                    local match = cells[tonumber(other)]
                    if match and match.area and match.infra >= 200 and not faces[match.area] then
                        faces[match.area] = true
                        local line = fronts[match.area] or {}
                        fronts[match.area] = line
                        line[#line + 1] = site
                    end
                end
            end
        end
    end
    return fronts
end

local function supporting(area, holder, peers)
    local ours = 0
    for _, site in ipairs(area.cells) do
        if site.forces then
            for tag, unit in pairs(site.forces) do
                if tag ~= holder.tag and holder.enemies[tag] and peers[tag].friend then
                    ours = ours + unit.fighting_brigades
                end
            end
        end
    end
    return ours
end

local function enemies(area, actor, peers)
    local holder, theirs = area.holder, 0
    for _, site in ipairs(area.cells) do
        if site.forces then
            for tag, unit in pairs(site.forces) do
                if tag ~= actor.tag and actor.enemies[tag] then theirs = theirs + unit.fighting_brigades end
            end
        end
    end
    if theirs == 0 then return 0 end
    local count = max(1, floor(theirs / 3))
    local bound = area == holder.home and count >= 5 and 5 or 1
    local ours = supporting(area, holder, peers)
    for _, beside in ipairs(area.borders) do
        if beside.holder ~= holder and holder.enemies[beside.holder.tag] then
            ours = ours + supporting(beside, holder, peers)
        end
    end
    local result = count - even(ours, 4)
    if #area.cells < 4 and area.ports == 1 then result = 2 * count end
    return result > 0 and min(10, max(result, bound)) or 0
end

local function frontNeed(area, fronts, actor, strict)
    local power, weights, provinces, brigades = 0, 0, 0, 0
    local any, faced = false, {}
    for _, site in ipairs(fronts[area] or {}) do
        local holder, region = site.controller, site.area
        local weight = holder.candidate and 1000 or 500
        if strict or holder.nap then weight = weight * 2 end
        if holder.halved then weight = floor(weight / 2) else any = true end
        local least = (holder.halved or site.infra <= 300) and 500 or 1000
        local score = max(least, (site.units or 0) * weight)
        local theirs = floor((site.strength or 0) * weight / 1000)
        if holder.leader and holder.home == region then
            score = score + weight
            theirs = theirs + floor(theirs * weight / 1000)
        end
        if score > 1000 and actor.home and actor.home ~= area and actor.home.adjacent[region.seed] then
            theirs = floor(theirs * 1000 / score)
            score = 1000
        end
        power = power + theirs
        weights = weights + score
        if not faced[region] then
            faced[region] = true
            provinces = provinces + #region.cells
            brigades = brigades + region.brigades
        end
    end
    return even(weights, 1000), power, provinces, brigades, any
end

local function requireArea(model, area, descendants, strict)
    local actor, head = model.actor, model.head
    if actor.enemies[area.holder.tag] then return descendants + enemies(area, actor, model.peers) end
    if actor.tag == "ITA" and area.holder.tag == "ETH" then return descendants end
    local need, power, faced, brigades, any = frontNeed(area, model.fronts, actor, strict)
    if strict == nil then model.power = model.power + power end
    if any and area.holder == actor then
        local sum = 0
        for _, province in ipairs(area.cells) do
            if province.head == head then sum = sum + holdValue(province, actor, model.peers, model.frame, head) end
        end
        local count = #area.cells
        local worth = min(floor(sum / min(40, count) / 1000), max(strict and 1 or 0, floor(count / 4)))
        if #area.borders == 0 and area ~= actor.home then
            if count < 3 then worth = min(worth, 1)
            elseif count < 15 then worth = min(worth, 2) end
        elseif worth == 0 and sum > 2000 then
            worth = 1
        end
        need = max(need, worth)
    end
    need = need + (head.assigned[area] or 0) + descendants
    if area.holder == actor and actor.home ~= area and area.hot and faced > 3 then need = need + 4 end
    if #model.frame.heads > 1 and need > 2 * brigades then need = max(1, floor(need / 2), 2 * brigades) end
    if area == actor.home and actor.prunes then
        need = strict and max(need, 3 * area.ports) or max(need, floor(area.levels / 4000), floor(area.ports / 2))
    end
    need = max(1, need)
    if area.holder ~= actor and area.holder.master ~= actor.tag and need > 1 then need = floor(need / 2) end
    local addis = model.cells[9943]
    if actor.tag == "ITA" and addis and addis.area and (area == addis.area
        or area.adjacent[addis.area.seed] and addis.controller.master == actor.tag) then need = floor(need / 3) end
    return need
end

local function landing(model, area)
    local targets, best, least = {}, 0, 1000000000
    for _, objective in ipairs(model.head.objectives) do
        local cell = model.cells[objective.province]
        if cell and cell.area == area then targets[#targets + 1] = objective.province end
    end
    for _, id in ipairs(area.bases or {}) do
        local site = model.cells[id]
        local friends, defenders, crossings = 0, 0, true
        for edge in edges(id) do
            local neighbor = model.cells[tonumber(edge)]
            if neighbor and neighbor.controller == site.controller then
                friends = friends + 1
                if not site.crossings or not site.crossings[edge] then crossings = false end
            end
        end
        for tag, troops in pairs(site.forces or {}) do
            if model.actor.enemies[tag] then defenders = defenders + troops.formations end
        end
        local level = site.naval_raw
        if defenders <= 5 and (site.port and level >= 1000 or friends * level >= 1000) then
            local distance, objective = 0, false
            for _, aim in ipairs(targets) do
                if aim == id then objective = true end
                distance = distance + floor(math.sqrt(mapDistance.squared(id, aim) or 0)) * 1000
            end
            local mean = floor(distance / max(1, #targets))
            if objective then mean = floor(mean / 10) end
            local score = mean - level - floor(friends * level / 2) - 10000 * friends + 34000 * defenders
            if crossings and friends > 0 then score = score + 1000000 end
            if score < least then least, best = score, id end
        end
    end
    return best
end

local function liftArea(model, area, wanted, index)
    local actor, ports, enemies = model.actor, script.list(), script.list()
    for _, id in ipairs(area.bases or {}) do
        local site = model.cells[id]
        if site.port and site.naval_raw >= 1000 then ports[#ports + 1] = { id = id, sea = site.outlet } end
    end
    for _, neighbor in ipairs(area.borders) do
        if actor.enemies[neighbor.holder.tag] then enemies[#enemies + 1] = neighbor.seed end
    end
    local guards = {}
    for _, id in ipairs(area.stationed or {}) do
        local required = 0
        for edge in edges(id) do
            local other = model.cells[tonumber(edge)]
            if other and other.controller.candidate then
                required = max(1, required)
                if actor.enemies[other.controller.tag] then
                    for tag, troops in pairs(other.forces or {}) do
                        if actor.enemies[tag] then required = required + troops.formations end
                    end
                end
            end
        end
        if required > 0 then guards[tostring(id)] = required end
    end
    local enemy = actor.enemies[area.holder.tag] or false
    return { id = area.seed, group = area.group.areas[1].seed, ordinal = index, size = #area.cells,
        owned = area.holder == actor, enemy = enemy, capital = area == actor.home, hot = area.hot or false,
        ports = ports, foes = enemies, guards = guards, isolated = #area.borders == 0, need = wanted,
        landing = enemy and landing(model, area) or 0 }
end

local function liftState(actor, cells)
    local rules = defines and defines.map or {}
    local function blocked(id)
        local site = cells[id]
        return site and actor.enemies[site.controller.tag] or false
    end
    return { regions = script.list(), at_war = #actor.attackers + #actor.defenders > 0,
        sealed = blocked(rules.GIBRALTAR_BLOCKER) and blocked(rules.SUEZ_BLOCKER),
        black = blocked(rules.BLACKSEA_BLOCKER) }
end

local function assessment(frame, head, actor, cells, peers)
    local land = assert(frame.land[head.key], "land measurements missing for " .. head.key)
    local areas, counted = {}, {}
    head.priority, head.assigned = {}, {}
    for _, objective in ipairs(head.objectives) do
        local site = cells[objective.province]
        if site and site.area and site.head == head then
            head.assigned[site.area] = (head.assigned[site.area] or 0) + 1
            if not head.priority[site.id] then head.priority[site.id] = objective.priority end
        end
    end
    for _, id in ipairs(head.jurisdiction) do
        local site = cells[id]
        if site and site.area and not counted[site.area] then
            areas[#areas + 1] = site.area
            counted[site.area] = true
        end
    end
    local model = { frame = frame, head = head, actor = actor, cells = cells, peers = peers,
        power = 0, fronts = frontProvinces(head, cells) }
    local focus = deployment(areas, head, actor)
    local covered = {}
    for _, group in pairs(focus) do
        for _, member in ipairs(group) do covered[tostring(member.seed)] = true end
    end
    local total = 0
    local regional = {}
    local lift = (frame.sealift or 0) > 0 and liftState(actor, cells) or nil
    for _, area in ipairs(areas) do
        local descendants = 0
        local members = focus[area.group]
        if members and not members.relaxed and not actor.enemies[area.holder.tag]
            and not (actor.tag == "ITA" and area.holder.tag == "ETH") then
            for index = #members, 1, -1 do descendants = requireArea(model, members[index], descendants) end
            members.relaxed = descendants
            if lift then
                local strict = 0
                for index = #members, 1, -1 do strict = requireArea(model, members[index], strict, true) end
                members.strict = strict
            end
        end
        local need = requireArea(model, area, descendants)
        total = total + need
        regional[tostring(area.seed)] = need
        if lift then
            local relaxed = lift.at_war and not area.hot
            local shared = members and (relaxed and members.relaxed or members.strict) or 0
            local wanted = relaxed and shared == descendants and need or requireArea(model, area, shared, not relaxed)
            if relaxed and area == actor.home then wanted = floor(wanted / 2) end
            local index = #lift.regions + 1
            lift.regions[index] = liftArea(model, area, wanted, index)
        end
    end
    if lift then
        for _, seed in ipairs(actor.stationed) do
            if not counted[seed] then
                local extra = liftArea(model, seed, 0, #lift.regions + 1)
                extra.external = true
                lift.regions[#lift.regions + 1] = extra
            end
        end
    end
    return {
        our_power = land.our_power, their_power = model.power, focus = covered,
        land_brigades = land.land_brigades, division_count = land.division_count, division_need = total,
        regional_need = regional, lift = lift,
        publish = floor(land.our_power / 1000) ~= floor(head.ours / 1000)
            or floor(model.power / 1000) ~= floor(head.theirs / 1000)
    }
end

local function connectedHeads(heads, actor, cells, peers, results)
    if #heads < 2 then return end
    local function mayEnter(site)
        if not site then return false end
        local owner, holder = peers[site.owner], site.controller
        return site.owner == "" or actor.enemies[site.owner] or actor.enemies[holder.tag]
            or holder.may_enter or owner and owner.may_enter and not owner.enemies[holder.tag]
    end
    local routes = {}
    local function joined(origin)
        if routes[origin] then return routes[origin] end
        local queue, index, seen = {origin}, 1, {[origin] = true}
        while index <= #queue do
            local here = queue[index]
            index = index + 1
            for _, beside in ipairs(here.borders) do
                if not seen[beside] and not actor.enemies[beside.holder.tag]
                    and mayEnter(cells[beside.seed]) then
                    seen[beside] = true
                    queue[#queue + 1] = beside
                end
            end
        end
        routes[origin] = seen
        return seen
    end
    for _, head in ipairs(heads) do
        local links, adjacent = {}, {}
        local site = cells[head.seat]
        if site and head.parts > 0 then
            local exit = not mayEnter(site)
            for edge in edges(head.seat) do
                local neighbor = tonumber(edge)
                adjacent[neighbor] = true
                if mayEnter(cells[neighbor]) then exit = true end
            end
            for _, target in ipairs(heads) do
                local other = cells[target.seat]
                if other and head ~= target and not actor.enemies[other.controller.tag] then
                    local start, finish = site.area, other.area
                    if adjacent[target.seat] or start and finish and (start == finish
                        or exit and (start.adjacent[finish.seed] or joined(start)[finish])) then
                        links[target.key] = true
                    end
                end
            end
        end
        results[head.key].land_routes = links
    end
end

local function planPowers(frame)
    local peers, results = {}, {}
    local actor = diplomacy(frame, peers)
    local cells, areas = indexMap(frame, peers)
    for _, head in ipairs(frame.heads) do
        for _, id in ipairs(head.jurisdiction) do
            if cells[id] then cells[id].head, cells[id].id = head, id end
        end
    end
    mapBorders(cells, areas, actor)
    if (frame.sealift or 0) > 0 then
        actor.stationed = {}
        for _, area in ipairs(areas) do
            if area.stationed then actor.stationed[#actor.stationed + 1] = area end
        end
    end
    for _, head in ipairs(frame.heads) do
        results[head.key] = assessment(frame, head, actor, cells, peers)
    end
    connectedHeads(frame.heads, actor, cells, peers, results)
    return results
end

local function priorities(peers)
    for _, peer in pairs(peers) do
        peer.priority = {}
        if peer.faction and (#peer.attackers > 0 or #peer.defenders > 0) then
            for _, request in ipairs(peer.asked) do
                local asker = peers[request.tag]
                if asker and asker ~= peer and asker.faction == peer.faction
                    and (#asker.attackers > 0 or #asker.defenders > 0) then
                    peer.priority[request.area] = true
                end
            end
        end
    end
end

local function mayOperate(country, holder, area, player, borders)
    if not alliedArea(country, holder) then return false end
    if country.exile or holder.tag ~= player then return true end
    if not country.ai then return false end
    if country.priority[area] then return true end
    for _, cell in ipairs(borders[1] or {}) do
        if cell.area == area then
            for _, beside in ipairs(cell.adjacent) do
                if country.priority[beside.area] and country.enemies[beside.holders[1]] then return true end
            end
        end
    end
    return false
end

local function undeclared(frame, holder, site)
    for _, conflict in ipairs(frame.undeclared) do
        if conflict.attacker == holder.tag and conflict.defender == frame.actor
            or conflict.defender == holder.tag and conflict.attacker == frame.actor then
            for _, key in ipairs(site.regions) do
                if conflict.region == key then return true end
            end
        end
    end
    return false
end

local function expeditionTarget(frame, actor, peers, head, unit, held)
    local site = unit.locations[1]
    local holder = site and peers[site.holders[1]]
    if not holder then return end
    local owner = peers[unit.lender]
    local destination = unit.bound[1]
    if not destination and unit.order ~= "none" and unit.order ~= "tactical_move" then
        destination = unit.targets[1]
    end
    if owner and not owner.exile then
        if destination or owner == actor or owner.tag == frame.player then return end
        if unit.order ~= "none" and unit.order ~= "tactical_move" and unit.order ~= "support_attack"
            and unit.order ~= "carrier_protection" then return end
        if not mayOperate(owner, holder, site.area, frame.player, frame.borders) then return owner.tag end
        return
    end
    if holder == actor or held[destination] or holder.enemies[actor.tag] or undeclared(frame, holder, site)
        or holder.faction ~= actor.faction or unit.children > 0 or unit.kind == "theatre"
        or not mayOperate(actor, holder, site.area, frame.player, frame.borders)
        or holder.tag == frame.player and not actor.priority[site.area]
        or head.focus[tostring(site.area)] then return end
    return holder.tag
end

local function planExpeditions(frame)
    local orders, heads, peers = {}, {}, {}
    if frame.player == frame.actor then return orders end
    for _, head in ipairs(frame.heads) do heads[head.key] = head end
    for _, peer in ipairs(frame.peers) do
        peer.master, peer.faction = peer.masters[1], peer.factions[1]
        peer.together = tags(peer.fellows, peer.partners)
        peer.enemies = tags(peer.attackers, peer.defenders)
        peer.enemies.REB = true
        peers[peer.tag] = peer
    end
    priorities(peers)
    local actor, held = peers[frame.actor], tags(frame.held)
    if not actor.ai or actor.tag == "REB" then return orders end
    for _, unit in ipairs(frame.units) do
        local head = heads[unit.command[1]] or heads[(unit.carried[1] or {})[1]]
        if head then
            local recipient = expeditionTarget(frame, actor, peers, head, unit, held)
            if recipient then orders[unit.key] = recipient end
        end
    end
    return orders
end

local function recallMap(frame)
    local peers, sitesById, areas = {}, {}, {}
    for _, peer in ipairs(frame.peers) do
        peer.master, peer.faction = peer.masters[1], peer.factions[1]
        peer.together = tags(peer.fellows, peer.partners)
        peer.enemies = tags(peer.attackers, peer.defenders)
        peer.enemies.REB = true
        peers[peer.tag] = peer
    end
    priorities(peers)
    local actor = peers[frame.actor]
    for _, peer in ipairs(frame.peers) do
        peer.controlled = actor == peer
        peer.friend = alliedArea(actor, peer)
        for _, province in ipairs(peer.land) do
            if province.area > 0 then
                local area = areas[province.area]
                if not area then
                    area = { holder = peer, sites = {}, neighbors = {}, hot = false }
                    areas[province.area] = area
                end
                area.sites[#area.sites + 1] = province
                sitesById[province.id] = area
            end
        end
    end
    local closed = {}
    for _, edge in ipairs(frame.impassable) do
        for _, other in ipairs(edge.destinations) do
            closed[edge.origin] = closed[edge.origin] or {}
            closed[other] = closed[other] or {}
            closed[edge.origin][other], closed[other][edge.origin] = true, true
        end
    end
    local function survey(area)
        if area.surveyed then return end
        area.surveyed = true
        for _, province in ipairs(area.sites) do
            for edge in edges(province.id) do
                local id = tonumber(edge)
                local neighbor = sitesById[id]
                if neighbor and neighbor ~= area and not (closed[province.id] and closed[province.id][id]) then
                    area.neighbors[neighbor] = true
                    if area.holder.enemies[neighbor.holder.tag] then area.hot = true end
                end
            end
        end
    end
    local wars = {}
    for _, side in ipairs({frame.attacking, frame.defending}) do
        for _, war in ipairs(side) do
            for _, opponent in ipairs(war.opponents) do
                if wars[opponent] == nil then wars[opponent] = war.leaders[1] ~= frame.player end
            end
        end
    end
    local function accepts(area)
        if not area then return false end
        if area.accepts ~= nil then return area.accepts end
        local holder = area.holder
        if holder == actor or actor.enemies[holder.tag] then return true end
        if not holder.friend then return false end
        survey(area)
        local seed = area.sites[1].area
        local focus = actor.priority[seed]
        local border = false
        for adjacent in pairs(area.neighbors) do
            local enemy = adjacent.holder.tag
            if actor.enemies[enemy] and actor.priority[adjacent.sites[1].area] then focus = true end
            if #adjacent.sites > 5 and wars[enemy] then border = true end
        end
        area.accepts = not not (actor.exile or focus or holder.tag ~= frame.player and (border
            or holder.master == actor.tag or actor.faction and actor.leader and actor.faction == holder.faction))
        return area.accepts
    end
    return actor, sitesById, accepts, survey
end

local function recallDistance(first, second)
    local squared = mapDistance.squared(first, second)
    if squared then return floor(math.sqrt(squared)) end
end

local function recallRoutes(frame)
    local review = { parties = script.list(), areas = {}, domestic = {} }
    for _, batch in ipairs(frame.batches) do
        if batch.review then
            review = batch.review
        else
            review.parties[#review.parties + 1] = { location = batch.origin, orders = batch.orders }
        end
    end
    if #review.parties == 0 then return review end
    local peers, owners, allowed, blocked = {}, {}, {}, {}
    local pass, partners = tags(frame.access, frame.allies), tags(frame.fellows, frame.partners)
    for _, peer in ipairs(frame.peers) do
        peer.enemies = tags(peer.attackers, peer.defenders)
        peers[peer.tag] = peer
    end
    local actor = peers[frame.actor]
    local masters, factions = tags(actor.masters), tags(actor.factions)
    for _, peer in ipairs(frame.peers) do
        peer.open = peer == actor or pass[peer.tag] or masters[peer.tag]
            or partners[peer.tag] and not actor.enemies[peer.tag]
        for _, tag in ipairs(peer.masters) do
            if tag == actor.tag or masters[tag] then peer.open = true end
        end
        for _, faction in ipairs(peer.factions) do
            if factions[faction] then peer.open = true end
        end
        if peer.open then
            for _, id in ipairs(peer.owned) do owners[id] = peer end
        end
        if actor.enemies[peer.tag] then
            for _, id in ipairs(peer.land) do blocked[id] = true end
        end
    end
    for _, peer in ipairs(frame.peers) do
        if peer.open and not actor.enemies[peer.tag] then
            for _, id in ipairs(peer.land) do
                local owner = owners[id]
                if owner and not owner.enemies[peer.tag] then allowed[id] = true end
            end
        end
    end
    for _, locations in ipairs(frame.blockades) do
        for _, id in ipairs(locations) do blocked[id] = true end
    end
    local closed = {}
    for _, edge in ipairs(frame.crossings) do
        if blocked[edge.through] then
            for _, other in ipairs(edge.destinations) do
                closed[edge.origin] = closed[edge.origin] or {}
                closed[other] = closed[other] or {}
                closed[edge.origin][other], closed[other][edge.origin] = true, true
            end
        end
    end
    local wanted = {}
    local function include(candidates)
        for _, group in pairs(candidates) do
            for _, id in ipairs(group) do wanted[id] = true end
        end
    end
    include(review.domestic)
    for _, candidates in pairs(review.areas) do include(candidates) end
    for _, party in ipairs(review.parties) do
        wanted[party.location] = true
        if party.capital then wanted[party.capital] = true end
        if party.orders then
            for _, order in pairs(party.orders) do
                if order.target then wanted[tonumber(order.target)] = true end
            end
        end
    end
    local function components(excluded)
        local labels = {}
        local function visit(start)
            local label = start
            local stack = { start }
            labels[start] = label
            while #stack > 0 do
                local here = stack[#stack]
                stack[#stack] = nil
                local barriers = closed[here]
                for edge in edges(here) do
                    local nextId = tonumber(edge)
                    if allowed[nextId] and not labels[nextId] and not excluded[nextId]
                        and not (barriers and barriers[nextId]) then
                        labels[nextId] = label
                        stack[#stack + 1] = nextId
                    end
                end
            end
        end
        for _, party in ipairs(review.parties) do
            local start = party.location
            if allowed[start] and excluded[start] then
                party.exits = {}
                for edge in edges(start) do
                    local id = tonumber(edge)
                    if allowed[id] and not excluded[id] and not (closed[start] and closed[start][id]) then
                        if not labels[id] then visit(id) end
                        party.exits[tostring(labels[id])] = true
                    end
                end
            elseif allowed[start] and not labels[start] then
                visit(start)
            end
        end
        local result = {}
        for id in pairs(wanted) do result[tostring(id)] = labels[id] end
        return result, labels
    end
    local routes, reached = components({})
    review.routes = routes
    local excluded = tags(frame.rebels)
    for _, locations in ipairs(frame.battles) do
        for _, id in ipairs(locations) do excluded[id] = true end
    end
    for id in pairs(excluded) do
        if reached[id] then
            review.safe = components(excluded)
            break
        end
    end
    return review
end

local function recallCandidates(start, survey)
    local result = { preferred = script.list(), other = script.list(), ports = script.list() }
    survey(start)
    for area in pairs(start.neighbors) do
        if area.holder.friend then
            survey(area)
            if not area.hot then
                local group = area.holder.controlled and result.preferred or result.other
                for _, province in ipairs(area.sites) do group[#group + 1] = province.id end
            end
        end
    end
    for _, site in ipairs(start.sites) do
        if site.port >= 1 then result.ports[#result.ports + 1] = site.id end
    end
    return result
end

local function recallTarget(start, domestic, candidates, division, capital, reachable)
    local best, score
    local function consider(group, weight, bonus)
        for _, site in ipairs(group) do
            local distance = reachable(site) and recallDistance(start, site)
            if distance then
                local value = distance * weight - bonus
                if not score or value < score or value == score and site < best then
                    best, score = site, value
                end
            end
        end
    end
    consider(domestic.preferred, 1, 0)
    consider(domestic.other, 4, 0)
    if not best then
        consider(candidates.preferred, 1, 10000)
        consider(candidates.other, 1, 0)
    end
    if not best and division then consider(candidates.ports, 1, 0) end
    if best then return best end
    if capital and reachable(capital) then return capital end
end

local function recallAction(unit, target, atWar)
    if unit.location == target then
        if unit.bound[1] or unit.targets[1] then return "halt" end
        return nil
    end
    for edge in edges(unit.location) do if tonumber(edge) == target then return "move" end end
    local slowest
    for _, part in ipairs(unit.parts) do
        if #part.speeds ~= 1 then return nil end
        local speed = floor(part.speeds[1] * 1000 + 0.5)
        slowest = min(slowest or speed, speed)
    end
    local distance = recallDistance(unit.location, target)
    if not distance or not slowest then return nil end
    if distance * 1000 >= floor(slowest / 4) * (atWar and 200 or 600) then return "strategic_redeployment" end
    return "move"
end

local function planRecallReview(frame)
    local result = { parties = script.list(), areas = {} }
    if frame.player == frame.actor or frame.actor == "REB" or #frame.units == 0 then return result end
    local actor, at, accepts, survey = recallMap(frame)
    local parties = {}
    if not actor.ai then return result end
    local home = at[frame.capital[1]]
    local domestic = { preferred = script.list(), other = script.list() }
    result.domestic = domestic
    for _, site in ipairs(actor.land) do
        if at[site.id] then
            local group = at[site.id] == home and domestic.preferred or domestic.other
            group[#group + 1] = site.id
        end
    end
    for _, unit in ipairs(frame.units) do
        local start, bound = at[unit.location], unit.bound[1] or unit.targets[1]
        if start and not accepts(start) and not (bound and accepts(at[bound])) then
            local key = unit.kind == "division" and unit.location or -unit.location
            if not parties[key] then
                local area = tostring(start.sites[1].area)
                if not result.areas[area] then
                    result.areas[area] = recallCandidates(start, survey)
                end
                local party = { area = area, location = unit.location, division = key > 0, capital = frame.capital[1],
                    atWar = #frame.attacking + #frame.defending > 0, withoutLand = #actor.land == 0, units = script.list() }
                parties[key] = party
                result.parties[#result.parties + 1] = party
            end
            local units = parties[key].units
            units[#units + 1] = unit
        end
    end
    return result
end

local function planRecall(frame)
    local orders, party, review = {}, frame.party, frame.review
    local start = tostring(party.location)
    local function reachable(site, strategic)
        local labels = strategic and review.safe or review.routes
        if site == party.location then return true end
        local label = labels[tostring(site)]
        if strategic and party.exits then return label and party.exits[tostring(label)] end
        return label and labels[start] == label
    end
    if party.orders then
        for key, order in pairs(party.orders) do
            if order.action == "halt" or order.action == "disband"
                or reachable(tonumber(order.target), order.action == "strategic_redeployment") then
                orders[key] = order
            end
        end
        return orders
    end
    local candidates = review.areas[party.area]
    local destination = recallTarget(party.location, review.domestic, candidates, party.division, party.capital, reachable)
    local withoutRefuge = not party.capital and party.withoutLand and #candidates.preferred == 0
        and #candidates.other == 0 and (not party.division or #candidates.ports == 0)
    for _, unit in ipairs(party.units) do
        if not destination and withoutRefuge then
            orders[unit.key] = { action = "disband" }
        elseif destination then
            local bound = unit.bound[1] or unit.targets[1]
            local action = recallAction(unit, destination, party.atWar)
            if action and (action == "halt" or bound ~= destination)
                and (action ~= "strategic_redeployment" or reachable(destination, true)) then
                orders[unit.key] = { action = action, target = tostring(destination) }
            end
        end
    end
    return orders
end

return { plan_powers = planPowers, plan_expeditions = planExpeditions, plan_recall_review = planRecallReview,
    recall_routes = recallRoutes, plan_recall = planRecall }
