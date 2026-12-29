#!lua binary64
local geography = require("dillen_map_distance")
local terrain = require("dillen_weather_map")
local floor, min, max = math.floor, math.min, math.max
local north, rows = {}, {}
for id, site in ipairs(terrain.sites) do
    local horizontal, vertical = site:match("^(%d+) (%d+) ")
    horizontal, vertical = tonumber(horizontal), tonumber(vertical)
    if horizontal and vertical and horizontal > 0 and vertical > 0 then
        north[id] = vertical
        rows[vertical] = rows[vertical] or {}
        local row = rows[vertical]
        row[#row + 1] = id
    end
end

local function raw(value)
    return floor(value * 1000 + 0.5)
end

local function radius(level, visibility)
    local reach = floor(level * floor(raw(defines.military.RADAR_RANGE) * visibility / 1000) / 1000)
    return floor(250000 * reach / 1000000)
end

local function passiveCells(cells, site)
    local limit = radius(site.level, 1000)
    local span = floor(limit / 4)
    for row = max(1, north[site.id] - span), min(terrain.height, north[site.id] + span) do
        if rows[row] then
            for _, target in ipairs(rows[row]) do
                if geography.squared(target, site.id) < limit * limit then cells[tostring(target)] = true end
            end
        end
    end
end

local function registered(before, tag, level)
    if not before or before.tag ~= tag then return level > 0 end
    if before.level == level then return before.registered end
    if before.level < 1000 and level > 0 then return true end
    if before.level > 0 and level < 1000 then return false end
    return before.registered
end

local function stations(frame)
    local active, pending, cells = script.list(), {}, {}
    if frame.rebuild == 0 then return { active = active, cells = cells } end
    local applied = {}
    for _, site in ipairs(frame.sites) do
        local key = tostring(site.id)
        local holder = #site.holders == 1 and site.holders[1]
        if holder and site.owned == 1 and site.level >= 0 then
            local listed = registered(frame.previous[key], holder.tag, site.level)
            applied[key] = { tag = holder.tag, level = site.level, registered = listed }
            if listed and site.level > 0 and site.located and north[site.id] and holder.listening == 1 then
                local network = pending[holder.tag]
                if not network then
                    network = { tag = holder.tag, position = holder.position, decryption = raw(holder.decryption),
                        land = holder.land, naval = holder.naval, members = {}, sites = script.list() }
                    for _, partner in ipairs(holder.partners) do network.members[partner] = true end
                    for _, member in ipairs(holder.faction) do network.members[member] = true end
                    pending[holder.tag] = network
                    active[#active + 1] = network
                end
                network.sites[#network.sites + 1] = { id = site.id, level = site.level }
                passiveCells(cells, site)
            end
        end
    end
    table.sort(active, function(first, second) return first.position < second.position end)
    return { active = active, applied = applied, cells = cells }
end

local function firstRadio(parts)
    local first, uniform, ordered = nil, true, true
    for _, part in ipairs(parts) do
        if part.line < 0 or part.column < 0 then ordered = false end
        if first and part.strength ~= first.strength then uniform = false end
        if not first or part.line < first.line or (part.line == first.line and part.column < first.column) then
            first = part
        end
    end
    if not first then return 1000 end
    if not uniform then
        if not ordered then return nil end
        for _, part in ipairs(parts) do
            if part.line == first.line and part.column == first.column and part.strength ~= first.strength then
                return nil
            end
        end
    end
    return raw(first.strength)
end

local function visibility(frame, controller)
    if not controller or not frame.current.units or #frame.current.units == 0 then return 1000 end
    local strength = 1000
    for _, parts in ipairs(frame.transmitters) do
        local signal = firstRadio(parts)
        if not signal then return nil end
        strength = max(strength, signal)
    end
    local technology = max(100, floor(raw(controller.radio) / 100))
    return 1000 + floor(floor(strength * technology / 1000) * raw(defines.military.BASE_RADIO_STRENGTH) / 1000)
end

local function raise(levels, tag, value)
    if value > (levels[tag] or 0) then levels[tag] = min(9, value) end
end

local function nearby(levels, source, encryption, rebuild)
    if not source.units or (rebuild and source.sea == 1) then return end
    for _, unit in ipairs(source.units) do
        local owner = unit.owners[1]
        if owner and owner.tag ~= source.holders[1] then
            local step = 0
            if encryption and owner.ready == 1 then
                local lead = raw(owner.decryption) - encryption
                if lead == 0 then step = 1
                elseif lead > 0 then step = rebuild and max(2, floor(lead / 100) + 1) or 2 end
            end
            raise(levels, owner.tag, 2 + step)
        end
    end
end

local function present(levels, source)
    for _, unit in ipairs(source.units or {}) do
        for _, grant in ipairs(unit.grants) do raise(levels, grant.tag, grant.level) end
        local owner = unit.owners[1]
        if owner and owner.tag ~= source.holders[1] then
            local full = source.sea == 0 or source.battle == 1 or unit.tracking == 1
            raise(levels, owner.tag, full and 9 or 2)
        end
    end
end

local function scan(frame, levels, controller, encryption)
    local received, radar = {}, {}
    if not encryption or not frame.located or not north[frame.id] then return radar end
    local strength
    for _, network in ipairs(frame.networks) do
        local tag = network.tag
        local lead = network.decryption - encryption
        local step = lead < 0 and -1 or (lead == 0 and 0 or max(1, floor(lead / 100)))
        local boost = frame.sea == 1 and network.naval or network.land
        local near = max(0, min(8, 2 + step + boost))
        local known = max(levels[tag] or 0, received[tag] or 0)
        if controller and (controller.tag == tag or network.members[controller.tag]) then known = 9 end
        for _, sponsor in ipairs(frame.sponsors) do
            if sponsor == tag or network.members[sponsor] then known = 9 end
        end
        if known < near then
            for _, neighbor in ipairs(frame.borders) do
                if neighbor == tag or network.members[neighbor] then known = max(known, 3) end
            end
        end
        if known < near then
            strength = strength or visibility(frame, controller)
            if not strength then return radar end
            for _, site in ipairs(network.sites) do
                local limit = radius(site.level, strength)
                if geography.squared(frame.id, site.id) < limit * limit then
                    radar[tag] = { level = near, site = site.id }
                    for recipient in pairs(network.members) do raise(received, recipient, near) end
                    break
                end
            end
        end
    end
    return radar
end

local function observe(frame)
    local rebuild = frame.rebuild == 1
    local controller = frame.controllers[1]
    local encryption
    if not controller then encryption = 0
    elseif controller.ready == 1 then encryption = raw(controller.encryption) end
    local levels = {}
    if not rebuild then
        for tag, value in pairs(frame.previous) do levels[tag] = value end
    end
    if frame.sea == 0 then
        for _, source in ipairs(frame.neighbors) do nearby(levels, source, encryption, rebuild) end
    end
    if rebuild or frame.asked == 1 then present(levels, frame.current) end
    return { retained = levels, radar = scan(frame, levels, controller, encryption) }
end

local function provinceIntel(frame)
    if frame.mode == "stations" then return stations(frame) end
    assert(frame.mode == "observe")
    return observe(frame)
end

return { province_intel_pass = provinceIntel }
