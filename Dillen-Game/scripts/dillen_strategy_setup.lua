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
    local changes, joins, periodic = {}, {}, {}
    for _, row in ipairs(frame.countries) do
        local previous, current = row.basis, base(row, frame.hour)
        if row.tag ~= "REB" and row.owned > 0 then
            if previous.hour and math.floor(current.hour / 24) - math.floor(previous.hour / 24) >= 10 then
                periodic[row.tag] = true
            end
            if not previous.hour or periodic[row.tag]
                or current.opponents ~= previous.opponents or current.government ~= previous.government
                or current.faction ~= previous.faction then
                changes[row.tag] = current
            end
            if previous.hour and current.faction ~= "" and current.faction ~= previous.faction then
                joins[row.tag] = true
            end
        end
    end
    return { updates = changes, joined = joins, periodic = periodic }
end

local function victory(aims, peers, controllers)
    local plans = {}
    table.sort(aims, function(left, right) return left.source_order < right.source_order end)
    for _, aim in ipairs(aims) do
        local faction = aim.faction
        local goals = plans[faction] or script.list()
        local function antagonize(tag)
            local target = peers[tag]
            if target and target.faction ~= faction then
                goals[#goals + 1] = { list = "antagonists", key = tag, weight = 200 }
            end
        end
        local function walk(key, rule)
            if type(rule) ~= "table" then return end
            if rule.controller then
                if rule.controller.faction ~= faction then return end
                local province = tonumber(key)
                if province then
                    antagonize(controllers[province])
                else
                    for _, member in ipairs(aim.area_members[key]) do antagonize(controllers[member]) end
                end
            elseif rule.faction == faction then
                antagonize(key)
            end
        end
        if aim.victory_scopes then
            for _, entry in ipairs(aim.victory_scopes) do walk(entry.scope, entry.rule) end
        else
            for _, key in ipairs(aim.victory_order) do walk(key, aim.victory_rules[key:lower()]) end
        end
        plans[faction] = goals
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
    local peers, frontier, goals, controllers = {}, {}, {}, {}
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
    local plans = victory(frame.aims, peers, controllers)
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
