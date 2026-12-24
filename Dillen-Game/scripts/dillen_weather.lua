#!lua binary64
local map = require("dillen_weather_map")
local squared = require("dillen_map_distance").squared
local marine = require("dillen_marine")
local floor, ceil, min, max = math.floor, math.ceil, math.min, math.max
local function cut(value)
    if value < 0 then return ceil(value) end
    return floor(value)
end

local function milli(value)
    return value < 0 and ceil(value * 1000 - 0.5) or floor(value * 1000 + 0.5)
end

local function rules()
    local result = {}
    for key, value in pairs(defines.weather) do
        if type(value) == "number" then result[key] = milli(value) end
    end
    return result
end

local weatherRules = rules()
local random = require("dillen_random")
local generator, draw = random.generator, random.draw

local longer = { -6000, -3000, 0, 3000, 6000, 12000, 6000, 3000, 0, -3000, -6000, -12000 }
local northern, southern = { 1, 2, 3, 4, 4, 5 }, { 4, 4, 5, 1, 2, 3 }

local function date(frame)
    local days = 0
    for _, length in ipairs(frame.months) do days = days + length end
    local day = floor(frame.units / frame.units_per_day) % days
    local remaining = day
    for month, length in ipairs(frame.months) do
        if remaining < length then return day, month, frame.units % frame.units_per_day end
        remaining = remaining - length
    end
    error("invalid weather calendar")
end

local function site(id)
    local centerX, centerY, unitX, unitY, palette =
        map.sites[id]:match("^(%d+) (%d+) (%-?%d+) (%-?%d+) (%d+)")
    local half = floor(map.height / 2)
    return {
        centerX = tonumber(centerX), centerY = tonumber(centerY),
        unitX = tonumber(unitX), unitY = tonumber(unitY),
        latitude = floor(max(tonumber(centerY) - half, 0) * 1000 / half),
        north = tonumber(unitY) >= half, offset = cut(tonumber(unitX) * 24 / map.width) + 12,
        base = (tonumber(palette) - 100) * 150
    }
end

local function season(point, day)
    if point.latitude <= 250 then return 3 end
    local winter = floor(floor((point.latitude - 250) * 1000 / 750) * 183 / 1000)
    local summer = 183 - winter
    day = day - floor(winter / 2)
    local band = day <= 0 and 6 or day <= 45 and 1 or day <= 91 and 2
        or day <= 91 + summer and 3 or day <= 136 + summer and 4 or day <= 182 + summer and 5 or 6
    return (point.north and northern or southern)[band]
end

local function night(point, month, hour)
    if not point.north then month = (month + 5) % 12 + 1 end
    local half = cut(cut(point.latitude * longer[month] / 1000) / 2000)
    local localHour = (point.offset + hour) % 24
    return localHour < 6 - half or localHour > 18 + half
end

local function target(cell, point, terrain, config)
    local temperature = point.base + terrain.temperature
    local climate, latitude = cell.season, point.latitude
    if climate == 3 then
        temperature = temperature + 5000
    elseif climate == 2 or climate == 4 then
        temperature = temperature + 1000
    elseif climate == 1 then
        temperature = temperature - 1000 - (latitude > 950 and 1000 or 0) - (latitude > 650 and 1000 or 0)
    elseif climate == 5 then
        temperature = temperature - 4000 - (latitude > 950 and 2000 or 0) - (latitude > 650 and 4000 or 0)
        if temperature < -3000 and cell.frozen >= 1000 then
            temperature = temperature - cut(cell.wind * 125 / 1000) - 5000
        end
    end
    if cell.night then temperature = temperature - (climate == 5 and 5000 or 2000) end
    if temperature > 10000 or cell.sea then
        temperature = temperature - cut(cell.cloud * config.CLOUDCOVERAGETEMPERATUREDROP / 1000)
    end
    if temperature < 3000 and cell.precipitation > 0 then temperature = temperature - 4000 end
    return temperature
end

local function clamp(cell, config)
    cell.wind = max(0, min(200000, cell.wind))
    cell.temperature = max(-50000, min(50000, cell.temperature))
    cell.humidity = max(config.MINHUMIDITY, min(config.MAXHUMIDITY, cell.humidity))
    cell.mud = max(0, min(1000, cell.mud))
    cell.frozen = max(0, min(1000, cell.frozen))
    cell.precipitation = max(0, min(1000, cell.precipitation))
    cell.pressure = max(config.PRESSUREMIN, min(config.PRESSUREMAX, cell.pressure))
    cell.cloud = max(0, min(1000, cell.cloud))
