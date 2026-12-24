#!lua binary64
local function raw(value)
    return math.floor(value * 1000 + 0.5)
end

local function own(formations)
    local total = 0
    for _, parts in ipairs(formations) do
        local strength, maximum, points = 0, 0, 0
        for _, part in ipairs(parts) do
            strength = strength + raw(part.strength)
            maximum = maximum + raw(part.maximum)
            points = points + raw(part.suppression)
        end
        local ratio = maximum == 0 and -1 or math.floor(strength * 1000 / maximum)
        local amount = ratio * points / 1000
        total = total + (amount < 0 and math.ceil(amount) or math.floor(amount))
    end
    return total < 0 and math.ceil(total / 10) or math.floor(total / 10)
end

local function province_garrisons(sites)
    local totals = {}
    for _, site in ipairs(sites) do
        local value = own(site.formations)
        if value ~= 0 then
            local seen = {}
            totals[site.key] = (totals[site.key] or 0) + value
            for _, group in ipairs({site.direct, site.further}) do
                for _, key in ipairs(group) do
                    if not seen[key] then
                        seen[key] = true
                        totals[key] = (totals[key] or 0) + value
                    end
                end
            end
        end
    end
    return totals
end

return { province_garrisons = province_garrisons }
