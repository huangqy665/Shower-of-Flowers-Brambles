#!lua binary64
local airsea = require("dillen_airsea")
local squared = require("dillen_map_distance").squared
local floor = math.floor

local prior = {
    hq_brigade = true, police_brigade = true, garrison_brigade = true, militia_brigade = true,
    bergsjaeger_brigade = true, marine_brigade = true
}

local function airborne(frame)
    if not frame.parts or #frame.parts == 0 or #frame.parts ~= frame.count then return false end
    local para, softness = false, 0
    for _, part in ipairs(frame.parts) do
        if not part.kind or prior[part.kind] or not part.softness or not part.allowed then return false end
        if part.kind == "paratrooper_brigade" then para = true end
        softness = softness + floor(part.softness * 1000 + 0.5)
    end
    return para and softness >= 500 * frame.count and airsea.airsea_drop_ready({parts = frame.parts})
end

local function weakTargets(enemies)
    local targets = {}
    for _, enemy in ipairs(enemies) do
        for _, site in ipairs(enemy.sites) do
            if site.defenders == 0 and (site.capital == 1
                or (site.naval > 0 and site.size > 0 and site.size <= 5)) then
                local score = site.naval * 100 + site.air / 100 + (site.depot and 1000 or 0)
                if score > 0 then
                    site.score = score
                    local index = #targets + 1
                    while index > 1 and targets[index - 1].score < score do
                        targets[index] = targets[index - 1]
                        index = index - 1
                    end
                    targets[index] = site
                end
            end
        end
    end
    return targets
end

local function passenger(flight, taken)
    if flight.loaded > 0 then
        if flight.loaded ~= #flight.passengers then return end
        for _, key in ipairs(flight.passengers) do
            if taken[key] then return end
        end
        return flight.passengers[1]
    end
    for _, key in ipairs(flight.passengers) do
        if not taken[key] then return key end
    end
end

local function orders(frame)
    local result, sent, taken, assigned = script.list(), {}, {}, {}
    local rules = airsea.airsea_drop_rules()
    if not rules.delay or rules.delay < 0 or not frame.flights or not frame.enemies then return result end
    for _, site in ipairs(weakTargets(frame.enemies)) do
        local selected, army, nearest
        for _, flight in ipairs(frame.flights) do
            if not assigned[site.id] and not sent[flight.key] and (flight.own == 1
                or (#frame.home == 1 and #site.continents == 1 and frame.home[1] == site.continents[1])) then
                local key = passenger(flight, taken)
                local length = key and squared(flight.base, site.id)
                local distance = length and floor(math.sqrt(length))
                if distance and distance <= flight.range and (not nearest or distance < nearest
                    or (distance == nearest and flight.level > selected.level)) then
                    selected, army, nearest = flight, key, distance
                end
            end
        end
        if selected then
            assigned[site.id], sent[selected.key], taken[army] = true, true, true
            if selected.loaded > 0 then
                for _, key in ipairs(selected.passengers) do taken[key] = true end
            end
            result[#result + 1] = {flight = selected.key, army = army, embark = selected.loaded == 0,
                province = site.id, hours = rules.delay + 24}
        end
    end
    return result
end

return {agents_airborne = airborne, agents_paradrops = orders}
