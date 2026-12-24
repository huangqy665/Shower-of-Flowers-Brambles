#!lua binary64
local function declared(sites)
    local chosen, highest
    for _, site in ipairs(sites) do
        local whole = site.manpower < 0 and math.ceil(site.manpower) or math.floor(site.manpower)
        local score = (whole + 1) * (site.core == 0 and 1 or 100)
        if not highest or score > highest or score == highest and site.id < chosen then
            chosen, highest = site.id, score
        end
    end
    return chosen or 0
end

local function relocation(frame)
    local remaining, adjacent = {}, {}
    for _, site in ipairs(frame.sites) do
        if site.infrastructure * frame.road > 0.1 then
            remaining[site.id] = site
            adjacent[site.id] = {}
        end
    end
    for _, site in ipairs(frame.sites) do
        if remaining[site.id] then
            for _, neighbor in ipairs(site.adjacent) do
                if remaining[neighbor] then
                    adjacent[site.id][neighbor] = true
                    adjacent[neighbor][site.id] = true
                end
            end
        end
    end
    local owned, controlled = 0, 0
    local ownScore, controlScore = -1000, -1000
    local prior = frame.previous[1]
    for _, start in ipairs(frame.sites) do
        if remaining[start.id] then
            local area = { start }
            remaining[start.id] = nil
            local cursor = 1
            while cursor <= #area do
                for neighbor in pairs(adjacent[area[cursor].id]) do
                    if remaining[neighbor] then
                        area[#area + 1] = remaining[neighbor]
                        remaining[neighbor] = nil
                    end
                end
                cursor = cursor + 1
            end
            for _, site in ipairs(area) do
                local score = (math.floor(site.points * 1000 + 0.5) + math.floor(site.industry * frame.factory)) * #area
                if prior and prior ~= "" and site.continents[1] == prior then score = score * 3 end
                if site.owned > 0 and (score > ownScore or score == ownScore and site.id < owned) then
                    owned, ownScore = site.id, score
                end
                if score > controlScore or score == controlScore and site.id < controlled then
                    controlled, controlScore = site.id, score
                end
            end
        end
    end
    return owned > 0 and owned or controlled
end

return { country_declaration = declared, country_relocation = relocation }
