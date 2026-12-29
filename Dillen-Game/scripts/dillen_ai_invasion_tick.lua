#!lua binary64
local geometry = require("dillen_weather_map")
local waters = require("dillen_marine").waters
local squared = require("dillen_map_distance").squared
local floor, sqrt, trunc = math.floor, math.sqrt, math.modf
local excluded = {}
for _, id in ipairs(geometry.black_sea) do excluded[id] = true end
for _, id in ipairs(geometry.baltic) do excluded[id] = true end

local function areaOf(m, id)
    local cell = m.cells[id]
    return cell and m.areas[cell.area]
end

local function enemy(m, tag)
    local holder = m.peers[tag]
    return tag ~= m.actor and (tag == "REB" or holder and holder.enemy)
end

local function friendly(m, tag)
    local holder = m.peers[tag]
    return tag == m.actor or holder and holder.friendly
end

local function favoured(m, area)
    local germany, soviets = m.peers.GER, m.peers.SOV
    return germany and germany.home == area.id and m.peers[m.actor].prunes and soviets
        and (soviets.surrender and soviets.surrender > 200 or soviets.manpower and soviets.manpower < 100)
end

local function surroundings(m, cell)
    local value, count, straitsOnly = 0, 0, true
    for _, id in ipairs(cell.adjacent) do
        local beside = m.cells[id]
        if beside and beside.area > 0 and enemy(m, beside.tag) then
            count = count + 1
            if not cell.crossings or not cell.crossings[id] then straitsOnly = false end
            value = value + beside.naval
            if cell.outlet > 0 and beside.outlet == cell.outlet then
                value = value + (2000 - beside.defence) * 20 + 2000 * beside.points
                local holder = m.peers[beside.tag]
                if holder and holder.capital == id then value = value + 10000 end
            end
        end
    end
    local score = -trunc(value / 2) - count * 1000
    if straitsOnly and count > 0 then score = score + 10000000 end
    return score
end

local function landingScore(m, cell, objectives, preferred)
    local distance, requested = 0, false
    for _, aim in ipairs(objectives) do
        local square = squared(cell.id, aim)
        if not square then return end
        distance = distance + floor(sqrt(square)) * 1000
        if aim == cell.id then requested = true end
    end
    if #objectives > 0 then distance = floor(distance / #objectives) end
    if requested then distance = floor(distance / 10) end
    local score = distance - trunc(cell.capacity / 1000) * 10000 + surroundings(m, cell)
        - (2000 - cell.defence) * 20 + cell.defence * 34 - 2000 * cell.points
    if preferred then
        score = score < 0 and score * 2 or trunc(score / 2)
        if cell.owner == "FRA" then
            score = score < 0 and trunc(score * 5 / 4) or trunc(score * 3 / 4)
        end
    end
    local holder = m.peers[cell.tag]
    if holder and holder.capital == cell.id then score = score - 20000 end
    return score
end

local function fromCapital(m, home, id)
    for _, port in ipairs(home.ports) do
        if m.distance(port, id) >= 0 and m.open(port, id) then return true end
    end
    return false
end

