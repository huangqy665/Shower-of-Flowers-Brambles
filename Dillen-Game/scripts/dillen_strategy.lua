#!lua binary64
local floor = math.floor

local function incomplete(scope)
    local report = rawget(_G, "dillen_diagnostic")
    if report then report("strategy." .. scope, "missing_input") end
end

local function only(values)
    if values and #values == 1 then return values[1] end
end

local function month_index(frame, day)
    local year_days = 0
    for _, length in ipairs(frame.months) do year_days = year_days + length end
    local month = floor(day / year_days) * #frame.months
    day = day % year_days
    for _, length in ipairs(frame.months) do
        if day < length then return month end
        day = day - length
        month = month + 1
    end
end

local function great(profile)
    if profile.major then return true end
    local base = only(profile.base)
    if base then return floor(base) > 100 end
end

local function prune(frame)
    local result = { changed = false, targets = script.list() }
    local today = month_index(frame, floor(frame.hour / frame.day))
    local actor = great(frame)
    local last, earliest, latest
    for index, row in ipairs(frame.rows) do
        local peer = only(row.peers)
        if not peer then incomplete("prune.peer") return script.list() end
        row.month = month_index(frame, floor(row.order.since / frame.day))
        row.great = great(peer)
        if row.great then last = index end
    end
    for index = last or 1, #frame.rows do
        local row = frame.rows[index]
        if row.great ~= false then
            earliest = math.min(earliest or row.month, row.month)
            latest = math.max(latest or row.month, row.month)
        end
    end
    for _, row in ipairs(frame.rows) do
        if actor ~= false and not row.great and latest and #frame.rows > 1
            and (latest - row.month > 1 or today - row.month > 3) then
            if actor == nil or row.great == nil or not last then incomplete("prune.industry") return script.list() end
            if earliest - row.month <= 1 and today - row.month <= 3 then incomplete("prune.date") return script.list() end
            result.changed = true
        else
            result.targets[#result.targets + 1] = row.order
        end
    end
    return { result }
end

local function pact_blocks(frame, pact)
    if pact.early then return true end
    if pact.breakable then return false end
    if not pact.recorded or not pact.balance then return nil end
    local year = 0
    for _, length in ipairs(frame.months) do year = year + length end
    local day = floor(frame.hour / frame.day)
    local measured_since = (day - (day % year) % 7) * frame.day
    if pact.measured >= math.max(pact.start, measured_since) and pact.measured <= frame.hour then return true end
end

local function truce(frame, facts)
    local last = facts.last
    if last < 0 then
        if facts.bookmark == frame.origin then
            if facts.opening == "known_none" then return false end
            if facts.opening == "known_date" then last = facts.previous end
        elseif facts.opening == "" and frame.evidence == frame.origin then
            local epoch = frame.epoch >= 0 and frame.epoch <= frame.origin and frame.epoch or frame.origin
            if frame.hour - epoch >= 2400 then return false end
        end
    end
    if last >= 0 and last <= frame.hour then return frame.hour - last < 2400 end
end

local function neutrality_blocks(frame, facts)
    local lower, upper = frame.minimum, frame.maximum
    if frame.neutrality < 0 or frame.neutrality_base ~= floor(frame.neutrality * 1000 + 0.5)
        or frame.as_of ~= floor(frame.hour / frame.day) or lower < 0 or lower > upper or upper > 100000 then
        return nil
    end
    local ceiling = math.max(0, facts.felt, facts.reverse)
    if facts.cores then ceiling = ceiling + floor(defines.diplomacy.NEUT_REDUCTION_AT_CLAIMS * 1000) end
    if #frame.factions > 0 then
        local modifier = only(frame.modifiers)
        if not modifier or #frame.factions ~= 1 then return nil end
        ceiling = ceiling + floor(modifier * 1000 + 0.5)
    end
    local lowest = ceiling
    if facts.remote == 1 then
        lowest = ceiling - floor(defines.diplomacy.NEUT_INCREASE_DIFF_CONTINENT * 1000)
        if facts.continents_known == 1 then ceiling = lowest end
    end
    if lower > math.max(0, ceiling) then return true end
    if upper <= math.max(0, lowest) then return false end
end

local function declaration(frame)
    local facts = frame.facts
    if frame.tag == facts.tag or facts.owned == 0 or facts.kind ~= "country" or facts.at_war
        or facts.allied or not facts.clear or not facts.diplomat or facts.master_at_peace > 0
        or only(facts.overlords) == frame.tag or (#frame.masters == 1 and frame.masters[1] ~= facts.tag) then
        return "blocked"
    end
    if frame.influence >= 0 and frame.influence < defines.diplomacy.WARDEC_INFLUENCE_COST then return "blocked" end
    local neutral, recent = neutrality_blocks(frame, facts), truce(frame, facts)
    if neutral or recent then return "blocked" end
    local unknown
    for _, group in ipairs({ facts.pact, facts.masters, facts.allies, facts.leaders }) do
        for _, pact in ipairs(group) do
            local protected = pact_blocks(frame, pact)
            if protected then return "blocked" end
            if protected == nil then unknown = "pact" end
        end
    end
    if frame.influence < 0 or #facts.overlords > 1 or #frame.masters > 1 then unknown = "country" end
    if recent == nil then unknown = "truce" end
    if neutral == nil then unknown = "neutrality" end
    if unknown then
        incomplete("declaration." .. unknown)
        return "incomplete"
    end
    return "selectable"
end

local function stands(frame, row)
    if #row.peers == 0 then return false end
    local peer = only(row.peers)
    if not peer then incomplete("recheck.peer") return true end
    if (peer.owned == 0 and not peer.exile) or only(peer.masters) == frame.tag
        or (#frame.factions == 1 and frame.factions[1] == only(peer.factions)) then return false end
    if row.order.decision ~= "" then
        local potential = only(row.potential)
        if potential == nil then incomplete("recheck.potential") end
        return potential ~= false
    end
    if peer.owned == 0 or row.order.tag == frame.tag then return false end
    local blocked = only(peer.blocked)
    if blocked == nil then incomplete("recheck.declaration") end
    return blocked ~= true
end

local function recheck(frame)
    local changes, kept = script.list(), script.list()
    for _, row in ipairs(frame.rows) do
        if stands(frame, row) then kept[#kept + 1] = row.order end
    end
    if #kept < #frame.rows then changes[1] = { targets = kept } end
    return changes
end

local function raw(value)
    return floor(value * 1000 + 0.5)
end

local function ratio(actual, maximum)
    if maximum == 0 then return -1 end
    return floor(actual * 1000 / maximum)
end

local function strength(province, frame)
    local total = 0
    for _, unit in ipairs(province.units) do
        if not frame or unit.ready_at <= frame.hour then
            local held, power, organisation = 0, 0, 0
            for _, brigade in ipairs(unit.brigades) do
                local current = only(brigade.strength)
                if not current or current < 0 then return nil end
                held = held + raw(current)
                if frame then
                    local state = only(brigade.fitness)
                    if not state or state.organisation < 0 or state.maximum < 0 or state.ceiling < 0 then return nil end
                    local maximum = raw(state.maximum)
                    if state.reserve and not frame.war and not frame.mobilized then
                        local penalty = only(frame.penalties)
                        if not penalty then return nil end
                        maximum = floor(maximum * raw(1 + penalty) / 1000)
                    end
                    power = power + ratio(raw(current), maximum)
                    organisation = organisation + ratio(raw(state.organisation), raw(state.ceiling))
                end
            end
            local fit = #unit.brigades * 990
            if not frame or (power >= fit and organisation >= fit) then total = total + held end
        end
    end
    return total
end

local function ready(frame, row, peer)
    local front, empty, ours, enemy = 0, 0, 0, 0
    local visited, counted = {}, {}
    local roads = only(frame.roads)
    local unknown = false
    for _, province in ipairs(peer.contacts) do
        if not roads then incomplete("readiness.infrastructure") return nil end
        if not visited[province.id] and province.infra * raw(roads) > 100 then
            visited[province.id] = true
            local facing = false
            for _, other in ipairs(province.opposite) do
                if other.infra * raw(roads) > 100 then
                    facing = true
                    if not counted[other.id] then
                        counted[other.id] = true
                        local held = strength(other)
                        if held then enemy = enemy + held else unknown = true end
                    end
                end
            end
            if facing then
                front = front + 1
                local held = strength(province, frame)
                if held then
                    if held == 0 then empty = empty + 1 end
                    ours = ours + held
                else
                    unknown = true
                end
            end
        end
    end
    local due = floor(row.order.since / frame.day)
    local month = month_index(frame, due)
    for offset = 0, 2 do due = due + frame.months[(month + offset) % #frame.months + 1] end
    if due <= floor(frame.hour / frame.day) then
        if frame.tag == frame.short_front and front < 4 then return true end
        enemy = floor(enemy * 660 / 1000)
    end
    if front > 0 and floor(empty * 1000 / front) > 300 then return false end
    if not unknown then return enemy <= ours end
    incomplete("readiness.units")
end

local function walk(frame)
    local orders = script.list()
    local waiting, uncertain = false, false
    local reviewed, readiness = {}, {}
    for _, row in ipairs(frame.rows) do
        local peer = only(row.peers)
        if not peer then incomplete("walk.peer") return orders end
        if peer.access > 0 then
            if not uncertain then orders[1] = { action = "renounce_access", tag = row.order.tag } end
            return orders
        end
        if peer.neighbour > 0 then
            reviewed[row] = true
            readiness[row] = ready(frame, row, peer)
            if readiness[row] then
                waiting = false
                break
            end
            waiting = true
            if readiness[row] == nil then uncertain = true end
        end
    end
    if waiting then return orders end
    for _, row in ipairs(frame.rows) do
        local peer = only(row.peers)
        if peer and not reviewed[row] then readiness[row] = ready(frame, row, peer) end
        if readiness[row] then
            local order = row.order
            if order.decision ~= "" then
                orders[#orders + 1] = { action = "decision", tag = order.tag, decision = order.decision }
            elseif not peer.preferred or #peer.preferred > 1 then
                incomplete("walk.goal")
            else
                local limited = order.limited or peer.limited
                orders[#orders + 1] = {
                    action = limited and "declare_limited_war" or "declare_war",
                    tag = order.tag, goal = peer.preferred[1] or "conquer", hour = frame.hour
                }
            end
        end
    end
    return orders
end

return {
    strategy_declaration = declaration,
    strategy_recheck = recheck,
    strategy_prune = prune,
    strategy_walk = walk
}