end

local function update(cell, point, config)
    local terrain = map.terrain[cell.terrain]
    local land, front = not cell.sea, cell.direction ~= nil
    local pressure, humidity = cell.pressure, cell.humidity
    local temperature, cloud = cell.temperature, cell.cloud
    if not front then cell.wind = cut(cell.wind * 750 / 1000) end
    local warmth = max(temperature, 0) + (land and 0 or 10000)
    local cap = land and terrain.humidity * 5 or 5000
    if humidity >= 1000 then warmth = cut(warmth * 1000 / humidity) end
    local range = config.PRESSUREMAX - config.PRESSUREMIN
    local low = range == 0 and 0 or cut((pressure - config.PRESSUREMIN) * 1000 / range)
    humidity = humidity + cut(cut((1000 - low) * warmth / 1000) * cap / 1000)
    local ratio = temperature > 0 and cut(humidity * 1000 / temperature) * 10 or humidity
    if ratio >= 50000 - terrain.precipitation - (land and 30000 or 0) and humidity > 0 then
        cloud = cloud + (front and 100 or 200)
    else
        cloud = cloud - 50
    end
    local threshold = land and (front and 250 or 0) or 500
    local rain = 2 * max(0, cloud - threshold)
    if not front then
        cloud = cloud - cut(rain * 200 / 1000)
        humidity = humidity - 10 * rain
    end
    cell.cloud, cell.precipitation, cell.humidity = cloud, rain, humidity
    if land then
        local infra, frozen, mud = point.infrastructure, cell.frozen, cell.mud
        if rain > 500 or (frozen > 0 and temperature >= -5000) then
            mud = mud + cut((1000 - infra) * 50 / 1000)
        else
            mud = mud - max(cut(infra * 5 / 1000), 2)
        end
        if temperature > 15000 then mud = mud - 5 elseif temperature < -5000 then mud = 0 end
        local freeze = config.HOURLYFROZENINCREASE
        if temperature < 0 and rain > 250 then
            if temperature < -5000 then frozen = frozen + freeze end
        elseif temperature < -10000 and frozen < 500 then
            frozen = frozen + cut(freeze / 5)
        elseif temperature < -2000 and frozen < 250 then
            frozen = frozen + cut(freeze / 10)
        elseif temperature > 0 then
            frozen = frozen - config.HOURLYTHAW
        end
        cell.mud, cell.frozen = mud, frozen
    end
    local change = target(cell, point, terrain, config) - temperature
    local step = land and 2 or 1
    if change > 10000 or change < -10000 then step = step * 10
    elseif change < -5000 then step = step * 5 end
    local speed = config.TEMPERATURECHANGESPEED
    if speed > 0 and cell.season == 3 then step = step * 10 end
    if speed < 0 and cell.season == 5 then step = step * 2 end
    cell.temperature = temperature + (change < 0 and -step or step) * speed
    if pressure < config.PRESSUREDEFAULT and (land or not front) then
        cell.pressure = pressure + config.PRESSURESTEP
    end
    clamp(cell, config)
end

local function propagate(points, config, seed, queue, stamp)
    points[seed].pressure = config.PRESSUREMAX
    points[seed].stamp, points[seed].distance = stamp, 0
    queue[1] = seed
    local head, tail = 1, 1
    while head <= tail do
        local current = queue[head]
        head = head + 1
        local distance = points[current].distance
        for destination in map.sites[current]:gmatch("(%d+):%d+") do
            local id = tonumber(destination)
            local point = points[id]
            local cost = distance + point.size
            if (point.stamp == stamp and point.distance or 99999) > cost then
                local goal = config.PRESSUREMAX - cost * config.PRESSUREREDUCTION
                if goal > point.pressure then
                    point.pressure = point.pressure + config.PRESSUREPROPAGATION
                    point.stamp, point.distance = stamp, cost
                    if goal > 0 then
                        tail = tail + 1
                        queue[tail] = id
                    end
                end
            end
        end
    end
end

