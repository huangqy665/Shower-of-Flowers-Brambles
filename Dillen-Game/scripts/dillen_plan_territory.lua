#!lua binary64
local floor = math.floor

local function raw(value)
    return floor(value * 1000 + 0.5)
end

local function measure(frame)
    local road, fort = raw(frame.road), raw(frame.fort_factor)
    local coastal, factory = raw(frame.coastal_factor), raw(frame.factory)
    local result = {}
    for _, site in ipairs(frame.provinces) do
        assert(site.id > 0 and #site.owners <= 1, "invalid controlled province " .. tostring(site.id))
        local owner = site.owners[1] or ""
        local built = floor(site.infra * road / 1000)
        local factor = 1000 + raw(site.local_infrastructure) + raw(site.global_infrastructure)
        local cell = { area = site.area, owner = owner, infra = math.max(10, math.min(1000, floor(built * factor / 1000))) }
        if site.fort > 0 then cell.fort = floor(site.fort * fort / 1000000) end
        if site.coastal > 0 then
            cell.fort_raw = floor(site.coastal * coastal / 1000)
            cell.coastal = floor(cell.fort_raw / 1000)
        end
        if site.air > 0 then cell.air_raw = site.air * 1000 end
        if site.naval > 0 then
            cell.naval_raw = site.naval * 1000
            local outlet = site.outlets[1]
            cell.outlet = outlet and outlet.id or 0
            if outlet and #outlet.crossings > 0 then
                cell.crossings = {}
                for _, other in ipairs(outlet.crossings) do cell.crossings[tostring(other)] = true end
            end
            cell.port = owner ~= "" and cell.outlet > 0
        end
        if site.industry ~= 0 then cell.ic = floor(site.industry * factory / 1000) end
        if site.resource ~= "" then cell.strategic = true end
        if site.vp > 0 then cell.vp = site.vp end
        result[tostring(site.id)] = cell
    end
    return result
end

return { plan_territory_measure = measure }
