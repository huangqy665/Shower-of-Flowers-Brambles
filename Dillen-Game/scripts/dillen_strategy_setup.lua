#!lua binary64
local function include(set, list)
    for _, tag in ipairs(list) do set[tag] = true end
end

local function enemies(row)
    local set, ordered = {}, script.list()
    include(set, row.attackers)
    include(set, row.defenders)
    for tag in pairs(set) do ordered[#ordered + 1] = tag end
    table.sort(ordered)
    return ordered
end

local function base(row, hour)
    return {
        hour = hour, faction = row.factions[1] or "", government = row.governments[1] or "",
        opponents = table.concat(enemies(row), " ")
    }
end

local function revisions(frame)
    local changes, joins = {}, {}
    for _, row in ipairs(frame.countries) do
        local previous, current = row.basis, base(row, frame.hour)
        if row.tag ~= "REB" and row.owned > 0 then
            if not previous.hour or math.floor(current.hour / 24) - math.floor(previous.hour / 24) >= 10
                or current.opponents ~= previous.opponents or current.government ~= previous.government
                or current.faction ~= previous.faction then
                changes[row.tag] = current
            end
            if previous.hour and current.faction ~= "" and current.faction ~= previous.faction then
                joins[row.tag] = true
            end
        end
    end
    return { updates = changes, joined = joins }
end

local function victory(frame, peers, controllers, owners)
    local chosen, plans = {}, {}
    table.sort(frame.aims, function(left, right) return left.position < right.position end)
    for _, aim in ipairs(frame.aims) do
        local faction = aim.faction
        local count = chosen[faction] or 0
        if aim.primary and count < defines.country.NUMBER_OF_VICTORY_CONDITIONS then
            local goals = plans[faction] or script.list()
            local function province(id)
                local holder = peers[controllers[id]]
                if holder and holder.faction ~= faction and owners[id] then
                    goals[#goals + 1] = { list = "conquer", key = tostring(id), owner = owners[id], weight = 200 }
                end
            end
            for _, id in ipairs(aim.controllers) do province(id) end
            for _, area in ipairs(aim.areas) do
                for _, id in ipairs(area) do province(id) end
            end
            for _, tag in ipairs(aim.countries) do
                if peers[tag] and peers[tag].faction ~= faction then
                    goals[#goals + 1] = { list = "antagonists", key = tag, weight = 200 }
                end
            end
            plans[faction], chosen[faction] = goals, count + 1
        end
    end
    return plans
end

local democratic = { social_conservative = true, market_liberal = true, social_democrat = true }
local function exceptions(row, targets, goals)
    local result = script.list()
    if row.faction ~= "allies" then return result end
    for _, target in pairs(targets) do
        local tag = target.tag
        if target.owned > 0 and tag ~= "VIC" and democratic[target.ideology] and tag ~= row.tag then
            local contests = goals[tag] or {}
            local conquer = not target.exiled and not (contests.vichy_war_goal or contests.china_war_goal
                or (contests.puppet and contests.puppet[row.tag]))
            local puppet = row.overlord == "" and not (contests.vichy_war_goal or (contests.conquer and contests.conquer[row.tag]))
            local special = (row.tag == "GER" and (tag == "FRA" or tag == "SOV"))
                or (row.tag == "JAP" and (tag == "CHI" or tag == "USA"))
            if not (conquer or puppet or special) then result[#result + 1] = tag end
        end
    end
    table.sort(result)
    return result
end

local function prepare(frame)
    local peers, frontier, goals, controllers, owners = {}, {}, {}, {}, {}
    local adjacent = {}
    for _, block in pairs(frame.frontier) do
        for tag, data in pairs(block) do frontier[tag] = data end
    end
    for _, war in ipairs(frame.wars) do
        for _, collection in ipairs({ war.historical, war.added }) do
            for _, goal in ipairs(collection) do
                local target = goals[goal.receiver] or {}
                local conflicts = target[goal.kind] or {}
                conflicts[goal.actor] = true
                target[goal.kind], goals[goal.receiver] = conflicts, target
            end
        end
    end
    for _, row in ipairs(frame.countries) do
        local tag, border = row.tag, frontier[row.tag]
        for _, id in ipairs(row.owned) do owners[id] = tag end
        for _, id in ipairs(row.controlled) do controllers[id] = tag end
        local faction = row.factions[1] or ""
        local government = row.governments[1] or ""
        local party = row.parties[1] or row.heads[1] or {}
        if frame.revisions.joined[tag] then
            include(adjacent, border.neighbours)
        end
        border.tag, border.position = tag, frame.positions[tag]
        border.capital, border.owned, border.regiments = row.capital, #row.owned, row.regiments
        border.exiled, border.enabled, border.previous = row.exiled, row.production > 0, row.previous
        border.group, border.ideology = party.group or "", party.name or ""
        border.accepted = frame.governments[government] or script.list()
        border.overlord, border.leader = row.overlords[1] or "", row.leader
        border.faction, border.faction_group = faction, frame.factions[faction] or ""
        border.allies, border.enemies, border.historical = row.allies, enemies(row), script.list()
        peers[tag] = border
    end
    local plans = victory(frame, peers, controllers, owners)
    local roster, actors, groups = script.list(), {}, {}
    for _, row in ipairs(frame.countries) do
        local country = peers[row.tag]
        if country.owned > 0 and country.tag ~= "REB" then
            country.basis = frame.revisions.updates[row.tag] or (adjacent[row.tag] and base(row, frame.hour))
            country.review = country.basis ~= nil
            if country.review then actors[#actors + 1] = country end
            country.exceptions = exceptions(country, peers, goals)
            roster[#roster + 1] = country
        else
            roster[#roster + 1] = { tag = country.tag, owned = 0, overlord = country.overlord }
        end
    end
    table.sort(actors, function(left, right) return left.position < right.position end)
    for index, row in ipairs(actors) do
        local batch = tostring(math.floor((index - 1) / 4))
        local tags = groups[batch] or script.list()
        tags[#tags + 1], groups[batch] = row.tag, tags
    end
    return { countries = roster, groups = groups, walks = plans }
end

return { strategy_revisions = revisions, strategy_prepare = prepare }