local function spawn(state, cells, config)
    local limit = cut(config.MAXFROMEACHPRESSURE / 1000)
    local slot = 0
    local alive = {}
    for _, front in ipairs(state.fronts) do alive[front.home] = (alive[front.home] or 0) + 1 end
    for _, zone in ipairs(map.low) do
        if #state.fronts >= #map.low * limit then break end
        local id, mask = zone[1], zone[2]
        local home = cells[id]
        if floor(mask / 2 ^ home.season) % 2 == 1 then
            slot = slot + 1
            if not home.direction and state.cooldowns[slot] <= 0 then
                state.cooldowns[slot] = 0
                if (alive[id] or 0) < limit then
                    local heading = state.headings[slot]
                    if heading == 0 then
                        heading = draw(state.random, 1000)
                    else
                        heading = heading + cut(1000000 / config.MAXFROMEACHPRESSURE)
                        if heading > 1000 then heading = heading - 1000 end
                    end
                    state.headings[slot] = heading
                    state.cooldowns[slot] = 24 + draw(state.random, 48)
                    local depth = draw(state.random, cut(config.LOWPRESSUREOFFSET / 1000))
                    home.pressure = home.pressure - config.LOWPRESSUREBASE - 1000 * depth
                    clamp(home, config)
                    state.fronts[#state.fronts + 1] = {
                        home = id, direction = heading, rotation = site(id).north and -10 or 10,
                        countdown = 0, provinces = { id }
                    }
                    alive[id] = (alive[id] or 0) + 1
                end
            end
        end
    end
end

local function withinArc(direction, bearing, half)
    local high, low = math.fmod(bearing + half, 1000), math.fmod(bearing - half, 1000)
    if low < high then return low <= direction and direction <= high end
    return direction >= low or direction <= high
end

local function tooFar(point, home)
    local across = math.abs(point.centerX - home.centerX)
    across = min(across, map.width - across)
    local rise = point.centerY - home.centerY
    return 16 * (across * across + rise * rise) >= 4001 * 4001
end

local function spread(from, to, rain)
    to.humidity = to.humidity + rain
    local wind = cut((from.wind - to.wind) * 970 / 1000)
    local difference = to.pressure - from.pressure
    if difference > 0 then
        to.pressure = to.pressure - cut(difference * 980 / 1000)
        wind = max(cut(difference * 250 / 1000), wind)
    end
    to.wind = to.wind + wind
    local warmth = cut((from.temperature - to.temperature) * 950 / 1000)
    to.temperature = to.temperature + max(-10000, min(10000, warmth))
end

local function mark(cells, provinces, direction)
    for _, id in ipairs(provinces) do cells[id].direction = direction end
end

