local function asSet(values)
    local membership = {}
    for _, value in ipairs(values) do membership[value] = true end
    return membership
end

local function thousandths(value)
    if value < 0 then return -math.floor(-value * 1000 + 0.5) end
    return math.floor(value * 1000 + 0.5)
end

local function square(value)
    return math.floor(value * value / 1000)
end

local function aligned(position, corner)
    if not corner or not position.x or not position.y then return false end
    local horizontal = thousandths(corner.x) - thousandths(position.x)
    local vertical = thousandths(corner.y) - thousandths(position.y)
    return square(horizontal) + square(vertical) < square(thousandths(defines.alignment.FACTION_STRAT_BONUS_DIST))
end

local function access(receiver, holder, corners)
    if receiver == holder then return true end
    if receiver.enemies[holder.tag] or not receiver.camp then return false end
    if receiver.camp == holder.camp then
        if receiver.major == 0 then
            if receiver.basic < 0 then return nil, "missing_basic_ic_for_same_faction_access" end
            if receiver.basic <= 100 then return false end
        end
    elseif not receiver.leads or not receiver.at_war or not aligned(holder.position, corners[receiver.camp]) then
        return false
    end
    if receiver.continent and receiver.continent ~= "" and receiver.continent == holder.continent then return true end
    for coast in pairs(receiver.coasts) do
        if holder.coasts[coast] then return true end
    end
    return false
end

local function strategic_resources(frame)
    local coasts, countries, corners = {}, {}, {}
    for _, region in ipairs(frame.regions) do coasts[region] = true end
    for _, group in ipairs(frame.groups) do corners[group.tag] = group.position end
    for _, country in ipairs(frame.countries) do
        countries[country.tag] = country
        country.camp = country.factions[1]
        country.continent = country.continents[1]
        country.enemies = asSet(country.attackers)
        for _, tag in ipairs(country.defenders) do country.enemies[tag] = true end
        country.coasts = {}
        for _, base in ipairs(country.bases) do
            for _, sea in ipairs(base) do
                for _, area in ipairs(sea) do
                    if coasts[area] then country.coasts[area] = true end
                end
            end
        end
    end
    local updates = script.list()
    for _, receiver in ipairs(frame.countries) do
        if receiver.owns > 0 then
            local links, gains, gaps = {}, {}, {}
            for _, site in ipairs(frame.deposits) do
                local holder = countries[site.controllers[1]]
                if holder then
                    local link = links[holder.tag]
                    if not link then
                        local available, reason = access(receiver, holder, corners)
                        link = { available = available, reason = reason }
                        links[holder.tag] = link
                    end
                    if link.reason then
                        gaps[site.resource] = link.reason
                    elseif link.available then
                        if site.day ~= frame.day then
                            gaps[site.resource] = "missing_current_effective_deposit_multiplier"
                        else
                            local value = thousandths(site.multiplier)
                            local previous = gains[site.resource] or thousandths(receiver.previous[site.resource] or 0)
                            if value > previous then gains[site.resource] = value end
                        end
                    end
                end
            end
            if next(gains) or next(gaps) then
                updates[#updates + 1] = { tag = receiver.tag, values = gains, missing = gaps }
            end
        end
    end
    return updates
end

return { strategic_resources = strategic_resources }
