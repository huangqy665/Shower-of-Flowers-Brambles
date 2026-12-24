#!lua binary64
local sites = require("dillen_weather_map").sites

local function edges(id)
    return (sites[id] or ""):gmatch("(%d+):%d+")
end

local function sorted_tags(set)
    local tags = script.list()
    for tag in pairs(set) do tags[#tags + 1] = tag end
    table.sort(tags)
    return tags
end

local function capital_borders(declared, owners)
    local borders = {}
    if declared > 0 then
        for beside in edges(declared) do
            local owner = owners[tonumber(beside)]
            if owner then borders[owner] = true end
        end
    end
    return sorted_tags(borders)
end

local function area_of(network, id)
    local first = tostring(id)
    local holder = network[first]
    if not holder or holder.contacts then return holder end
    local contacts = {}
    local area = { tag = holder.tag, contacts = contacts }
    local stack, size = { first }, 1
    network[first] = area
    while size > 0 do
        local current = stack[size]
        size = size - 1
        for beside in edges(tonumber(current)) do
            local other = network[beside]
            if other == holder then
                network[beside] = area
                size = size + 1
                stack[size] = beside
            elseif other ~= area and other then
                contacts[other.tag] = true
            end
        end
    end
    return area
end

local function partition(countries, held)
    local blocks, owners, plans = {}, {}, {}
    local block, count, load = nil, 0, 0
    for _, country in ipairs(countries) do
        local cost = #country.owned + 1
        if not block or (load + cost > 1400 and count < 64) then
            block = { held = held, plans = {} }
            count, load = count + 1, 0
            blocks[tostring(count)] = block
        end
        load = load + cost
        local plan = { owned = country.owned, gains = script.list(), defenses = script.list() }
        plans[country.tag], block.plans[country.tag] = plan, plan
        for _, id in ipairs(country.owned) do owners[id] = country.tag end
    end
    return blocks, owners, plans
end

local function defend_sites(frame, network, plans)
    local weights, objectives, strategic, resources = {}, {}, {}, {}
    for _, id in ipairs(frame.airports) do weights[id] = 20 end
    for _, id in ipairs(frame.resources) do strategic[id] = true end
    for id in pairs(strategic) do weights[id] = (weights[id] or 0) + 50 end
    for id in pairs(weights) do objectives[#objectives + 1] = id end
    table.sort(objectives)
    for _, id in ipairs(objectives) do
        local holder = network[tostring(id)]
        if holder then
            local defenses = plans[holder.tag].defenses
            defenses[#defenses + 1] = { id = id, weight = weights[id] }
        end
        if strategic[id] then resources[#resources + 1] = id end
    end
    return resources
end

local function strategy_atlas(frame)
    local held, network = {}, {}
    local blocks, owners, plans = partition(frame.countries, held)
    for _, country in ipairs(frame.countries) do
        local tag, provinces = country.tag, {}
        for _, id in ipairs(country.controlled) do
            network[tostring(id)] = country
            if owners[id] == tag then provinces[#provinces + 1] = id end
        end
        if #provinces > 0 then held[tag] = table.concat(provinces, " ") end
        local plan, declared = plans[tag], country.declared
        plan.borders = capital_borders(declared, owners)
        if declared > 0 and network[tostring(declared)] == country then
            plan.defenses[1] = { id = declared, weight = 200 }
        end
    end

    network["0"] = nil
    local resources = defend_sites(frame, network, plans)
    for _, id in ipairs(frame.blocked) do network[tostring(id)] = nil end
    for _, country in ipairs(frame.countries) do
        local plan = plans[country.tag]
        local home = area_of(network, country.capital)
        plan.ready = home ~= nil
        plan.touches = home and sorted_tags(home.contacts) or script.list()
    end
    for _, id in ipairs(resources) do
        local owner = owners[id]
        local area = owner and area_of(network, id)
        if area then
            for tag in pairs(area.contacts) do
                if tag ~= area.tag and tag ~= owner then
                    local gains = plans[tag].gains
                    gains[#gains + 1] = { id = id, owner = owner }
                end
            end
        end
    end
    return blocks
end

local function strategy_frontier(block)
    local held, result = {}, {}
    for tag, provinces in pairs(block.held) do
        for id in provinces:gmatch("%d+") do held[id] = tag end
    end
    for tag, plan in pairs(block.plans) do
        local shares = {}
        for _, id in ipairs(plan.owned) do
            for beside in edges(id) do
                local other = held[beside]
                if other and other ~= tag then shares[other] = (shares[other] or 0) + 1 end
            end
        end
        result[tag] = {
            shares = shares, neighbours = sorted_tags(shares), touches = plan.touches,
            borders = plan.borders, ready = plan.ready, gains = plan.gains, defenses = plan.defenses
        }
    end
    return result
end

return { strategy_atlas = strategy_atlas, strategy_frontier = strategy_frontier }