local function move(front, cells, config)
    local left = front.provinces
    front.countdown = front.countdown - 1
    if front.countdown > 0 then
        mark(cells, left, front.direction)
        return true
    end
    front.countdown = cut(config.WEATHERMOVEMENTDELAY / 1000)
    local arc = #left < 3 and 350 or #left > 100 and 50 or #left > 30 and 100 or 200
    front.direction = front.direction + front.rotation
    front.rotation = cut(front.rotation * 800 / 1000)
    if #left == 0 or (#left < 4 and tooFar(site(left[1]), site(front.home))) then return false end
    mark(cells, left, front.direction)
    local taken = script.list()
    for _, id in ipairs(left) do
        local from = cells[id]
        if from.pressure < config.PRESSUREDEFAULT then
            local rain = cut(from.humidity * 980 / 1000)
            from.humidity = from.humidity - cut(rain / 5)
            for neighbour, bearing in map.sites[id]:gmatch("(%d+):(%d+)") do
                if withinArc(front.direction, tonumber(bearing), arc) then
                    local destination = tonumber(neighbour)
                    local to = cells[destination]
                    if not to.direction and to.pressure - config.PRESSURETHRESHOLD <= from.pressure then
                        taken[#taken + 1] = destination
                        to.direction = front.direction
                        spread(from, to, rain)
                        if #left > 100 then break end
                    end
                end
            end
        end
    end
    mark(cells, left, nil)
    front.provinces = taken
    return #taken > 0
end

local function fronts(state, cells, config)
    if #map.low == 0 and #map.high == 0 then return end
    for index = 1, #map.low do state.cooldowns[index] = state.cooldowns[index] - 1 end
    spawn(state, cells, config)
    for _, front in ipairs(state.fronts) do mark(cells, front.provinces, nil) end
    local live = script.list()
    for _, front in ipairs(state.fronts) do
        if move(front, cells, config) then
            live[#live + 1] = front
        else
            for index, zone in ipairs(map.low) do
                if zone[1] == front.home then state.cooldowns[index] = 0 end
            end
            mark(cells, front.provinces, nil)
        end
    end
    state.fronts = live
end

local function picture(cell, config)
    if cell.precipitation > config.GFX_SNOW_LIMIT and cell.temperature < -5000 then
        return cell.wind > config.GFX_SNOW_STORM_LIMIT and 7 or 6
    end
    if cell.precipitation > config.GFX_RAIN_LIMIT then
        return cell.wind > config.GFX_STORM_LIMIT and 5 or 4
    end
    if cell.cloud > config.GFX_CLOUD_LIMIT then return 3 end
    return cell.cloud > config.GFX_PARTIAL_CLOUD_LIMIT and 2 or 1
end

local function channel(value, grey, winter, brightness)
    return floor(min(255, (value + (grey - value + 76.5) * winter) * brightness) + 0.5)
end

local function colour(cell, unowned, dim)
    local rgb = map.terrain[cell.terrain].rgb
    if cell.frozen == 0 and not unowned and not dim then return rgb[1] * 65536 + rgb[2] * 256 + rgb[3] end
    local grey = rgb[1] * 0.212671 + rgb[2] * 0.715160 + rgb[3] * 0.072169
    local winter = unowned and 0.6 or floor(cell.frozen * 255 / 1000) / 255
    local brightness = unowned and 0.6 or dim and 127 / 255 or 1
    return channel(rgb[1], grey, winter, brightness) * 65536
        + channel(rgb[2], grey, winter, brightness) * 256 + channel(rgb[3], grey, winter, brightness)
end

local names = {
    "WEATHER_CLEAR_SKY", "WEATHER_PARTIAL_CLOUD", "WEATHER_CLOUD", "WEATHER_RAIN",
    "WEATHER_STORM", "WEATHER_SNOW", "WEATHER_SNOW_STORM"
}
local billboards = {
    [2] = "weather_partialcloud_simple", [3] = "weather_cloud_simple", [4] = "weather_rain_simple",
    [5] = "weather_thunderstorm_simple", [6] = "weather_snow_simple", [7] = "weather_snow_storm_simple"
}
local directions = {
    "DIR_WEST", "DIR_NORTHWEST", "DIR_NORTH", "DIR_NORTHEAST", "DIR_EAST",
    "DIR_SOUTHEAST", "DIR_SOUTH", "DIR_SOUTHWEST", "DIR_WEST"
}

local function unitTail(frame)
    local shortest
    for _, part in ipairs(frame.parts) do
        if not part.range_ready or not part.range then return "" end
        shortest = min(shortest or part.range, part.range)
    end
    local distance
    if frame.kind == "air" then
        local distanceSquared = squared(frame.base, frame.target)
        if not distanceSquared then return "" end
        distance = floor(math.sqrt(distanceSquared))
    elseif frame.kind == "navy" then
        distance = 0
        if marine.ports[frame.target] or marine.waters[frame.target] then
            local routes = marine.distances(frame.base, math.huge, {[frame.target] = frame.target})
            distance = (routes[frame.target] or 0) % 65536
        end
    else
        return ""
    end
    return string.format("%dkm (%dkm)", distance, cut(shortest or 0))
end

local function view(cell)
    local current = picture(cell, weatherRules)
    local heading = cell.direction
    local ground = cell.frozen > 0 and 2 or cell.mud > 0 and 3 or 1
    cell.display = {
        weather_icon = current, weather_key = names[current], day_night = cell.night and 2 or 1,
        ground_status_icon = ground, ground_key = ground == 2 and "WEATHER_FROZEN"
            or ground == 3 and "WEATHER_MUDDY" or "WEATHER_DRY",
        wind_status = floor(min(cell.wind, 30000) / 300),
        map_key = names[cell.picture] or names[1], billboard = billboards[cell.picture],
        front_key = heading and "WEATHER_FRONT",
        direction_key = heading and directions[max(1, min(9, ceil((heading - 63) / 125) + 1))]
    }
    if cell.distance_from and cell.distance_from > 0 and cell.distance_from ~= cell.source_id then
        local distanceSquared = squared(cell.distance_from, cell.source_id)
        if distanceSquared then cell.display.distance = floor(math.sqrt(distanceSquared)) end
    end
    return cell
end

local function zones(state)
    state.cooldowns, state.headings = script.list(), script.list()
    for index = 1, #map.low do
        state.cooldowns[index], state.headings[index] = 0, 0
    end
end

local width = 512

local function page(id)
    return tostring(floor((id - 1) / width)), (id - 1) % width + 1
end

local function addresses()
    local function group(first, last, stride)
        local entries = {}
        for id = first, last, stride do
            if stride == 1 then
                entries[#entries + 1] = { ordinal = id - 1, page = page(id), cell = tostring(id) }
            else
                entries[#entries + 1] = {
                    ordinal = floor((id - 1) / stride),
                    children = group(id, min(last, id + stride - 1), stride / 11)
                }
            end
        end
        return entries
    end
    return group(1, #map.sites, 1331)
end

local function effects()
    local weather = defines.weather
    return {
        land_speed = milli(defines.military.LAND_SPEED_MODIFIER),
        mud_speed = milli(weather.MUDDYNESSMOVEMENTMODIFIER),
        cold_speed = milli(weather.COLDMOVEMENTMODIFIER),
        cold_threshold = milli(weather.LANDLOWTEMPERATURETHRESHOLD),
        attrition_heat = milli(weather.HIGHTEMPERATUREATTRITIONTHRESHOLD),
        attrition_cold = milli(weather.LOWTEMPERATUREATTRITIONTHRESHOLD),
        attrition_wind = milli(weather.WINDATTRITIONTHRESHOLD)
    }
end

local function start(frame)
    assert(#frame.ids == #map.sites and #frame.terrain == #map.sites and #frame.sea == #map.sites,
        "weather atlas and province count differ")
    local geography = {}
    local state = {
        fronts = script.list(), random = generator(frame.seed), geography = geography, effects = effects(),
        remaining = cut(defines.weather.INITIAL_SIMULATION_HOURS_AHEAD)
    }
    zones(state)
    state.order = {}
    state.addresses_ready = true
    local ordered = true
    for index, id in ipairs(frame.ids) do
        if id ~= index then ordered = false end
        local key, slot = page(id)
        local tile = geography[key]
        if not tile then
            tile = {}
            geography[key] = tile
        end
        local terrain = frame.terrain[index]
        assert(map.sites[id] and not tile[slot] and map.terrain[terrain], "invalid weather geography")
        tile[slot] = frame.sea[index] .. terrain
    end
    if not ordered then state.order.sequence = table.concat(frame.ids, ",") end
    return state
end

local function inputs(frame)
    local tiles = {}
    local factor = milli(frame.infra_factor)
    local ids = frame.order.ids
    if frame.order.sequence then
        ids = {}
        for id in frame.order.sequence:gmatch("%d+") do ids[#ids + 1] = tonumber(id) end
    end
    assert(#frame.effective == #map.sites and #frame.built == #map.sites, "invalid weather infrastructure")
    local tile
    for index, value in ipairs(frame.effective) do
        local slot
        if ids then
            local key
            key, slot = page(ids[index])
            tile = tiles[key]
            if not tile then
                tile = {}
                tiles[key] = tile
            end
        else
            slot = (index - 1) % width + 1
            if slot == 1 then
                tile = {}
                tiles[tostring(floor((index - 1) / width))] = tile
            end
        end
        local effective = value
        if effective <= 0 then effective = cut(frame.built[index] * factor / 1000) end
        tile[slot] = max(10, min(1000, effective))
    end
    return tiles
end

local char, byte, concat = string.char, string.byte, table.concat
local airWidth = 17
local function packPressure(pressure)
    return char(48 + floor(pressure / 262144), 48 + floor(pressure / 4096) % 64,
        48 + floor(pressure / 64) % 64, 48 + pressure % 64)
end

local function unpackPressure(pageText, offset)
    local upper, high, middle, low = byte(pageText, offset + 1, offset + 4)
    return (((upper - 48) * 64 + high - 48) * 64 + middle - 48) * 64 + low - 48
end

local function encode(cell)
    local pressure, humidity = cell.pressure, cell.humidity
    local wind, temperature = cell.wind, cell.temperature + 131072
    local direction = cell.direction and cell.direction + 2048 or 0
    return char(48 + floor(pressure / 262144), 48 + floor(pressure / 4096) % 64,
        48 + floor(pressure / 64) % 64, 48 + pressure % 64,
        48 + floor(humidity / 262144), 48 + floor(humidity / 4096) % 64,
        48 + floor(humidity / 64) % 64, 48 + humidity % 64,
        48 + floor(wind / 4096), 48 + floor(wind / 64) % 64, 48 + wind % 64,
        48 + floor(temperature / 4096), 48 + floor(temperature / 64) % 64, 48 + temperature % 64,
        48 + cell.season, 48 + floor(direction / 64), 48 + direction % 64)
end

local function decode(cell, text, offset)
    local pressureTop, pressureHigh, pressureMid, pressureLow, humidityTop, humidityHigh, humidityMid,
        humidityLow, windHigh, windMid, windLow, tempHigh, tempMid, tempLow, climate, headingHigh, headingLow =
        byte(text, offset + 1, offset + airWidth)
    cell.pressure = (((pressureTop - 48) * 64 + pressureHigh - 48) * 64 + pressureMid - 48) * 64 + pressureLow - 48
    cell.humidity = (((humidityTop - 48) * 64 + humidityHigh - 48) * 64 + humidityMid - 48) * 64 + humidityLow - 48
    cell.wind = ((windHigh - 48) * 64 + windMid - 48) * 64 + windLow - 48
    cell.temperature = ((tempHigh - 48) * 64 + tempMid - 48) * 64 + tempLow - 48 - 131072
    cell.season = climate - 48
    local heading = (headingHigh - 48) * 64 + headingLow - 48
    cell.direction = heading ~= 0 and heading - 2048 or nil
    return cell
end

local function legacyAir(cell, text)
    local pressure, humidity, wind, temperature, climate, direction =
        text:match("^(%-?%d+) (%-?%d+) (%-?%d+) (%-?%d+) (%d+) (%-?%d*)$")
    cell.pressure, cell.humidity, cell.wind = tonumber(pressure), tonumber(humidity), tonumber(wind)
    cell.temperature, cell.season, cell.direction = tonumber(temperature), tonumber(climate), tonumber(direction)
    return cell
end

local function vacant()
    return { cloud = 0, precipitation = 0, mud = 0, frozen = 0 }
end

local function frontCache(pages, changes)
    return setmetatable({}, { __index = function(cache, id)
        local key, slot = page(id)
        local name = tostring(id)
        local cell = decode(vacant(), pages[key][1], (slot - 1) * airWidth)
        if changes[name] then
            cell.pressure = changes[name]
            changes[name] = nil
        end
        cache[id] = cell
        return cell
    end })
end

local function pressure(state, config, pages)
    local changes = state.changes or {}
    local visited = 0
    local points = setmetatable({}, { __index = function(cache, id)
        local key, slot = page(id)
        local name = tostring(id)
        local value = changes[name] or unpackPressure(pages[key][1], (slot - 1) * airWidth)
        local span = tonumber(map.sites[id]:match("^%d+ %d+ %-?%d+ %-?%d+ %d+ (%d+)"))
        local point = { pressure = value, previous = value, name = name,
            size = span < 30 and 1 or span < 60 and 2 or span < 90 and 3 or 4 }
        cache[id] = point
        visited = visited + 1
        return point
    end })
    local index, queue = state.next_pressure or 1, {}
    repeat
        propagate(points, config, map.high[index], queue, index)
        index = index + 1
    until index > #map.high or visited >= 400
    for _, point in pairs(points) do
        if point.pressure ~= point.previous then changes[point.name] = point.pressure end
    end
    state.changes = changes
    state.next_pressure = index <= #map.high and index or nil
end

local function weatherStep(frame)
    local state, config = frame.state, weatherRules
    if frame.batch > 0 then
        if frame.batch == 1 or state.next_pressure then pressure(state, config, frame.pages) end
        return state
    end
    local changes = state.changes or {}
    local cells = frontCache(frame.pages, changes)
    fronts(state, cells, config)
    local warming = state.remaining > 0
    if warming then state.remaining = state.remaining - 1 end
    local air, counts = {}, {}
    local function record(key, name, text)
        local tile = air[key]
        if not tile then
            tile, counts[key] = {}, 0
            air[key] = tile
        end
        tile[name] = text
        counts[key] = counts[key] + 1
    end
    for id, cell in pairs(cells) do
        local key, slot = page(id)
        local text = encode(cell)
        if text ~= frame.pages[key][1]:sub((slot - 1) * airWidth + 1, slot * airWidth) then
            record(key, tostring(id), text)
        end
    end
    for name, value in pairs(changes) do
        local key, slot = page(tonumber(name))
        record(key, name, packPressure(value) .. frame.pages[key][1]:sub((slot - 1) * airWidth + 5, slot * airWidth))
    end
    if not warming then
        local groups, pages = {}, {}
        local group, remaining = nil, 0
        for index = 0, floor((#map.sites - 1) / width) do
            local key = tostring(index)
            if air[key] then
                if remaining < counts[key] then
                    group, remaining = key, width
                    groups[group] = {}
                end
                groups[group][key], pages[key] = air[key], group
                remaining = remaining - counts[key]
            end
        end
        air = { groups = groups, pages = pages }
    end
    state.air, state.changes = air, nil
    return state
end

local function project(cell, point, id, icons)
    if not cell.sea then cell.colour = colour(cell) end
    local billboard = billboards[cell.picture]
    if billboard then
        icons[#icons + 1] = {
            source_id = id, sprite = billboard,
            x_milli = point.unitX * 1000 + 500,
            y_milli = (map.height - point.unitY) * 1000 - 4500 - (cell.sea and 300 or 0)
        }
    end
end

local terrains, terrainCodes = {}, {}
for name in pairs(map.terrain) do terrains[#terrains + 1] = name end
table.sort(terrains)
for index, name in ipairs(terrains) do terrainCodes[name] = index end

local function packSite(cell, point)
    local horizontal, vertical = point.unitX, point.unitY
    local climate = point.base / 150 + 100
    return char(48 + terrainCodes[cell.terrain] * 2 + (cell.sea and 1 or 0),
        48 + floor(point.latitude / 64), 48 + point.latitude % 64,
        48 + floor(climate / 64), 48 + climate % 64,
        33 + floor(horizontal / 64), 48 + horizontal % 64,
        48 + floor(vertical / 64), 48 + vertical % 64, 48 + point.offset)
end

local function surface(cell)
    return char(48 + (cell.picture or 0) * 2 + (cell.night and 1 or 0),
        48 + floor(cell.cloud / 64), 48 + cell.cloud % 64,
        48 + floor(cell.precipitation / 64), 48 + cell.precipitation % 64,
        48 + floor(cell.mud / 64), 48 + cell.mud % 64,
        48 + floor(cell.frozen / 64), 48 + cell.frozen % 64)
end

local function restore(resume, slot, id, point, text, offset)
    local code, latitudeHigh, latitudeLow, climateHigh, climateLow, unitXHigh, unitXLow, unitYHigh, unitYLow, localHour =
        byte(resume.sites, slot * 10 - 9, slot * 10)
    point.latitude = (latitudeHigh - 48) * 64 + latitudeLow - 48
    point.base = ((climateHigh - 48) * 64 + climateLow - 48 - 100) * 150
    point.unitX = (unitXHigh - 33) * 64 + unitXLow - 48
    point.unitY = (unitYHigh - 48) * 64 + unitYLow - 48
    point.north, point.offset = point.unitY >= floor(map.height / 2), localHour - 48
    local icon, cloudHigh, cloudLow, rainHigh, rainLow, mudHigh, mudLow, frozenHigh, frozenLow =
        byte(resume.surface, slot * 9 - 8, slot * 9)
    return decode({
        source_id = id, terrain = terrains[floor((code - 48) / 2)], sea = code % 2 == 1,
        night = icon % 2 == 1, picture = icon >= 50 and floor((icon - 48) / 2) or nil,
        cloud = (cloudHigh - 48) * 64 + cloudLow - 48,
        precipitation = (rainHigh - 48) * 64 + rainLow - 48,
        mud = (mudHigh - 48) * 64 + mudLow - 48,
        frozen = (frozenHigh - 48) * 64 + frozenLow - 48
    }, text, offset)
end

local function patch(frame, startId)
    local changes, slots, chunks = {}, {}, {}
    for key, text in pairs(frame.air) do
        changes[key] = { key = key, value = decode(frame.previous[key], text, 0) }
        slots[#slots + 1] = tonumber(key) - startId
    end
    table.sort(slots)
    local before, offset = frame.before[1], 1
    for _, slot in ipairs(slots) do
        local first = (slot - 1) * airWidth + 1
        if first > offset then chunks[#chunks + 1] = before:sub(offset, first - 1) end
        chunks[#chunks + 1] = frame.air[tostring(startId + slot)]
        offset = first + airWidth
    end
    chunks[#chunks + 1] = before:sub(offset)
    changes.air = { concat(chunks) }
    return changes
end

local function tile(frame)
    local phase = frame.phase
    if phase == "fronts" then
        local changes = {}
        for key, pageFrame in pairs(frame.pages) do changes[key] = patch(pageFrame, tonumber(key) * width) end
        return changes
    end
    local startId = tonumber(frame.key) * width
    local config = weatherRules
    local day, month, hour = date(frame)
    local air, icons, ground, cells = {}, script.list(), {}, {}
    local resume, point = frame.previous, {}
    local sites, read
    if not resume.sites then
        sites = {}
        if resume.surface then
            read = resume.surface:gmatch("(%S+) (%d)(%d)(%d) (%d+) (%d+) (%d+) (%d+) %d+ %-?%d+ %-?%d+ %-?%d+;")
        end
    end
    local projectNow = frame.remaining == 0
    local warming = phase == "warmup"
    local before = frame.before and frame.before[1]
    for slot, infrastructure in ipairs(frame.infrastructure) do
        local id = startId + slot
        local key = tostring(id)
        local cell
        if resume.sites then
            local change = warming and frame.air[key]
            cell = restore(resume, slot, id, point, change or before, change and 0 or (slot - 1) * airWidth)
        else
            point = site(id)
            if phase == "new_game" then
                local geography = frame.geography[slot]
                cell = vacant()
                cell.source_id = id
                cell.terrain, cell.sea = geography:sub(2), geography:sub(1, 1) ~= "0"
                cell.season, cell.night = season(point, day), night(point, month, hour)
                cell.pressure, cell.wind, cell.humidity = config.PRESSUREDEFAULT, 0, 0
                cell.temperature = target(cell, point, map.terrain[cell.terrain], config)
            elseif read then
                local terrain, sea, dark, pictureId, cloud, rain, mud, frozen = read()
                cell = legacyAir({
                    source_id = id, terrain = terrain, sea = sea == "1", night = dark == "1",
                    picture = pictureId ~= "0" and tonumber(pictureId) or nil, cloud = tonumber(cloud),
                    precipitation = tonumber(rain), mud = tonumber(mud), frozen = tonumber(frozen)
                }, frame.before[slot])
            else
                cell = resume[key]
            end
            sites[slot] = packSite(cell, point)
        end
        point.infrastructure = infrastructure
        if warming then
            update(cell, point, config)
        elseif phase == "provinces" then
            cell.night = night(point, month, hour)
            update(cell, point, config)
            cell.picture = picture(cell, config)
        elseif phase == "daily" or phase == "load" then
            cell.season = season(point, day)
            if phase == "load" then
                cell.night = night(point, month, hour)
                cell.direction, cell.picture = nil, nil
            end
        elseif phase ~= "new_game" then
            error("unknown weather phase")
        end
        if projectNow then
            project(cell, point, id, icons)
            cells[key] = cell
        end
        air[slot] = encode(cell)
        ground[slot] = surface(cell)
    end
    return { page = tonumber(frame.key), cells = cells, air = { concat(air) }, billboards = icons,
        resume = { surface = concat(ground), sites = resume.sites or concat(sites) } }
end

local function load(state)
    zones(state)
    state.effects = effects()
    state.addresses_ready = true
    state.remaining = 0
    return state
end

return {
    weather_addresses = addresses, weather_view = view, weather_unit_tail = unitTail,
    weather_start = start, weather_inputs = inputs, weather_step = weatherStep,
    weather_tile = tile, weather_load = load, weather_batches = function()
        local result = {}
        for index = 1, #map.high do
            result[index] = { batch = index }
        end
        result[#result + 1] = { batch = 0 }
        return result
    end
}