local function pick(m, area, plan)
    if not m.naval then return 0 end
    local home = m.areas[m.peers[m.actor].home]
    if not home or #home.ports == 0 then return 0 end
    local lead
    if plan then
        for _, key in ipairs(plan.fleets) do
            local fleet = m.units[key]
            if fleet and not fleet.removed and fleet.capacity > 0 then
                lead = fleet
                break
            end
        end
        if not lead then return 0 end
    end
    local objectives, occupied = {}, {}
    for _, id in ipairs(m.priority) do
        local cell = m.cells[id]
        if cell and cell.area == area.id then objectives[#objectives + 1] = id end
    end
    for _, other in ipairs(m.plans) do
        if other ~= plan then
            occupied[other.objective] = (occupied[other.objective] or 0) + 1000000
        end
    end
    local preferred = favoured(m, area)
    local best, least = 0, 1000000000
    for _, id in ipairs(area.ids) do
        local cell = m.cells[id]
        if cell and cell.coastal and cell.naval >= 1000 and not excluded[cell.outlet]
            and (#area.ids == 1 or cell.defence <= 5000 or #objectives > 0) then
            local score = landingScore(m, cell, objectives, preferred)
            if score then
                score = score + (occupied[id] or 0)
                if score < least and (not lead or m.enter(lead, id)) and fromCapital(m, home, id) then
                    best, least = id, score
                end
            end
        end
    end
    return best
end

local function issue(orders, action, key, target, other)
    orders[#orders + 1] = {action = action, unit = key, target = target or 0, other = other or ""}
end

local function retain(m, plan, keys, land)
    local count = 0
    for _, key in ipairs(keys) do
        local unit = m.units[key]
        if unit and not unit.removed and (not land or unit.owner == m.actor) then
            count = count + 1
            keys[count] = key
            if not m.taken[key] then m.taken[key] = plan end
        elseif m.taken[key] == plan then
            m.taken[key] = nil
        end
    end
    for index = #keys, count + 1, -1 do keys[index] = nil end
end

local function canWalk(m, plan, unit, target, embark)
    if unit.carrier or unit.location <= 0 or waters[unit.location] then return false end
    local here = areaOf(m, unit.location)
    if unit.location == plan.objective or here and here == target then return true end
    if not here or not target or here == embark or here.id == m.peers[m.actor].home then return false end
    for _, seed in ipairs(here.neighbors) do
        if seed == target.id then return true end
    end
    return false
end

local function over(m, plan, target)
    if #plan.fleets == 0 or #plan.land == 0 then return true end
    local embark = areaOf(m, plan.embark)
    local walking, smallest = true, math.huge
    for _, key in ipairs(plan.land) do
        local unit = m.units[key]
        if walking and not canWalk(m, plan, unit, target, embark) then walking = false end
        if unit.weight < smallest then smallest = unit.weight end
    end
    if walking then return true end
    local capacity = 0
    for _, key in ipairs(plan.fleets) do capacity = capacity + m.units[key].capacity end
    if capacity < smallest then return true end
    local cell = m.cells[plan.objective]
    if not cell or not enemy(m, cell.tag) and not friendly(m, cell.tag) then return true end
    local fleet = m.units[plan.fleets[1]]
    if #plan.fleets == 1 and fleet.order == "invasion" and fleet.passengers > 0 and m.enemiesAt(fleet.target) then
        for _, key in ipairs(plan.land) do
            local unit = m.units[key]
            if unit.strength < 330 or unit.organisation < 330 then return true end
        end
    end
    return false
end

local function embarkationPort(m, plan, target)
    local home, limit = m.peers[m.actor].home, m.threatened and 1000 or 2000
    local present = {}
    if #plan.land <= 5 then
        for _, key in ipairs(plan.land) do
            local cell = m.cells[m.units[key].location]
            if cell then present[cell.area] = true end
        end
    end
    local best, least = 0, math.huge
    for _, seed in ipairs(m.ordered) do
        local area = m.areas[seed]
        if area ~= target and #area.ports > 0 and friendly(m, area.tag) then
            local holder = m.peers[area.tag]
            local weight = area.hot and (holder and holder.home == seed and 2 or 4) or 1
            if not present[seed] then weight = weight * 3 end
            for _, port in ipairs(area.ports) do
                local distance = m.distance(port, plan.objective)
                if distance >= 0 and distance <= limit and m.open(port, plan.objective) then
                    local cell = m.cells[port]
                    local base = 1500 - (m.naval and trunc(cell.naval / 10) or 0)
                    if cell.front then base = base * 10 end
                    if area.tag == m.actor then base = trunc(base * 3 / 10) end
                    if seed == home then base = trunc(base * 3 / 4) end
                    local score = base * weight * math.max(distance, 1000)
                    if score < least then best, least = port, score end
                end
            end
        end
    end
    return best
end

local function march(m, plan, orders)
    local rendezvous, waiting, requests = plan.rendezvous, false, {}
    for _, key in ipairs(plan.land) do
        local unit = m.units[key]
        if not unit.carrier then
            local destination = unit.orderDestination
            if not destination and (unit.moving or unit.destination ~= unit.location) then
                destination = unit.destination
            end
            if destination == rendezvous then waiting = true end
            if unit.location > 0 and not waters[unit.location] then
                if unit.location == rendezvous then
                    issue(orders, "stage", key, rendezvous)
                elseif (unit.movementDestination or unit.destination) ~= rendezvous and m.canMarch(unit, rendezvous) then
                    issue(orders, "march", key, rendezvous)
                    requests[#requests + 1] = key
                end
            end
        end
    end
    return waiting, requests
end

local function cleanup(m, plan, orders)
    for _, key in ipairs(plan.fleets) do
        local fleet = m.units[key]
        if fleet and not fleet.removed then
            if fleet.cargo and not waters[fleet.location] then
                for _, passenger in ipairs(fleet.cargo) do issue(orders, "unload", passenger) end
            end
            if fleet.base and fleet.base > 0 then issue(orders, "rebase", key, fleet.base) end
        end
    end
    for _, members in ipairs({plan.land, plan.fleets}) do
        for _, key in ipairs(members) do
            if m.taken[key] == plan then issue(orders, "release", key) end
        end
    end
end

local function canLand(m, keys)
    for _, key in ipairs(keys) do
        local unit = m.units[key]
        if unit and unit.owner == m.actor and unit.canLand then return true end
    end
    return false
end

local function departure(m, plan, fleet)
    if plan.rendezvous ~= plan.embark then return {action = "transport", target = plan.embark} end
    if fleet.location ~= plan.embark or fleet.moving then return end
    local area = areaOf(m, plan.objective)
    if not area or not canLand(m, fleet.cargo) then return {cancel = true} end
    local landing = m.pick(area, plan)
    if landing <= 0 then return {cancel = true, failed = area.id, tag = area.tag} end
    return {action = "invasion", target = landing}
end

local function launch(plan, decision, orders, state)
    if decision.action == "transport" then
        plan.rendezvous = decision.target
    else
        plan.objective = decision.target
        state.replan = true
    end
    issue(orders, decision.action, plan.fleets[1], decision.target)
end

local function sail(m, plan, result, waiting, requests)
    local orders, rendezvous, arrived = result.orders, plan.rendezvous, {}
    for _, key in ipairs(plan.fleets) do
        local fleet = m.units[key]
        if fleet.passengers == 0 and fleet.order ~= "invasion" and fleet.order ~= "transport" then
            if fleet.order ~= "none" and fleet.order ~= "move" then
                issue(orders, "halt", key, rendezvous)
            elseif fleet.location == rendezvous then
                if not fleet.moving then arrived[#arrived + 1] = key end
            elseif fleet.destination ~= rendezvous then
                issue(orders, "move", key, rendezvous)
            end
        end
    end
    for index = 2, #arrived do issue(orders, "join", arrived[index], 0, arrived[1]) end
    if #plan.fleets > 1 then return false end
    local fleet = m.units[plan.fleets[1]]
    local boarding = fleet.location == rendezvous and not fleet.moving and fleet.order == "none"
    if boarding then
        if not canLand(m, plan.land) then return true end
        local loaded = false
        for _, key in ipairs(plan.land) do
            local unit = m.units[key]
            if not unit.carrier and unit.location == rendezvous and m.canCarry(fleet, unit) then
                issue(orders, "load", key, 0, fleet.key)
                loaded = true
            end
        end
        if loaded or waiting then return false end
    end
    if fleet.passengers == 0 or fleet.order == "invasion" then return false end
    local decision = departure(m, plan, fleet)
    if not decision then return false end
    if boarding and #requests > 0 then
        for _, key in ipairs(requests) do
            result.marches[key] = {port = rendezvous, fleet = fleet.key}
        end
        if decision.cancel then
            decision.orders = script.list()
            cleanup(m, plan, decision.orders)
        end
        result.departures[fleet.key] = decision
        return false
    end
    if decision.cancel then
        if decision.failed then m.failed[decision.failed] = true end
        return true
    end
    launch(plan, decision, orders, result)
    return false
end

local function run(m, plan, target, result)
    if over(m, plan, target) then return true end
    local port = m.cells[plan.embark]
    if plan.embark <= 0 or not port or not friendly(m, port.tag) then
        local chosen = embarkationPort(m, plan, target)
        if chosen <= 0 then return true end
        plan.embark, plan.rendezvous = chosen, chosen
    end
    local waiting, requests = march(m, plan, result.orders)
    return sail(m, plan, result, waiting, requests)
end

local function tick(m)
    local result = {orders = script.list(), replan = false, marches = {}, departures = {}}
    if #m.plans == 0 then return result end
    local runsUnits = m.runsUnits
    if runsUnits == nil then runsUnits = m.actor ~= m.player end
    local ranked
    if runsUnits and m.ranked then
        ranked = {}
        for _, entry in ipairs(m.ranked) do
            local seed = type(entry) == "table" and entry.area or entry
            local area = m.areas[seed]
            if area then
                ranked[seed] = true
                for _, neighbor in ipairs(area.neighbors) do ranked[neighbor] = true end
            end
        end
    end
    local kept = script.list()
    for _, plan in ipairs(m.plans) do
        retain(m, plan, plan.land, true)
        retain(m, plan, plan.fleets, false)
        local area = areaOf(m, plan.objective)
        local dropped = plan.finished or runsUnits and (not area or ranked and not ranked[area.id])
        local start = #result.orders
        if dropped or run(m, plan, area, result) then
            for index = #result.orders, start + 1, -1 do result.orders[index] = nil end
            cleanup(m, plan, result.orders)
        else
            kept[#kept + 1] = plan
        end
    end
    m.plans = kept
    return result
end

local function departures(input)
    local state, pending = input.state, input.departures
    for _, key in ipairs(input.accepted) do
        pending[input.marches[key].fleet] = nil
    end
    local orders, kept = script.list(), script.list()
    for _, plan in ipairs(state.plans) do
        local decision = pending[plan.fleets[1]]
        if decision and decision.cancel then
            if decision.failed then state.failed[tostring(decision.failed)] = decision.tag end
            for _, order in ipairs(decision.orders) do
                if order.action == "release" then state.taken[order.unit] = nil end
                orders[#orders + 1] = order
            end
            state.replan = true
        else
            if decision then launch(plan, decision, orders, state) end
            kept[#kept + 1] = plan
        end
    end
    state.plans, state.active, state.has_failed = kept, #kept > 0, next(state.failed) ~= nil
    return {state = state, orders = orders}
end

return {tick = tick, pick = pick, departures = departures}
