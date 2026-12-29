#!lua binary64
local marine = require("dillen_marine")
local distance = require("dillen_map_distance")
local floor = math.floor

local function formationOrder(key)
    local prefix, suffix = key:match("^(dillen%.force%.%x+%.%x+%.0)%.([%d%.]+)$")
    if not prefix then return key end
    return prefix .. "." .. suffix:gsub("%d+", function(number) return string.format("%010d", tonumber(number)) end)
end

local function share(value, limit)
    local maximum = floor(limit * 1000 + 0.5)
    if maximum <= 0 then return 1000 end
    return floor(floor(value * 1000 + 0.5) * 1000 / maximum)
end

local function inspect(fleet, members, plan)
    if fleet.capacity < 1 or #fleet.parts == 0 or #fleet.carrier > 0 then return false end
    local strength, organisation, load = 0, 0, 0
    for _, ship in ipairs(fleet.parts) do
        if ship.strength <= 0 or ship.full < 0 or ship.most < 0 then return false end
        local health = share(ship.strength, ship.full)
        local readiness = share(ship.organisation, ship.most)
        if #fleet.cargo == 0 and (ship.transport and health < 500 or
            not ship.transport and (health < 750 or readiness < 500)) then return false end
        strength = strength + health
        organisation = organisation + readiness
    end
    local counted = {}
    for _, id in ipairs(fleet.cargo) do
        local unit = members[id]
        if not unit or counted[id] or unit.kind == "navy" or unit.site ~= plan.embark
            or unit.status ~= "embarked" or #unit.carrier ~= 1 or unit.carrier[1] ~= fleet.id
            or plan.targets[id] ~= plan.debark or unit.weight < 0 then return false end
        counted[id] = true
        load = load + unit.weight
    end
    fleet.free = fleet.capacity - load
    fleet.strength = floor(strength / #fleet.parts)
    fleet.organisation = floor(organisation / #fleet.parts)
    return fleet.free >= 0
end

local function hours(unit, embark)
    if unit.site == embark then return 0 end
    local squared = distance.squared(unit.site, embark)
    local speed = math.huge
    if unit.strategic then
        speed = unit.speed
    else
        for _, brigade in ipairs(unit.parts) do speed = math.min(speed, brigade.speed) end
    end
    if not squared or speed <= 0 or speed == math.huge then return math.huge end
    return floor(math.sqrt(squared)) / speed
end

local function sail(orders, plan, hostile, waiting, present)
    for _, fleet in ipairs(present) do
        if #fleet.cargo > 0 then
            local hold = false
            for _, unit in ipairs(waiting) do
                if hostile or unit.weight <= fleet.free and hours(unit, plan.embark) <= 50 then
                    hold = true
                    break
                end
            end
            if not hold then orders[#orders + 1] = {kind = "sail", unit = fleet.id} end
        end
    end
end

local function board(orders, plan, waiting, present, away)
    local troops, available = 0, 0
    for _, fleet in ipairs(present) do available = available + fleet.free end
    for _, unit in ipairs(waiting) do
        troops = troops + unit.weight
        if unit.idle then
            if unit.site ~= plan.embark then
                orders[#orders + 1] = {kind = "march", unit = unit.id}
            else
                for _, fleet in ipairs(present) do
                    if unit.weight <= fleet.free then
                        orders[#orders + 1] = {kind = "load", unit = unit.id, carrier = fleet.id}
                        fleet.free = fleet.free - unit.weight
                        break
                    end
                end
            end
        end
    end
    if troops <= available or #away == 0 then return end
    local routes = marine.distances(plan.embark, math.huge)
    local candidates = {}
    for _, fleet in ipairs(away) do
        local length = routes[fleet.site]
        if length and length > 0 and fleet.organisation >= 10 then
            fleet.score = floor(((2000 - fleet.strength - fleet.organisation) * 2 + 1000) * length / 1000)
            candidates[#candidates + 1] = fleet
        end
    end
    table.sort(candidates, function(left, right)
        if left.score ~= right.score then return left.score < right.score end
        return left.rank < right.rank
    end)
    for _, fleet in ipairs(candidates) do
        if troops <= available then break end
        orders[#orders + 1] = {kind = "pickup", unit = fleet.id}
        available = available + fleet.free
    end
end

local function sealift(frame)
    local orders, plan = script.list(), frame.plan
    if not plan or not plan.embark or not plan.debark or plan.embark <= 0 or plan.debark <= 0
        or plan.embark == plan.debark or not plan.targets then return orders end
    local roster, waiting, present, away = {}, {}, {}, {}
    for id, member in pairs(frame.members) do
        member.id = id
        member.position = formationOrder(member.key)
        roster[#roster + 1] = member
    end
    table.sort(roster, function(left, right)
        if left.position ~= right.position then return left.position < right.position end
        return left.id < right.id
    end)
    for rank, unit in ipairs(roster) do
        unit.rank = rank
        unit.idle = (unit.status == "idle" or unit.status == "arrived") and unit.mission == "none"
            and unit.order == "none" and not unit.strategic and #unit.route == 0
        if unit.kind == "navy" then
            if unit.idle and inspect(unit, frame.members, plan) then
                if unit.site == plan.embark then
                    present[#present + 1] = unit
                elseif #unit.cargo == 0 then
                    away[#away + 1] = unit
                end
            end
        elseif plan.targets[unit.id] == plan.debark and unit.weight >= 0 and #unit.carrier == 0
            and #unit.cargo == 0 then
            local destination = unit.route[#unit.route]
            if unit.idle or unit.status == "moving" and destination and (destination.id == plan.embark
                or frame.phase == "sail" and destination.area > 0 and destination.area == frame.embark_area) then
                waiting[#waiting + 1] = unit
            end
        end
    end
    if frame.arriving and frame.arriving ~= "scheduled" then
        local passenger = frame.members[frame.arriving]
        if not passenger or passenger.site ~= plan.embark or plan.targets[passenger.id] ~= plan.debark then
            return orders
        end
        if frame.phase == "board" then
            for _, unit in ipairs(waiting) do
                if unit == passenger and unit.status == "arrived" and unit.idle then
                    board(orders, plan, {unit}, present, {})
                    break
                end
            end
        elseif frame.phase == "sail" and #passenger.carrier == 1 then
            for _, fleet in ipairs(present) do
                if passenger.carrier[1] == fleet.id then
                    sail(orders, plan, frame.hostile, waiting, {fleet})
                    break
                end
            end
        end
    elseif frame.phase == "board" then
        board(orders, plan, waiting, present, away)
    elseif frame.phase == "sail" then
        sail(orders, plan, frame.hostile, waiting, present)
    end
    return orders
end

return {ai_sealift_board = sealift}
