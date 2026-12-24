#!lua binary64
local function as_set(tags)
    local members = {}
    for _, tag in ipairs(tags) do members[tag] = true end
    return members
end

local function thousandths(points)
    if points < 0 then return math.ceil(points * 1000 - 0.5) end
    return math.floor(points * 1000 + 0.5)
end

local function opening_countries(frame)
    for _, country in ipairs(frame.countries) do
        country.present = country.tag ~= "REB" and country.owns > 0
        country.at_war = next(country.opponents) ~= nil
        country.camp = country.factions[1] or ""
        country.government = country.governments[1]
    end
end

local function non_historical(holder, other, origin)
    if not other.present then return 25 end
    local tag = other.tag
    local points = holder.camp == other.camp and 75 or 0
    if holder.allies[tag] then
        points = points + (holder.at_war and other.at_war and 200 or 125)
    end
    if holder.opponents[tag] then
        points = points - 200
    elseif holder.last_war[tag] and holder.last_war[tag] + 2400 > origin then
        points = points - 100
    end
    if holder.government and holder.government == other.government then points = points + 10 end
    return points
end

local function opening_relations(frame)
    opening_countries(frame)
    local matrix = {}
    for _, holder in ipairs(frame.countries) do
        local row = {}
        matrix[holder.tag] = row
        if holder.present then
            for _, other in ipairs(frame.countries) do
                local points = non_historical(holder, other, frame.origin)
                row[other.tag] = math.max(-200, math.min(200, points)) * 1000
            end
        end
        for tag, value in pairs(holder.history) do row[tag] = thousandths(value) end
    end
    return matrix
end

local function opening_presence(frame)
    opening_countries(frame)
    local holder
    for _, row in ipairs(frame.countries) do
        if row.tag == frame.observer then holder = row break end
    end
    assert(holder and holder.present)
    local placement = frame.placement
    local neighbours = as_set(frame.neighbours)
    local continent = holder.continents[1]
    local divisor = frame.major and 1 or 2
    placement.opening_score_divisor = divisor
    placement.foreign_by_tag = {}
    for _, other in ipairs(frame.countries) do
        if other.present then
            local tag = other.tag
            local relation = non_historical(holder, other, frame.origin)
            local score = relation < -100 and 2 or relation < 0 and 1 or 0
            if neighbours[tag] then score = score + 1 end
            if continent and continent ~= "" and continent == other.continents[1] then score = score + 1 end
            if holder.camp ~= "" and other.camp ~= "" and holder.camp ~= other.camp then score = score + 2 end
            if holder.ideology[1] ~= other.ideology[1] then score = score + 1 end
            if holder.opponents[tag] then score = score + 2 end
            if holder.allies[tag] then score = score - 2 end
            if holder == other then score = score + 3 end
            local level = math.min(10, math.floor(math.max(0, score) / divisor)) * 1000
            if holder == other then
                placement.home_level_milli = level
            else
                placement.foreign_by_tag[tag] = {
                    level_milli = level, priority = placement.foreign_priority,
                    weights = frame.weights, covert_ops_milli = frame.covert_ops_milli
                }
            end
        end
    end
    return placement
end

local function change(holder, other, current)
    local puppet = holder.bonds[other.tag]
    local drift = puppet and 250 or 0
    if holder.enemies[other.tag] then drift = drift - 100 end
    if holder.neighbours[other.tag] and not holder.at_war and not other.at_war then
        drift = drift + 50
    end
    if holder.guarantees[other.tag] then drift = drift + 80 end
    if holder.access[other.tag] then drift = drift + 25 end
    if current > 100000 and drift > 0 then drift = 0 end
    if puppet and not holder.played and not other.played then
        drift = math.max(drift + 2000, 2000)
    end
    local half = drift < 0 and math.ceil(drift / 2) or math.floor(drift / 2)
    return math.max(-200000, math.min(200000, current + half))
end

local function monthly_relations(frame)
    if not frame.player or frame.player == "---" then return {} end
    local countries, ordered, targets = {}, {}, {}
    for _, row in ipairs(frame.countries) do
        local position = frame.positions[row.tag]
        if position and row.tag ~= "---" then
            local enemies = as_set(row.attackers)
            for _, tag in ipairs(row.defenders) do enemies[tag] = true end
            countries[row.tag] = {
                tag = row.tag, position = position, owns = row.provinces > 0,
                played = row.tag == frame.player, enemies = enemies,
                at_war = #row.attackers > 0 or #row.defenders > 0,
                neighbours = as_set(row.neighbours), bonds = as_set(row.bonds),
                guarantees = as_set(row.guarantees), access = as_set(row.access),
                views = {}, points = row.points
            }
            ordered[#ordered + 1] = countries[row.tag]
        end
    end
    table.sort(ordered, function(left, right) return left.position < right.position end)
    for _, country in ipairs(ordered) do
        if country.owns then targets[#targets + 1] = country end
    end
    for key, view in pairs(frame.standings) do
        local holder, other = countries[view.sender], countries[view.receiver]
        if holder and other and type(view.points) == "number" then
            assert(holder.views[other.tag] == nil, "ambiguous diplomatic direction")
            holder.views[other.tag] = key
            holder.points[other.tag] = thousandths(view.points)
        end
    end
    for _, holder in ipairs(ordered) do
        for _, other in ipairs(targets) do
            local result = change(holder, other, holder.points[other.tag] or 0)
            holder.points[other.tag], other.points[holder.tag] = result, result
        end
    end
    local changes = { rows = {} }
    for _, holder in ipairs(ordered) do
        for tag, key in pairs(holder.views) do
            local result = holder.points[tag]
            if result ~= thousandths(frame.standings[key].points) then changes[key] = result end
            holder.points[tag] = nil
        end
        changes.rows[holder.tag] = holder.points
    end
    return changes
end

return { opening_relations = opening_relations, opening_presence = opening_presence, monthly_relations = monthly_relations }
