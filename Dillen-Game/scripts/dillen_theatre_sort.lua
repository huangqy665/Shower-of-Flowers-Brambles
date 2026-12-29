#!lua binary64
local distance = require("dillen_map_distance")

local function membership(primary, secondary)
    local result = {}
    for _, values in ipairs({primary, secondary}) do
        for _, tag in ipairs(values) do result[tag] = true end
    end
    return result
end

local function partners(frame, controllers)
    local masters, actor = {}, nil
    for _, peer in ipairs(frame.peers) do
        masters[peer.tag] = peer.masters[1]
        for _, province in ipairs(peer.districts) do controllers[province] = peer.tag end
        if peer.tag == frame.actor then actor = peer end
    end
    local master, approved = masters[frame.actor], {}
    local coBelligerents = membership(actor.fellows, actor.partners)
    local enemies = membership(actor.attackers, actor.defenders)
    for _, peer in ipairs(frame.peers) do
        local tag = peer.tag
        approved[tag] = tag ~= "REB" and (tag == frame.actor or master == tag or masters[tag] == frame.actor
            or master and master == masters[tag] or coBelligerents[tag] and not enemies[tag])
    end
    return approved
end

local function home(unit, model)
    local transport = model.units[unit.carriers[1]]
    if transport then
        local bound = transport.route[1]
        if bound and model.territory[bound.id] then return bound.id end
        if transport.bases[1] then return transport.bases[1] end
    end
    local bound = unit.route[1]
    if unit.kind == "navy" and unit.loaded > 0 and bound and model.territory[bound.id] then return bound.id end
    if unit.bases[1] then return unit.bases[1] end
    if bound and model.territory[bound.id] then return bound.id end
    local here = unit.places[1]
    if here and model.territory[here.id] then return here.id end
    local start = bound or here
    if not start or start.id <= 0 then return end
    local place, least = start.id, 1000000
    local holder = model.controllers[start.id]
    for _, head in ipairs(model.heads) do
        if head.site then
            if start.area > 0 and model.partners[holder]
                and (holder == model.actor or head.focus[tostring(start.area)]) then return head.site end
            local squared = distance.squared(place, head.site)
            if squared then
                local length = math.floor(math.sqrt(squared))
                if length < least then place, least = head.site, length end
            end
        end
    end
    return place
end

local function postorder(units)
    local ordered, stack = {}, {}
    for position = #units, 1, -1 do
        local unit = units[position]
        if #unit.parents == 0 then stack[#stack + 1] = unit end
    end
    while #stack > 0 do
        local nextUnit = stack[#stack]
        if not nextUnit.visited then
            nextUnit.visited = true
            for position = #nextUnit.children, 1, -1 do stack[#stack + 1] = nextUnit.children[position] end
        else
            ordered[#ordered + 1] = nextUnit
            stack[#stack] = nil
        end
    end
    return ordered
end

local function sort(frame)
    local controllers = {}
    local model = {actor = frame.actor, heads = frame.heads, units = {}, territory = {}, controllers = controllers, partners = partners(frame, controllers)}
    local orders = script.list()
    table.sort(model.heads, function(left, right)
        if left.order == right.order then return left.id < right.id end
        return left.order < right.order
    end)
    for _, unit in ipairs(frame.units) do
        unit.children = {}
        model.units[unit.id] = unit
    end
    for _, head in ipairs(model.heads) do
        local source = model.units[head.id]
        local seat = source and source.places[1]
        head.site = seat and seat.id
        for _, id in ipairs(head.jurisdiction) do
            if model.territory[id] then return orders end
            model.territory[id] = head.id
        end
    end
    for _, unit in ipairs(frame.units) do
        unit.parent = model.units[unit.parents[1]]
        if unit.parent then unit.parent.children[#unit.parent.children + 1] = unit end
        unit.head = model.territory[home(unit, model) or 0]
    end
    local seen = {}
    for _, unit in ipairs(postorder(frame.units)) do
        if unit.kind ~= "theatre" and unit.head then
            local current, candidate = unit, not unit.parent and unit
            while current.parent and current.kind ~= "theatre" do
                if current.parent.head ~= unit.head then
                    candidate = current
                    break
                end
                current = current.parent
            end
            if candidate and not seen[candidate.id] and candidate.head
                and (candidate.kind ~= "air" or candidate.carrier_wings == 0)
                and candidate.parents[1] ~= candidate.head then
                seen[candidate.id] = true
                orders[#orders + 1] = { unit = candidate.id, head = candidate.head }
            end
        end
    end
    return orders
end

return { theatre_sort = sort }
