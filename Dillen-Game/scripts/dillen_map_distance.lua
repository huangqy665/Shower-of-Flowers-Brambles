local raster = require("dillen_weather_map")
local east, north = {}, {}
for id, row in ipairs(raster.sites) do
    local across, up = row:match("^(%d+) (%d+) ")
    east[id], north[id] = assert(tonumber(across)), assert(tonumber(up))
    if east[id] == 0 or north[id] == 0 then east[id], north[id] = 1, 1 end
end

east[0], north[0] = 1, 1

local function squared(first, second, include_null)
    if not include_null and (first == 0 or second == 0) then return nil end
    if not east[first] or not east[second] then return nil end
    local across = east[first] - east[second]
    local rise = north[second] - north[first]
    local span = math.min(math.abs(across), raster.width - math.abs(across))
    return (span * span + rise * rise) * 16, across, rise
end

return { squared = squared, width = raster.width }
