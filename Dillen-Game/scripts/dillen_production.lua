#!lua binary64
local scale = 32768
local priorities = {
    [0] = { 2, 1, 4, 5, 3, 6 },
    { 1, 2, 4, 3, 5, 6 },
    { 1, 2, 4, 6, 5, 3 },
    { 1, 2, 4, 5, 3, 6 },
    { 1, 5, 2, 4, 3, 6 }
}
local slots = {
    "lend_lease_q15", "consumer_goods_q15", "production_q15",
    "supplies_q15", "reinforcement_q15", "upgrade_q15"
}

local function single(value)
    if value == 0 then return 0 end
    local mantissa, exponent = math.frexp(value)
    local scaled = mantissa * 16777216
    local rounded = math.floor(scaled)
    local fraction = scaled - rounded
    if fraction > 0.5 or (fraction == 0.5 and rounded % 2 ~= 0) then
        rounded = rounded + 1
    end
    return math.ldexp(rounded, exponent - 24)
end

local function milli(value)
    if value < 0 then return -math.floor(-value * 1000 + 0.5) end
    return math.floor(value * 1000 + 0.5)
end

local function fixed(raw)
    return { Get = function() return single(raw / 1000) end }
end

local extra = single(0.00005)
local function normalize(level, ...)
    local shares, left = { ... }, 1
    for _, index in ipairs(priorities[level]) do
        local share = math.min(left, single(single(shares[index]) + extra))
        shares[index] = share
        left = math.max(0, single(left - share))
    end
    return shares[1], shares[2], shares[3], shares[4], shares[5], shares[6], left
end

local function investment(tag, ...)
    local shares, total = { ... }, 0
    for index = 1, #slots do
        shares[index] = math.max(0, single(shares[index]))
        total = total + shares[index]
    end
    total = single(total)
    local budget, exact, remainder = {}, {}, scale
    for index, key in ipairs(slots) do
        exact[key] = total > 0 and single(shares[index] / total) or 0
        local raw = math.floor(exact[key] * scale + 0.5)
        budget[key] = raw
        remainder = remainder - raw
    end
    return { tag = tag, budget = budget, exact = exact, remainder_q15 = remainder }
end

local function payable(command, limit)
    local budget, left = {}, scale
    local cap = math.min(limit or scale, scale)
    if cap < 0 or cap ~= math.floor(cap) then return nil end
    for _, key in ipairs(slots) do
        local rounded = math.floor(command.exact[key] * scale)
        if key == "lend_lease_q15" then rounded = math.min(rounded, cap) end
        budget[key] = rounded
        left = left - rounded
    end
    if left < 0 or left > #slots + math.ceil(extra * scale) then return nil end
    while left > 0 do
        local best, largest
        for _, key in ipairs(slots) do
            local difference = command.exact[key] * scale - budget[key]
            if (key ~= "lend_lease_q15" or budget[key] < cap) and command.exact[key] > 0
                and (not best or difference > largest) then
                best, largest = key, difference
            end
        end
        if not best then return nil end
        budget[best] = budget[best] + 1
        left = left - 1
    end
    return budget
end

local missing = {}

local function unavailable(field)
    error({ [missing] = field })
end

local function failure(reason)
    if type(reason) == "table" and rawget(reason, missing) then return "missing_inputs" end
    return "script_error"
end

local function diagnose(scope, frame, reason)
    local report = rawget(_G, "dillen_diagnostic")
    if not report then return end
    local name = frame.tag or (frame.buyer and frame.buyer.tag)
    local country = " country=" .. (type(name) == "string" and name or "unknown")
    local message
    if failure(reason) == "missing_inputs" then
        message = "missing_input " .. (type(name) == "string" and name or "unknown") .. ":" .. rawget(reason, missing)
    else
        local detail = reason
        if type(reason) == "table" then detail = rawget(reason, "message") or rawget(reason, "reason") end
        if type(detail) ~= "string" then detail = "error_type=" .. type(reason) end
        message = "script_error" .. country .. " " .. detail
    end
    report("production." .. scope, message)
end

local function required(value, field)
    if value == nil then unavailable(field) end
    return value
end

local function fixedPrice(value)
    return math.floor(single(single(single(value) + single(0.0005)) * 1000))
end

local function runWith(scope, frame, api, callback)
    local saved = {}
    for key, value in pairs(api) do
        saved[key] = _G[key]
        _G[key] = value
    end
    local success, result = pcall(callback)
    for key in pairs(api) do _G[key] = saved[key] end
    if not success then diagnose(scope, frame, result) end
    return success, result
end

local function countryFor(frame)
    local country = {
        IsMajor = function() return frame.major or frame.base_ic > 100 end,
        IsAtWar = function() return frame.at_war end,
        IsGovernmentInExile = function() return frame.exile end,
        GetTotalIC = function() return frame.ic end,
        GetDissent = function() return fixed(milli(frame.dissent)) end,
        GetManpower = function()
            if not frame.manpower or frame.manpower < 0 then unavailable("stockpiles.manpower") end
            return fixed(milli(frame.manpower))
        end,
        GetPool = function()
            return { Get = function(_, good)
                assert(good == "supplies")
                if not frame.supplies or frame.supplies < 0 then unavailable("stockpiles.supplies") end
                return fixed(milli(frame.supplies))
            end }
        end,
        HasActiveLendLeaseToAnyone = function() return #frame.giving > 0 end,
        GetMaxLendLeaseFraction = function()
            if frame.lease_basis ~= "exact" then unavailable("lease_basis") end
            if (frame.max_fraction_milli or -1) < 0 then unavailable("max_fraction_milli") end
            return fixed(frame.max_fraction_milli)
        end
    }
    local tag = setmetatable({ GetCountry = function() return country end },
        { __tostring = function() return frame.tag end })
    country.GetCountryTag = function() return tag end
    return country, tag
end

local function distribute(frame, country, tag)
    local recipients, weights = {}, {}
    for index, matches in ipairs(frame.recipients) do
        if #matches ~= 1 then return nil end
        local recipient = matches[1]
        if not recipient.known or recipient.ic < 0 then return nil end
        local receiver = { GetTotalIC = function() return recipient.ic end }
        recipients[index] = setmetatable({ GetCountry = function() return receiver end },
            { __tostring = function() return recipient.tag end })
    end
    if #recipients ~= #frame.giving then return nil end
    local tags = {
        GetSize = function() return #recipients end,
        GetAt = function(_, index) return recipients[index + 1] end
    }
    local values = { SetAt = function(_, index, value) weights[index + 1] = value end }
    local posted
    local command = { SetData = function(self, names, data)
        assert(names == tags and data == values and #weights == #recipients)
        self.by_tag = {}
        for index, receiver in ipairs(recipients) do
            self.by_tag[tostring(receiver)] = weights[index]
        end
    end }
    local success = runWith("distribution", frame, {
        CFixedPoint = fixedPrice,
        CChangeLendLeaseDistributionCommand = function(giver)
            assert(giver == tag)
            return command
        end
    }, function()
        BalanceLendLeaseSliders({ Post = function(_, order)
            assert(order == command)
            posted = order.by_tag
        end }, country, tags, values)
    end)
    if success then return posted end
end

local function sliders(frame, onlyBudget)
    local level = frame.priority or 0
    if type(level) ~= "number" or level ~= math.floor(level) or level < 0 or level > 3 then
        return { status = "invalid_priority" }
    end
    local lease = 0
    if level > 0 then
        local current = frame.lend_lease_q15
        if not current or current ~= math.floor(current) or current > scale then unavailable("ic_budget.lend_lease_q15") end
        lease = single(math.max(0, current) / scale)
    end
    if not (frame.ic > 0 and frame.consumer_milli >= 0 and frame.production_milli >= 0
        and frame.supplies_q15 >= 0 and frame.reinforcement_milli >= 0 and frame.upgrade_milli >= 0
        and type(frame.reinforcement_bonus) == "boolean" and type(frame.at_war) == "boolean"
        and type(frame.major) == "boolean" and (frame.major or frame.base_ic >= 0)
        and frame.dissent >= 0 and type(frame.tag) == "string" and frame.tag ~= "") then
        return { status = "missing_inputs" }
    end
    local country, tag = countryFor(frame)
    local posted
    local ai = { Post = function(_, command)
        assert(command.tag == tag)
        posted = command
    end }
    local capacity = single(frame.ic)
    local function need(raw) return single(single(single(raw) / 1000) / capacity) end
    local success, reason = runWith("sliders", frame, {
        CAI = { FastNormalizeByPriority = normalize },
        CGoodsPool = { _SUPPLIES_ = "supplies" },
        CCountryDataBase = { GetTag = function(name)
            if name == frame.tag then return tag end
            return name
        end },
        CChangeInvestmentCommand = investment
    }, function()
        BalanceProductionSliders(ai, country, level, lease, need(frame.consumer_milli),
            need(frame.production_milli), single(single(frame.supplies_q15 / scale) / capacity),
            need(frame.reinforcement_milli), need(frame.upgrade_milli), frame.reinforcement_bonus)
    end)
    if not success then return { status = failure(reason) } end
    local result = { status = "unchanged" }
    if posted then
        result.reference_q15 = posted.budget
        result.real = posted.exact
        result.ic_budget = payable(posted, frame.lease_limit)
        result.status = result.ic_budget and "posted" or "unpayable"
        result.remainder_q15 = 0
    end
    if level == 0 and not onlyBudget and #frame.giving > 0 then result.weights = distribute(frame, country, tag) end
    return result
end

local function convoyPrice(frame, kind)
    local input = frame.convoy_inputs[kind]
    if not input or not input.cost_modifier then return nil end
    local base = milli(frame.rules[kind .. "_cost"])
    return math.max(10, math.floor(base * (1000 + milli(input.cost_modifier)) / 1000))
end

local function quotient(amount, divisor)
    if divisor == 0 then return -1 end
    local value = amount / divisor
    if value < 0 then return math.ceil(value) end
    return math.floor(value)
end

local function discount(frame, category)
    if not frame.efficiency_known then return nil end
    local practice = 0
    if category ~= "" then
        local known = math.max(frame.knowledge[category] or 0, frame.shared[category] or 0)
        local counted = math.max(0, milli(known)) - 5000
        if counted > 1000 then
            local guess = quotient(counted, 2)
            local difference
            repeat
                difference = quotient(guess * guess, 1000) - counted
                guess = guess - quotient(difference * 1000, 2 * guess)
            until math.abs(difference) <= counted
            counted = guess
        end
        practice = quotient(counted * (counted < 0 and 100 or 50), 1000)
    end
    return math.min(990, practice + milli(frame.industrial) + milli(frame.efficiency))
end

local function buildCost(frame, stats, levels, reserve)
    local reduction = discount(frame, stats.category)
    if not reduction or stats.ic < 0 then return nil end
    local cost = quotient((1000 + levels * 10 - reduction) * milli(stats.ic), 1000)
    if reserve then
        if not frame.penalty_known then return nil end
        cost = quotient(cost * (1000 + milli(frame.penalty)), 1000)
    end
    return cost
end

local function crowding(unit, parent)
    if unit.kind == "regiment" then return 1000 end
    if parent.carried > 0 then
        local carrier = parent.carriers[1]
        if not carrier or carrier.location <= 0 then return nil end
        if carrier.location == parent.location then return 1000 end
        if carrier.aboard <= 0 or carrier.airfield < 0 then return nil end
        return math.max(250, math.min(1000, quotient(carrier.airfield, carrier.aboard)))
    end
    if parent.base == 0 then return 1000 end
    local site = parent.capacity[1]
    if not site or site.based <= 0 then return nil end
    local room = site.airfield
    if unit.kind == "ship" then
        if not site.port_known then return nil end
        room = milli(site.port)
    end
    if room < 0 then return nil end
    return math.max(250, math.min(1000, quotient(room, site.based)))
end

local function previousRaw(value, raw)
    if raw and quotient(raw + 5, 10) * 10 == milli(value) then return raw end
    return milli(value)
end

local function reinforce(frame, unit, parent, change)
    local book = frame.book
    if not parent.may_reinforce or parent.withdrawing then return true end
    if unit.kind == "regiment" and (parent.fighting > 0 or parent.carried > 0) then return true end
    if unit.kind == "ship" and parent.base ~= parent.location then return true end
    if not unit.initialized or unit.strength < 0 or unit.maximum <= 0 then return false end
    local full = milli(unit.maximum)
    local current = previousRaw(unit.strength, unit.carry.strength)
    if current >= full then return true end
    local reserve = unit.reserve or parent.reserve
    if reserve and not frame.penalty_known then return false end
    local most = full
    if reserve and not frame.mobilized and not frame.at_war then
        most = quotient(full * (1000 + milli(frame.penalty)), 1000)
    end
    if most <= 0 then return true end
    local missing = most - current
    local share = quotient(missing * 1000, most)
    if share <= 0 then return true end
    if not unit.settled or unit.received < 0 then return false end
    if unit.received == 0 then return true end
    if not frame.bonus_known or not frame.repair_known or unit.mp < 0 then return false end
    local ratio = crowding(unit, parent)
    if not ratio then return false end
    local speed = quotient((1000 + milli(frame.bonus)) * (1000 + milli(frame.repair)), 1000)
    speed = quotient(quotient(speed * ratio, 1000) * milli(unit.received), 1000)
    local manpower = quotient(milli(unit.mp) * quotient(most * 1000, full), 1000)
    local daily = quotient(quotient(full, 30) * 500, 1000)
    local gain = quotient(speed * daily, 1000)
    local required = quotient(quotient(gain * manpower, 1000) * 1000, most)
    if required <= 0 then return true end
    if not book.manpower_left_raw or unit.ic < 0 or unit.repair < 0 then return false end
    local afford = math.min(1000, quotient(book.manpower_left_raw * 1000, required))
    gain = quotient(gain * afford, 1000)
    local used = quotient(required * afford, 1000)
    local cost = quotient(math.max(milli(unit.ic), 1000) * afford, 1000)
    if reserve then cost = quotient(cost * math.max(1000, -milli(frame.penalty) * 5), 1000) end
    cost = quotient(cost * milli(unit.repair), 1000)
    if gain >= missing then
        local exact = quotient(missing * 1000, speed)
        local part = quotient(exact * 1000, gain)
        used, cost, gain = quotient(used * part, 1000), quotient(cost * part, 1000), exact
    end
    book.manpower_need_raw = book.manpower_need_raw + quotient(share * manpower, 1000)
    book.reinforcement_need_raw = book.reinforcement_need_raw + cost
    if book.reinforcement_left_raw > 0 and afford > 0 then
        if not frame.start_known or frame.orders_ready ~= 1 then return false end
        local paid = quotient(cost * afford, 1000)
        local charge = math.max(0, paid - book.reinforcement_free_left_raw)
        book.reinforcement_free_left_raw = math.max(0, book.reinforcement_free_left_raw - paid)
        book.reinforcement_charge_raw = book.reinforcement_charge_raw + charge
        book.reinforcement_rare_raw = book.reinforcement_rare_raw + quotient(charge, 2)
        book.reinforcement_spent_raw = book.reinforcement_spent_raw + paid
        book.reinforcement_left_raw = math.max(0, book.reinforcement_left_raw - cost)
        book.reinforcement_used_raw = book.reinforcement_used_raw + used
        book.manpower_left_raw = math.max(0, book.manpower_left_raw - used)
        local experience = math.max(0, previousRaw(unit.experience, unit.carry.experience))
        if unit.pride then experience = experience + milli(defines.military.PRIDE_BONUS_EXP) end
        local added = quotient(gain * 1000, most)
        change.experience_raw = math.min(100000, quotient((1000 - added) * experience, 1000)
            + quotient(added * milli(frame.start), 1000))
        change.strength_raw = math.min(current + gain, most)
        change.highest_raw = math.max(previousRaw(unit.highest, unit.carry.highest), change.strength_raw)
        change.carry = { strength = change.strength_raw, highest = change.highest_raw, experience = change.experience_raw }
    end
    return true
end

local function upgradeRate(frame, unit)
    local key = unit.rocket and "rocket" or unit.armor and "tank"
        or unit.kind == "wing" and "air" or unit.kind == "ship" and "naval" or "land"
    local speed = frame.modifiers[key .. "_build_speed"]
    local recruitment = frame.modifiers.unit_recruitment_time
    if not speed or not recruitment or unit.time < 0 then return nil end
    local rules = frame.rules
    local factor = 1000 + milli(recruitment) - discount(frame, unit.category)
    local scaled = math.max(quotient((1000 + milli(speed)) * factor, 1000), rules.minimum_time_factor_raw)
    local days = quotient(scaled * milli(unit.time), 1000000)
    local rate = math.max(quotient((days > 0 and quotient(1000, days) or -1)
        * rules.progress_multiplier_raw, 1000), rules.minimum_progress_raw)
    local branch = unit.kind == "wing" and rules.air_speed_raw
        or unit.kind == "ship" and rules.naval_speed_raw or rules.land_speed_raw
    return quotient(rate * branch, 1000)
end

local function modernize(frame, unit, parent, change)
    if not parent.may_upgrade or unit.may_upgrade == 0 then return true end
    if not unit.components_known then return false end
    local book = frame.book
    local each, rate
    for _, component in ipairs(unit.gaps) do
        if component.equipment then
            if not each then
                local cost = buildCost(frame, unit, 0, unit.reserve or parent.reserve)
                if not cost or unit.component_count <= 0 then return false end
                each = quotient(cost, unit.component_count)
                rate = upgradeRate(frame, unit)
                if not rate then return false end
            end
        end
        local cost = component.equipment and quotient(each * quotient(frame.rules.cost_factor_raw, component.gap), 1000) or 0
        local progress = component.equipment and rate or 1000
        book.upgrade_need_raw = book.upgrade_need_raw + cost
        local paid = math.min(cost, book.upgrade_left_raw)
        if paid < cost then
            progress = quotient(quotient(paid * frame.rules.progress_multiplier_raw, 1000) * progress, 1000)
        end
        if progress > 0 and (book.apply or not component.equipment) and component.last_day ~= book.day then
            local done = progress + component.progress
            local complete = done >= 1000
            book.upgrade_spent_raw = book.upgrade_spent_raw + paid
            book.upgrade_left_raw = book.upgrade_left_raw - paid
            change.components = change.components or {}
            change.components[component.key] = {
                progress_raw = complete and 0 or done,
                level = component.held + (complete and 1 or 0),
                total_spent_raw = component.past + paid,
                last_day = book.day
            }
            if complete then
                change.completed = true
                if component.equipment then change.equipment = true end
            end
        end
    end
    return true
end

local function prepareCatalog(frame)
    frame.shared = {}
    for _, share in ipairs(frame.providers or {}) do frame.shared[share.key] = share.value end
    if frame.catalog_if_needed then frame.catalog = frame.catalog_if_needed[1] end
    if frame.buildings_if_needed then frame.building_types = frame.buildings_if_needed[1] end
    if frame.orders_ready ~= nil then
        frame.efficiency_known = frame.orders_ready == 1 and frame.efficiency_known
        frame.penalty_known = frame.orders_ready == 1 and frame.penalty_known
    end
    frame.types, frame.buildings = {}, {}
    for _, definition in ipairs(frame.catalog or {}) do
        local changes = frame.costs[definition.key]
        definition.ic = definition.base_ic
        if changes and changes.ic then definition.ic = definition.ic * (1 + changes.ic) end
        frame.types[definition.key] = definition
    end
    for _, definition in ipairs(frame.building_types or {}) do
        frame.buildings[definition.key] = definition
    end
end

local function queueCost(frame)
    prepareCatalog(frame)
    local total, building = 0, { convoy = 0, escort = 0 }
    for _, line in ipairs(frame.queue) do
        local price = line.cost >= 0 and math.ceil(line.cost * 1000) or nil
        if building[line.kind] then
            if line.remaining <= 0 then return nil end
            building[line.kind] = building[line.kind] + line.remaining * frame.rules.batch_size
            price = price or convoyPrice(frame, line.kind)
        elseif not price and line.kind == "military" and #line.parts > 0 then
            price = 0
            for _, part in ipairs(line.parts) do
                local stats = frame.types[part.key]
                if not stats or not part.known or not frame.knowledge[stats.category] then return nil end
                local cost = buildCost(frame, stats, part.level_count, line.reserve)
                if not cost then return nil end
                price = price + cost
            end
        elseif not price and line.kind == "building" then
            local stats = frame.buildings[line.key]
            if stats then price = buildCost(frame, stats, 0, false) end
        end
        if not price then return nil end
        line.price_milli = price
        total = total + price
    end
    return total, building
end

local function suppliesNeeded(frame)
    local counts = frame.counts
    local demand, sent, received
    if counts.day == frame.day then
        demand = counts.unit_demand_raw.supplies
        sent = counts.traded_away_raw.supplies
        received = counts.traded_for_raw.supplies
    elseif frame.invalid_demands == 0 then
        demand, sent, received = frame.requested_milli, 0, 0
        for _, routes in ipairs({ frame.outgoing, frame.incoming }) do
            for _, route in ipairs(routes) do
                if route.day == frame.day then
                    if route.sent < 0 or route.received < 0 then return nil end
                    sent, received = sent + route.sent, received + route.received
                end
            end
        end
    end
    if not demand or not sent or not received then return nil end
    local function q15(raw) return quotient(raw * scale, 1000) end
    local asked = q15(demand) + q15(sent) - q15(received)
    if asked <= 0 then return 0 end
    if frame.supply_day ~= frame.day or not frame.modifier_known then return nil end
    local rate = quotient(q15(milli(frame.ic_to_supplies)) * (scale + q15(milli(frame.modifier))), scale)
    if rate <= 0 then return 0 end
    return quotient(asked * scale, rate)
end

local function openSpending(frame)
    local valid, allocated = frame.ic_known and frame.ic >= 0, 0
    for _, key in ipairs(slots) do
        local share = frame.shares[key]
        if not share or share < 0 then valid = false else allocated = allocated + share end
    end
    valid = valid and allocated <= scale
    local total = valid and frame.apply and math.floor(frame.ic) or 0
    local free = frame.receive_day == frame.day and frame.received_ic or 0
    local function given(key, amount)
        return valid and quotient(frame.shares[key .. "_q15"] * amount * 1000, scale) or 0
    end
    local consumer = valid and quotient(frame.shares.consumer_goods_q15 * 1000, scale) * total or 0
    local supply = frame.supply_last_day == frame.day and given("supplies", total) or 0
    local book = {
        day = frame.day, apply = frame.apply, budget_known = valid,
        consumer_spent_raw = consumer,
        consumer_charge_raw = math.max(0, consumer - given("consumer_goods", free)),
        supply_spent_raw = supply,
        supply_charge_raw = math.max(0, supply - given("supplies", free)),
        reinforcement_given_raw = given("reinforcement", total),
        reinforcement_left_raw = given("reinforcement", total),
        reinforcement_free_left_raw = given("reinforcement", free),
        upgrade_given_raw = given("upgrade", total), upgrade_left_raw = given("upgrade", total),
        upgrade_free_raw = given("upgrade", free),
        manpower_need_raw = 0, reinforcement_need_raw = 0, upgrade_need_raw = 0,
        reinforcement_spent_raw = 0, reinforcement_used_raw = 0, upgrade_spent_raw = 0,
        reinforcement_charge_raw = 0, reinforcement_rare_raw = 0,
        reinforcement_gaps = 0, upgrade_gaps = 0, production_rare_raw = 0
    }
    if frame.manpower >= 0 then
        book.manpower_left_raw = frame.manpower == frame.posted_men and frame.posted_raw >= 0
            and frame.posted_raw or milli(frame.manpower)
    end
    book.supplies_q15 = suppliesNeeded(frame)
    if book.supplies_q15 then book.supply_need_raw = quotient(book.supplies_q15 * 1000, scale) end
    return book
end

local function upkeepTerms(frame)
    local levels, changes = {}, {}
    for _, tech in ipairs(frame.technologies) do
        if tech.can_upgrade then
            local level = math.max(frame.levels[tech.key] or 0, (frame.leaders[1] or {})[tech.key] or 0)
            if level > 0 then
                levels[tech.key], changes[tech.key] = level, tech.change
            end
        end
    end
    return { levels = levels, changes = changes }
end

local function upkeepBatches(frame)
    local groups = script.list()
    local priority, formations, current = {}, {}, nil
    local function assign(row)
        if not current or #current == 128 then
            current = script.list()
            groups[#groups + 1] = current
        end
        current[#current + 1] = row.key
    end
    for _, row in ipairs(frame.rows) do
        if row.priority > 0 then
            local parent = row.parent[1]
            if not formations[parent] then
                formations[parent] = {}
                priority[#priority + 1] = formations[parent]
            end
            local members = formations[parent]
            members[#members + 1] = row
        end
    end
    for index = #priority, 1, -1 do
        for _, row in ipairs(priority[index]) do assign(row) end
    end
    for _, row in ipairs(frame.rows) do
        if row.priority == 0 then assign(row) end
    end
    return groups
end

local function upkeepBatch(frame)
    local book, changes = frame.book, {}
    frame.at_war = frame.wars > 0
    prepareCatalog(frame)
    for _, unit in ipairs(frame.units) do
        local change = {}
        local parent = unit.parents[1]
        if frame.pass.reinforce and (#unit.parents ~= 1 or not reinforce(frame, unit, parent, change)) then
            book.reinforcement_gaps = book.reinforcement_gaps + 1
        end
        if frame.pass.upgrade and (#unit.parents ~= 1 or not modernize(frame, unit, parent, change)) then
            book.upgrade_gaps = book.upgrade_gaps + 1
        end
        if change.components or change.strength_raw then changes[unit.key] = change end
    end
    return { book = book, changes = changes }
end

local function closeSpending(frame)
    local book = frame.book
    if book.reinforcement_gaps > 0 then
        book.reinforcement_need_raw, book.manpower_need_raw = nil, nil
    end
    if book.upgrade_gaps > 0 then book.upgrade_need_raw = nil end
    book.upgrade_charge_raw = math.max(0, book.upgrade_spent_raw - book.upgrade_free_raw)
    local total = book.consumer_charge_raw + frame.queue + book.supply_charge_raw
        + book.reinforcement_charge_raw + book.upgrade_charge_raw
    local rare = quotient(book.consumer_charge_raw, 2) + book.production_rare_raw
        + quotient(book.supply_charge_raw, 2) + book.reinforcement_rare_raw + quotient(book.upgrade_charge_raw, 2)
    book.stock_cost_raw = { energy = total * 2, metal = total, rare_materials = rare }
    return book
end

local function consumerNeed(frame)
    local demand = frame.demand_milli
    local modifier = frame.dissent_modifier_raw
    if frame.reading_day ~= frame.day or demand < 10 or demand > 990 then
        if not frame.consumer_known or not frame.dissent_known then return nil end
        local standing = frame.at_war and 0 or frame.standing
        local army = math.floor(math.floor(standing * 1000 / frame.ic) * 250 / 1000)
        local function atNeutrality(raw)
            return math.max(10, math.min(990, milli(frame.consumer) + math.floor(army * math.floor(raw / 100) / 1000)))
        end
        local lower, upper = 0, 100000
        if frame.neutrality_day == frame.day and frame.neutrality_min >= 0
            and frame.neutrality_max >= frame.neutrality_min and frame.neutrality_max <= upper then
            lower, upper = frame.neutrality_min, frame.neutrality_max
        end
        demand = atNeutrality(lower)
        if demand ~= atNeutrality(upper) then return nil end
        modifier = milli(frame.dissent_modifier)
    elseif not frame.modifier_read then
        return nil
    end
    return math.max(0, math.floor((demand + modifier) * frame.ic + 0.5))
end

local function balance(frame)
    if frame.source_day ~= frame.day or frame.ic <= 0 then return { status = "sources" } end
    frame.at_war = frame.wars > 0
    frame.consumer_milli = consumerNeed(frame)
    if not frame.consumer_milli then return { status = "consumer" } end
    frame.production_milli = queueCost(frame)
    if not frame.production_milli then return { status = "queue" } end
    local book = frame.upkeep
    if book.day ~= frame.day then return { status = "unit_demand" } end
    if not book.upgrade_need_raw then return { status = "upgrade_quote" } end
    if not book.reinforcement_need_raw then return { status = "reinforcement_quote" } end
    if not book.supplies_q15 then return { status = "supplies" } end
    frame.reinforcement_milli, frame.upgrade_milli = book.reinforcement_need_raw, book.upgrade_need_raw
    frame.supplies_q15 = book.supplies_q15
    frame.reinforcement_bonus = frame.bonus_known and frame.bonus > 0
    local result = sliders(frame)
    result.reinforcement_milli, result.upgrade_milli = frame.reinforcement_milli, frame.upgrade_milli
    if frame.bonus_known or not result.ic_budget then return result end
    frame.reinforcement_bonus = true
    local boosted = sliders(frame, true)
    for _, key in ipairs(slots) do
        if not boosted.ic_budget or result.ic_budget[key] ~= boosted.ic_budget[key] then
            return { status = "bonus", weights = result.weights }
        end
    end
    return result
end

local function iterate(rows)
    local index = 0
    return function()
        index = index + 1
        return rows[index]
    end
end

local function spareWithCeiling(remaining, ceiling, divisor, years)
    if divisor == 0 or years == 0 then return remaining end
    local base = quotient(ceiling * 1000, divisor)
    return remaining + quotient(quotient(base * 1000, years), 2)
end

local function mobilization(frame, remaining)
    local years = milli(frame.years)
    if years == 0 then return remaining > 0 end
    if frame.base_manpower_known and frame.ceiling >= 0 then
        local divisor = 1000 + frame.manpower_modifier + frame.manpower_gain
        return spareWithCeiling(remaining, frame.ceiling, divisor, years) > 0
    end
    local current = frame.manpower_bound and frame.manpower_bound[1]
    if not current then return nil end
    local divisor = 1000 + milli(current.modifier) + milli(current.gain)
    if divisor == 0 then return remaining > 0 end
    if frame.ceiling >= 0 then
        return spareWithCeiling(remaining, frame.ceiling, divisor, years) > 0
    end
    if years < 0 then return nil end
    if divisor > 0 and remaining > 0 then return true end
    if divisor < 0 and remaining <= 0 then return false end
    local window = current.window
    if not window or not window.minimum or not window.gain or not window.global then return nil end
    local growth = 1000 + milli(window.gain)
    local function enough(provinces)
        local annual = quotient((provinces + milli(window.global)) * growth, 1000)
        local most = math.max(1000, quotient(annual * years, 1000))
        return spareWithCeiling(remaining, most, divisor, years) > 0
    end
    local lower = enough(window.minimum)
    if growth == 0 or lower == (growth * divisor > 0) then return lower end
    if window.missing ~= 0 or not window.maximum or window.minimum > window.maximum then return nil end
    if lower == enough(window.maximum) then return lower end
end

local function spareManpower(frame)
    if not frame.roster then return nil, "roster" end
    if not frame.manpower or frame.manpower < 0 then return nil, "stockpiles.manpower" end
    local amount = milli(frame.manpower)
    if not frame.uninitialized or frame.uninitialized > 0 then
        return nil, "force.military.initialized count=" .. (frame.uninitialized or "unknown")
    end
    local deployed = {}
    for _, key in ipairs(frame.roster) do
        deployed[key] = (deployed[key] or 0) + 1
    end
    frame.deployed = deployed
    for key, quantity in pairs(deployed) do
        local stats = frame.types[key]
        if not stats or stats.mp < 0 then return nil, "catalog." .. key .. ".build_cost_manpower" end
        amount = amount - quantity * quotient(250 * milli(stats.mp), 1000)
    end
    for _, part in ipairs(frame.shortfalls) do
        local stats = frame.types[part.key]
        if not stats or stats.mp < 0 then return nil, "catalog." .. part.key .. ".build_cost_manpower" end
        if part.maximum < 0 then return nil, "shortfalls." .. part.key .. ".maximum" end
        if part.strength < 0 then return nil, "shortfalls." .. part.key .. ".strength" end
        local full, manpower = milli(part.maximum), milli(stats.mp)
        local missing = quotient((full - milli(part.strength)) * 1000, full)
        amount = amount + quotient(250 * manpower, 1000) - quotient((missing + 250) * manpower, 1000)
    end
    for _, line in ipairs(frame.queue) do
        if line.reserve then
            if not frame.penalty_known then return nil, "production_modifier_fields.reserves_penalty_size" end
            for _, part in ipairs(line.parts) do
                local stats = frame.types[part.key]
                if not stats or stats.maximum < 0 then return nil, "catalog." .. part.key .. ".max_strength" end
                if stats.mp < 0 then return nil, "catalog." .. part.key .. ".build_cost_manpower" end
                local full = milli(stats.maximum)
                if full > 0 then
                    local strength = quotient((1000 + milli(frame.penalty)) * full, 1000)
                    amount = amount - quotient(quotient(strength * milli(stats.mp), 1000) * 1000, full)
                end
            end
        end
    end
    local spare = mobilization(frame, amount)
    if spare ~= nil then return spare end
    local current = frame.manpower_bound and frame.manpower_bound[1]
    local window = current and current.window
    return nil, "manpower_base spare_milli=" .. amount .. " ceiling=" .. frame.ceiling
        .. " annual=" .. frame.annual_raw .. " province_gaps=" .. frame.manpower_gaps
        .. " day=" .. frame.economic_day .. " bound_gaps=" .. (window and window.missing or "unknown")
        .. " snapshot=" .. (window and window.day or "unknown")
        .. " min=" .. (window and window.minimum or "unknown")
        .. " max=" .. (window and window.missing == 0 and window.maximum or "unknown")
end

local function prepareRelations(frame, country, api, tag)
    local peers, allies, enemies, tags = {}, {}, {}, { [frame.tag] = tag }
    frame.other_controllers = {}
    for _, peer in ipairs(frame.peer_list and frame.peer_list[1] or {}) do
        peers[peer.tag] = peer
        for _, province in ipairs(peer.controls and peer.controls[1] or {}) do
            frame.other_controllers[province] = peer.tag
        end
    end
    for _, side in ipairs({ frame.allies, frame.partners }) do
        for _, name in ipairs(side) do allies[name] = true end
    end
    for _, side in ipairs({ frame.attacks, frame.defences }) do
        for _, war in ipairs(side) do
            for _, name in ipairs(war.opponents) do enemies[name] = war end
        end
    end
    local function months(units)
        local days, year = math.floor(units / frame.units_per_day), 0
        for _, length in ipairs(frame.month_lengths) do year = year + length end
        local current = days % year
        for index, length in ipairs(frame.month_lengths) do
            if current < length then return math.floor(days / year) * #frame.month_lengths + index end
            current = current - length
        end
    end
    country.GetRelation = function(_, other)
        local name = tostring(other)
        return {
            HasWar = function()
                assert(frame.attacks and frame.defences)
                return enemies[name] ~= nil
            end,
            HasAlliance = function()
                assert(frame.allies and frame.partners)
                return allies[name] == true
            end,
            GetWar = function()
                local war = assert(enemies[name])
                return { GetCurrentRunningTimeInMonths = function()
                    if war.start < 0 then return 0 end
                    return months(frame.seed) - months(war.start)
                end }
            end
        }
    end
    country.GetFlags = function()
        return { IsFlagSet = function(_, key) return frame.flags[key] ~= nil end }
    end
    country.GetFaction = function() return frame.factions[1] end
    country.CalcDesperation = function() return fixed(required(frame.desperation, "desperation")) end
    api.voForeignMinisterData = { ministerCountry = country }
    api.CCountryDataBase = { GetTag = function(name)
        if not tags[name] then
            local peer = peers[name]
            local nation = {
                Exists = function() return required(peer, "peer_list." .. name).active end,
                GetFaction = function() return required(peer, "peer_list." .. name).factions[1] end,
                IsAtWar = function() return required(peer, "peer_list." .. name).wars > 0 end
            }
            tags[name] = setmetatable({ GetCountry = function() return nation end },
                { __tostring = function() return name end })
        end
        return tags[name]
    end }
end

local function groupFor(types, stats)
    local key, group = stats.key
    if stats.branch == "naval" then
        if stats.carrier_size > 0 then group = "carrier"
        elseif key == "heavy_cruiser" then return key
        elseif stats.capital then group = "battleship"
        elseif not stats.transport and not stats.is_sub then group = "destroyer" end
    elseif stats.branch == "land" and stats.combat_width > 0 and key ~= "hq_brigade" then
        if stats.softness < 0.5 then group = "armor_brigade"
        elseif not stats.can_paradrop and key ~= "bergsjaeger_brigade" and key ~= "marine_brigade" then
            group = "infantry_brigade"
        end
    end
    return types[group] and group or key
end

local function prepareUnits(frame, country, api, technology, ai, tag)
    local deployed, producing, constructions = {}, {}, {}
    local groups, pending = {}, {}
    local model = {}
    for _, source in ipairs(frame.design_levels) do
        for _, name in ipairs(source.fields) do
            model[name] = (model[name] or 0) + source.level
        end
    end
    local originalTable = table
    api.table = setmetatable({ getn = function(rows)
        local count = originalTable.getn(rows)
        if count == 0 then
            for key, entry in pairs(rows) do
                if type(key) ~= "string" or type(entry) ~= "table" or type(entry.Index) ~= "number"
                    or not entry.Type then return 0 end
                count = math.max(count, entry.Index)
            end
        end
        return count
    end }, { __index = originalTable })
    local function usable(stats)
        if #stats.usable_by == 0 then return true end
        for _, name in ipairs(stats.usable_by) do
            if name == frame.tag then return true end
        end
        return false
    end
    local function available(stats)
        return stats and (stats.active or frame.active_units[stats.key] == true) and usable(stats) or false
    end
    local build, licence, requested = BuildUnit, Support_License.ProductionCheck, {}
    api.Support_License = setmetatable({ ProductionCheck = function(definition, data)
        local stats = frame.types[definition.Name]
        if definition.Type == "Land" or available(stats) or stats.capital then
            return licence(definition, data)
        end
        local need = data.UnitNeeds[definition.Index]
        if need >= 1 and not requested[stats.key] and data.ManpowerTotal >= stats:GetBuildCostMP():Get() then
            local changes = frame.costs[stats.key]
            local multiplier = math.max(0.05, 1 + (changes and changes.manpower or 0))
            frame.requisitions[#frame.requisitions + 1] = {
                key = stats.key, category = definition.Type, index = definition.Index, serial = definition.Serial,
                capital = stats.capital, unlocked = available(stats),
                need = need, available_mp = data.ManpowerTotal, mp = stats.mp, base_ic = stats.base_ic,
                time = stats.time, charge_milli = math.floor(stats.mp * multiplier * 1000),
                usable_by = #stats.usable_by > 0 and stats.usable_by or script.list()
            }
            requested[stats.key] = true
        end
        return true, data.ManpowerTotal
    end }, { __index = Support_License })
    local utils = Utils
    api.Utils = setmetatable({ GetFunctionReference = function(owner, naval, name)
        local callback = utils.GetFunctionReference(owner, naval, name)
        local key = string.match(name, "^Build_(.+)$")
        if not callback or not frame.types[key] then return callback end
        return function(budget, manpower, definition, data, quantity)
            local left, remaining, needs = callback(budget, manpower, definition, data, quantity,
                api.voForeignMinisterData)
            if left == nil then return budget, manpower, quantity end
            return left, remaining, needs
        end
    end }, { __index = utils })
    api.BuildUnit = function(budget, key, firepower)
        local stats = frame.types[key]
        if not stats or not usable(stats) then return budget end
        if not available(stats) and (stats.branch == "land" or stats.capital or not stats.buildable
            or stats.mp < 0 or stats.base_ic <= 0 or stats.time <= 0) then return budget end
        return build(budget, key, firepower)
    end
    for index, stats in ipairs(frame.catalog) do
        stats.GetIndex = function() return index end
        stats.GetKey = function() return { GetString = function() return stats.key end } end
        stats.IsRegiment = function() return stats.branch == "land" end
        stats.IsCapitalShip = function() return stats.capital end
        stats.IsCag = function() return stats.cag end
        stats.Isshipborne_attack = function() return stats.key == "shipborne_attack" end
        stats.Isshipborne_bomber = function() return stats.key == "shipborne_bomber" end
        stats.Isseaplane = function() return stats.key == "seaplane" end
        stats.GetBuildCostMP = function()
            if stats.mp < 0 then unavailable("catalog." .. stats.key .. ".build_cost_manpower") end
            return fixed(milli(stats.mp))
        end
    end
    for key, quantity in pairs(frame.deployed) do
        deployed[key] = quantity
        local group = groupFor(frame.types, frame.types[key])
        groups[group] = (groups[group] or 0) + quantity
    end
    for _, division in ipairs(frame.waiting) do
        for _, key in ipairs(division) do deployed[key] = (deployed[key] or 0) + 1 end
    end
    for _, line in ipairs(frame.queue) do
        local parts, branch = {}, nil
        for _, part in ipairs(line.parts) do
            local stats = required(frame.types[part.key], "catalog." .. part.key)
            producing[part.key] = (producing[part.key] or 0) + line.remaining
            branch = branch or stats.branch
            parts[#parts + 1] = { GetType = function() return stats end }
        end
        local military = {
            IsLand = function() return branch == "land" end,
            IsNaval = function() return branch == "naval" end,
            IsAir = function() return branch == "air" end,
            GetBrigades = function() return iterate(parts) end
        }
        constructions[#constructions + 1] = {
            IsMilitary = function() return line.kind == "military" end,
            GetMilitary = function() return military end,
            GetCost = function() return fixed(line.price_milli):Get() end
        }
    end
    local function counts(values)
        return { GetAt = function(_, index) return values[frame.catalog[index].key] or 0 end }
    end
    ai.GetProductionSubUnitCounts = function() return counts(producing) end
    ai.GetDeployedSubUnitCounts = function() return counts(deployed) end
    country.GetConstructions = function() return iterate(constructions) end
    country.CountMaxUnitsStillBuildable = function(_, stats)
        if not available(stats) then return 0 end
        if stats.minimum < 1 and stats.percentage <= 0 then return 1000000 end
        local total = groups[groupFor(frame.types, stats)] or 0
        local quota = math.max(math.floor(stats.minimum), quotient(total * milli(stats.percentage), 1000))
        return math.max(0, quota - (deployed[stats.key] or 0) - (producing[stats.key] or 0)
            - (pending[stats.key] or 0))
    end
    country.GetBuildCostIC = function(_, stats, levels, reserve)
        return fixed(required(buildCost(frame, stats, levels, reserve), "unit_price." .. stats.key))
    end
    technology.IsUnitAvailable = function(_, stats) return available(stats) end
    api.CSubUnitDataBase = {
        GetSubUnit = function(key) return frame.types[key] end,
        GetSubUnitList = function() return iterate(frame.catalog) end
    }
    api.SubUnitList = setmetatable({
        Append = function(parts, unit) parts[#parts + 1] = unit end
    }, { __call = function() return {} end })
    api.CNullTag = function() return nil end
    api.CID = function() return nil end
    api.CConstructUnitCommand = function(owner, parts, province, serial, reserve)
        local valid = frame.orders_ready == 1 and owner == tag and province == frame.capital
            and serial >= 1 and serial <= 99 and serial == math.floor(serial)
            and #parts > 0 and #parts <= frame.division_size
        local design, cost, manpower, requested = script.list(), 0, 0, {}
        local balance = frame.manpower_left
        for _, unit in ipairs(parts) do
            requested[unit.key] = (requested[unit.key] or 0) + serial
            if not available(unit) or not unit.buildable or unit.mp < 0 or unit.ic <= 0
                or unit.branch ~= parts[1].branch or (unit.cag and #parts > 1)
                or not frame.knowledge[unit.category] or unit.time <= 0
                or requested[unit.key] > country:CountMaxUnitsStillBuildable(unit) then
                valid = false
                break
            end
            local changes = frame.costs[unit.key]
            local multiplier = math.max(0.05, 1 + (changes and changes.manpower or 0))
            if reserve then multiplier = multiplier + frame.penalty end
            if multiplier < 0 then valid = false break end
            local charge = math.floor(unit.mp * multiplier * 1000)
            balance = balance - charge / 1000 * serial
            if balance < 0 then valid = false break end
            manpower = manpower + charge * serial
            local levels = model[string.lower(unit.key)] or 0
            cost = cost + required(buildCost(frame, unit, levels, reserve), "unit_price." .. unit.key)
            design[#design + 1] = { key = unit.key }
        end
        return { kind = "military", key = parts[1] and parts[1].key, design = design, serial = serial,
            reserve = reserve, cost = cost, manpower = manpower, valid = valid, commit = function()
                frame.manpower_left = balance
                for key, amount in pairs(requested) do pending[key] = (pending[key] or 0) + amount end
            end }
    end
end

local function alignmentDistance(left, right)
    local deltaX, deltaY = left.x - right.x, left.y - right.y
    local squares = math.floor(deltaX * deltaX / 1000) + math.floor(deltaY * deltaY / 1000)
    local root = single(math.sqrt(single(single(squares) / 1000)))
    return fixed(fixedPrice(root))
end

local function licenceAction(buyer, seller)
    return {
        GetActor = function() return buyer end,
        GetRecipient = function() return seller end,
        SetSubunit = function(self, unit) self.unit = unit end,
        GetSubunit = function(self) return self.unit end,
        SetMoney = function(self, amount) self.money = amount end,
        GetMoney = function(self) return fixed(self.money) end,
        SetSerial = function(self, quantity) self.serial = math.floor(quantity) end,
        GetSerial = function(self) return self.serial end,
        SetParallel = function(self, quantity) self.parallel = math.floor(quantity) end,
        GetParalell = function(self) return self.parallel end
    }
end

local function licence(frame)
    local request, buyer = frame.request, frame.buyer
    if not request or not buyer or not frame.sellers or not frame.pending or not frame.camps
        or (frame.influence or -1) < 1 or (frame.money or -1) < 0 or (frame.manpower or -1) < 0
        or not frame.now or (frame.units_per_day or 0) <= 0 then return { status = "missing_inputs" } end
    if request.category == "Land" or request.capital ~= false or request.unlocked ~= false
        or request.need < 1 or request.serial < 1 or request.mp < 0
        or request.base_ic <= 0 or request.time <= 0 or request.charge_milli < 0 then return { status = "ineligible" } end
    local money, manpower, blocked = math.floor(frame.money * 1000), frame.manpower, {}
    for _, offer in ipairs(frame.pending) do
        money = money - offer.fee_milli
        manpower = manpower - offer.manpower
        blocked[offer.tag] = true
    end
    if money <= 0 or manpower < request.charge_milli / 1000 then return { status = "budget" } end
    local function known(row)
        return row.tag and row.group and #row.positions == 1 and #row.continents == 1 and #row.factions <= 1
    end
    if not known(buyer) then
        if #buyer.positions ~= 1 then unavailable("buyer.alignment") end
        if #buyer.continents ~= 1 then unavailable("buyer.capital.continent") end
        unavailable("buyer.ideology_or_faction")
    end
    local factions, byName, headsKnown = {}, {}, true
    local function faction(name)
        if not name then return nil end
        if not byName[name] then byName[name] = {} end
        return byName[name]
    end
    for _, camp in ipairs(frame.camps) do
        local group = faction(camp.faction)
        local head = #camp.heads == 1 and camp.heads[1]
        local seat = head and head.positions[1]
        if camp.members == 0 and #camp.heads == 0 then seat = { x = 0, y = 0 } end
        if not seat and camp.faction ~= buyer.factions[1] then headsKnown = false end
        group.GetFactionLeader = function() return { GetCountry = function() return required(seat, "faction_leader.positions") end } end
        factions[#factions + 1] = group
    end
    local parties, neighbours, statuses = {}, {}, {}
    local reviews, unpriced, rating, noRelation = {}, {}, {}, {}
    for _, review in ipairs(frame.ratings or {}) do
        if #review.inward == 1 then reviews[review.tag] = review.inward[1] end
    end
    for _, name in ipairs(frame.neighbours) do neighbours[name] = true end
    local function party(row)
        local position = row.positions[1]
        local country = {
            x = position.x, y = position.y,
            HasFaction = function() return #row.factions > 0 end,
            GetFaction = function() return faction(row.factions[1]) end,
            GetRulingIdeology = function()
                local group = { GetKey = function() return row.group end }
                return { GetGroup = function() return group end }
            end,
            GetActingCapitalLocation = function()
                return { GetContinent = function() return row.continents[1] end }
            end
        }
        local tag = setmetatable({ GetCountry = function() return country end },
            { __tostring = function() return row.tag end })
        parties[tag] = row
        return country, tag
    end
    local country, tag = party(buyer)
    country.IsAtWar = function() return buyer.wars > 0 end
    country.IsNonExileNeighbour = function(_, other)
        return not parties[other].exile and neighbours[parties[other].tag] == true
    end
    country.GetPool = function()
        return { Get = function(_, good)
            assert(good == CGoodsPool._MONEY_)
            return fixed(money)
        end }
    end
    local unit = {
        IsCapitalShip = function() return request.capital end,
        GetBuildCostMP = function() return fixed(milli(request.mp)) end,
        GetBuildCostIC = function() return fixed(milli(request.base_ic)) end,
        GetBuildTime = function() return fixed(milli(request.time)) end
    }
    local incomplete
    local function canSell(row)
        if row.tag == buyer.tag or blocked[row.tag] or row.at_war > 0 then return false end
        if #request.usable_by > 0 then
            local allowed = false
            for _, name in ipairs(request.usable_by) do if name == row.tag then allowed = true end end
            if not allowed then return false end
        end
        local product = false
        for _, name in ipairs(row.products) do if name == request.key then product = true break end end
        if not product then return false end
        if not known(row) or #row.registration ~= 1 or #row.inward > 1 or #row.outward > 1
            or row.tag == frame.player and #row.outward ~= 1
            or row.threat_milli < 0 or (#row.factions == 0 and not headsKnown) then
            if not incomplete then
                local field = #row.positions ~= 1 and "alignment" or #row.continents ~= 1 and "capital.continent"
                    or #row.registration ~= 1 and "registry_position" or #row.outward ~= 1 and "buyer_relation"
                    or #row.inward > 1 and "seller_strategy" or row.threat_milli < 0 and "threat"
                    or (#row.factions == 0 and not headsKnown) and "faction_leader" or "ideology_or_faction"
                incomplete = row.tag .. "." .. field .. " design=" .. request.key
            end
            return false
        end
        return true
    end
    for _, row in ipairs(frame.sellers) do
        if canSell(row) then
            local seller, other = party(row)
            local view, strategy = row.outward[1], row.inward[1] or reviews[row.tag]
            seller.GetTechnologyStatus = function()
                return { IsUnitAvailable = function(_, design) return design == unit end }
            end
            seller.GetStrategy = function()
                if not strategy then error({ [rating] = row.tag }) end
                return {
                    GetAntagonism = function() return strategy.antagonism end,
                    GetFriendliness = function() return strategy.friendliness end
                }
            end
            row.spam = 0
            if row.tag == frame.player and view.until_units[1] then
                local days = quotient(view.until_units[1], frame.units_per_day) - quotient(frame.now, frame.units_per_day)
                row.spam = 10 * math.max(0, days + 24)
            end
            row.relation = view and {
                GetValue = function() return { GetTruncated = function() return quotient(milli(view.relation), 1000) end } end,
                GetThreat = function() return fixed(row.threat_milli) end,
                IsGuaranteed = function() return row.guaranteed == 1 end,
                HasFriendlyAgreement = function() return row.friendly_agreement == 1 end,
                IsFightingWarTogether = function() return row.fighting_together == 1 end
            }
            local bucket = view and strategy and statuses or unpriced
            bucket[#bucket + 1] = { position = row.registration[1],
                HasWar = function() return row.at_war > 0 end,
                GetTarget = function() return other end }
        end
    end
    if #statuses == 0 and #unpriced == 0 then
        if incomplete then unavailable(incomplete) end
        return { status = "no_seller" }
    end
    table.sort(statuses, function(left, right) return left.position < right.position end)
    local result = { status = "no_bid" }
    local ai = {
        GetCountryAlignmentDistance = function(_, left, right) return alignmentDistance(left, right) end,
        GetSpamPenalty = function(_, other) return parties[other].spam end,
        GetRelation = function(_, actor, other)
            assert(actor == tag)
            local seller = parties[other]
            if not seller.relation then error({ [noRelation] = seller.tag }) end
            return seller.relation
        end,
        PostAction = function(_, command)
            local recipient = command:GetRecipient()
            assert(command:GetActor() == tag and parties[recipient] and command:GetSubunit() == unit)
            local serial, parallel = command:GetSerial(), command:GetParalell()
            if serial < 1 or serial > 99 or parallel ~= 1 or command.money < 0
                or command.money * serial > money or request.charge_milli / 1000 * serial > manpower then
                result.status = "budget"
                return
            end
            result.status = "proposed"
            result.offer = { buyer = buyer.tag, seller = tostring(recipient), design = request.key,
                money_milli = command.money, serial = serial, parallel = parallel }
        end
    }
    local limit = request.charge_milli > 0 and math.floor(manpower * 1000 / request.charge_milli) or request.need
    local function solicit()
        local data = {
            ministerCountry = country, ministerTag = tag, ministerAI = ai,
            TechStatus = { IsUnitAvailable = function(_, design) return design == unit and request.unlocked end },
            UnitNeeds = { [request.index] = math.min(request.need, limit) },
            ManpowerTotal = math.min(request.available_mp, single(manpower))
        }
        Support_License.ProductionCheck({ Name = request.key, Type = request.category,
            Serial = request.serial, Index = request.index }, data)
    end
    local success, reason = runWith("licence", frame, {
        CCurrentGameState = { GetFactions = function() return iterate(factions) end },
        CSubUnitDataBase = { GetSubUnit = function(key) if key == request.key then return unit end end },
        CLicenceTechnologyAction = licenceAction, CFixedPoint = fixedPrice
    }, function()
        if #unpriced > 0 then
            local lookup, nextSeller = {}, iterate(unpriced)
            country.GetDiplomacy = function() return nextSeller end
            while true do
                local probed, issue = pcall(solicit)
                if probed then break end
                if type(issue) ~= "table" then error(issue) end
                local seller, absent = rawget(issue, rating), rawget(issue, noRelation)
                if seller then
                    lookup[seller] = true
                    incomplete = incomplete or seller .. ".seller_strategy design=" .. request.key
                elseif absent then
                    incomplete = incomplete or absent .. ".buyer_relation design=" .. request.key
                else
                    error(issue)
                end
            end
            if next(lookup) and not frame.ratings then
                result = { status = "rate", lookup = lookup }
                return
            end
        end
        if #statuses > 0 then
            country.GetDiplomacy = function() return iterate(statuses) end
            solicit()
        elseif incomplete then
            unavailable(incomplete)
        end
    end)
    if not success then return { status = failure(reason) } end
    return result
end

local materials = { "energy", "metal", "rare_materials", "crude_oil" }

local function industryReadings(frame, api)
    local resources = frame.resources
    if not resources or resources.ready_count ~= 1 then return false end
    local industrial = single(frame.base_ic * (1 + single(resources.tech) + single(resources.global)))
    local needs = { energy = 2 * industrial, metal = industrial, rare_materials = industrial / 2 }
    local costs, imports = {}, {}
    api.CGoodsPool = {}
    for _, key in ipairs(materials) do
        if resources.output[key] < 0 then return false end
        local used = resources.used[key]
        if used < 0 and key ~= "crude_oil" then return false end
        if used >= 0 then costs[key] = milli(used) end
        imports[key] = 0
        api.CGoodsPool["_" .. string.upper(key) .. "_"] = key
    end
    for _, direction in ipairs(resources.trades) do
        for _, route in ipairs(direction) do
            if route.status == "settled" then
                if route.day < 0 or route.day ~= route.attempt then return false end
                for _, key in ipairs(materials) do
                    local debit = route.sent[key]
                    if not debit or debit < 0 then return false end
                    if costs[key] then costs[key] = costs[key] + debit end
                end
            elseif route.status ~= "unattempted" and route.status ~= "inactive_convoy"
                and route.status ~= "insufficient_stock" then return false end
        end
    end
    for _, route in ipairs(frame.deliveries) do
        if route.status == "settled" then
            if route.last_day < 0 or route.last_day ~= resources.delivery_day then return false end
            if (route.source_pool_kind ~= "nation" and route.source_pool_kind ~= "local")
                or (route.destination_pool_kind ~= "nation" and route.destination_pool_kind ~= "local") then return false end
            local posting = route.daily.posting
            local inbound, outbound = route.destination_pool_kind == "nation", route.source_pool_kind == "nation"
            if posting ~= nil then
                if type(posting) ~= "table" or type(posting.inbound) ~= "boolean"
                    or type(posting.outbound) ~= "boolean" or type(posting.milli) ~= "table" then return false end
                inbound, outbound = posting.inbound, posting.outbound
            end
            for _, key in ipairs(materials) do
                local amount = route.daily[key]
                if not amount or amount < 0 then return false end
                local raw = posting and posting.milli[key]
                if not posting then raw = milli(amount)
                elseif raw == nil and amount == 0 then raw = 0 end
                if type(raw) ~= "number" or raw < 0 or raw ~= math.floor(raw) then return false end
                if outbound and costs[key] then costs[key] = costs[key] + raw end
                if inbound then imports[key] = imports[key] + raw end
            end
        elseif route.status ~= "same_pool_noop" and route.status ~= "invalid_reclaimed"
            and route.status ~= "unallocated" and route.status ~= "allocated" then return false end
    end
    if imports.crude_oil > 0 and not costs.crude_oil then return false end
    api.CResourceValues = function()
        return { GetResourceValues = function(self, owner, key)
            if costs[key] then self.vDailyExpense = single(math.max(costs[key] / 1000, needs[key] or 0)) end
            self.vDailyHome = single(resources.output[key])
            self.vConvoyedIn = single(imports[key] / 1000)
        end }
    end
    return true
end

local function underground(frame)
    local owners, total = {}, 0
    for _, owner in ipairs(frame.owners) do
        if #owner.sites > 0 then
            if #owner.registration ~= 1 then unavailable("country.registry_position." .. owner.tag) end
            owner.rank = owner.tag == frame.tag and 3 or (owner.allied > 0 and 1 or 2)
            owner.total = 0
            for _, site in ipairs(owner.sites) do
                local raw = site.infrastructure > 0 and milli(site.infrastructure)
                    or (site.raw_if_needed and site.raw_if_needed[1])
                if not raw then unavailable("infra." .. site.id) end
                site.weight = quotient(raw * 50, 1000) * (owner.rank == 3 and 3 or 1)
                owner.total = owner.total + site.weight
            end
            total = total + owner.total
            owners[#owners + 1] = owner
        end
    end
    if total == 0 then return { status = "no_target" } end
    table.sort(owners, function(left, right)
        if left.rank ~= right.rank then return left.rank < right.rank end
        if left.rank == 2 and left.seat ~= right.seat then return left.seat < right.seat end
        return left.registration[1] < right.registration[1]
    end)
    local pick = 757147 % total
    for _, owner in ipairs(owners) do
        if pick < owner.total then
            table.sort(owner.sites, function(left, right) return left.id < right.id end)
            for _, site in ipairs(owner.sites) do
                if pick < site.weight then return { status = "target", province = site.id } end
                pick = pick - site.weight
            end
        end
        pick = pick - owner.total
    end
    return { status = "no_target" }
end

local function prepareBuildings(frame, country, api, technology, tag)
    local index = frame.building_index[1]
    local queued, levels, readings = {}, {}, {}
    local function membership(ids)
        local found = {}
        for _, id in ipairs(ids) do found[id] = true end
        return found
    end
    local controlled = membership(index.controlled)
    local occupied = membership(index.occupied)
    local ports = membership(index.ports)
    local front = membership(index.front[1] or {})
    for _, column in ipairs(index.columns) do
        local values = {}
        for _, item in ipairs(column.values) do values[item.id] = item.level end
        levels[column.key] = values
    end
    local function level(id, key)
        return levels[key] and levels[key][id] or 0
    end
    local provinceMethods = {
        GetProvinceID = function(self) return self.id end,
        GetOwner = function(self) if not occupied[self.id] then return tag end end,
        GetController = function() return tag end,
        IsFrontProvince = function(self) return front[self.id] == true end,
        HasBuilding = function(self, building) return level(self.id, building.key) > 0 end,
        GetBuilding = function(self, building)
            local amount = level(self.id, building.key)
            if not readings[amount] then
                local reading = fixed(amount * 1000)
                readings[amount] = { GetMax = function() return reading end }
            end
            return readings[amount]
        end,
        GetCurrentConstructionLevel = function(self, building)
            return queued[self.id] and queued[self.id][building.key] or 0
        end
    }
    local prototype = { __index = provinceMethods }
    local function province(id)
        if not controlled[id] then return nil end
        if controlled[id] == true then controlled[id] = setmetatable({ id = id }, prototype) end
        return controlled[id]
    end
    local selected = frame.underground and frame.underground[1]
    local target = selected and selected.province
    local function allowed(building, province)
        if not building or not province or not frame.active_buildings[building.key] then return false end
        if building.key == "underground" and province.id ~= target then return false end
        return (not building.port or ports[province.id]) and building.time > 0 and building.ic > 0
            and level(province.id, building.key) < building.maximum
            and province:GetCurrentConstructionLevel(building) == 0
    end
    for _, building in ipairs(frame.building_types) do
        building.GetIndex = function() return building.key end
    end
    local function reserve(id, key, amount)
        if not queued[id] then queued[id] = {} end
        queued[id][key] = amount
    end
    for _, line in ipairs(frame.sites) do
        reserve(line.id, line.key, line.remaining)
    end
    for _, targets in ipairs(frame.underground_targets or {}) do
        for _, id in ipairs(targets) do reserve(id, "underground", 1) end
    end
    country.GetRandomUnderGroundTarget = function() return target or 0 end
    local facilities, low, high = {}, {}, {}
    local infra, naval = levels.infra or {}, levels.naval_base or {}
    local industry, air = levels.industry or {}, levels.air_base or {}
    for _, id in ipairs(index.controlled) do
        local size = infra[id]
        if size and size > 1 and not front[id] then
            if naval[id] or industry[id] or air[id] then facilities[#facilities + 1] = id end
            if size < 7 then low[#low + 1] = id
            elseif size < 10 then high[#high + 1] = id end
        end
    end
    local function availableSites(ids)
        local result = {}
        for _, id in ipairs(ids) do
            if not queued[id] or not queued[id].infra then result[#result + 1] = id end
        end
        return result
    end
    local scan = index.controlled
    country.GetControlledProvinces = function() return iterate(scan) end
    country.GetActingCapitalLocation = function() return required(province(frame.capital), "capital.controlled") end
    country.GetTotalCoreBuildingLevels = function(_, key) return fixed(required(index[key], "building_index." .. key) * 1000) end
    country.GetBuildCost = function(_, building)
        return fixed(required(buildCost(frame, building, 0, false), "building_price." .. building.key))
    end
    country.IsBuildingAllowed = function(_, building, site) return allowed(building, site) end
    technology.IsBuildingAvailable = function(_, building)
        return building and frame.active_buildings[building.key]
            and buildCost(frame, building, 0, false) ~= nil
    end
    local haveReadings = industryReadings(frame, api)
    local coreLoop = CoreProvincesLoop
    api.CoreProvincesLoop = function(buildings, rocketCap, reactorCap)
        local buildIndustry, buildInfra = buildings.lbIndustry, buildings.lbInfra
        if not haveReadings then buildings.lbIndustry = false end
        buildings.lbInfra = false
        scan = facilities
        local candidates = coreLoop(buildings, rocketCap, reactorCap)
        scan = index.controlled
        buildings.lbIndustry, buildings.lbInfra = buildIndustry, buildInfra
        if buildInfra then
            candidates.PrvLowInfra69 = availableSites(low)
            candidates.PrvLowInfra99 = availableSites(high)
        end
        return candidates
    end
    api.CBuildingDataBase = { GetBuilding = function(key) return frame.buildings[key] end }
    api.CCurrentGameState.GetProvince = function(id)
        return province(id) or { GetController = function()
            local owner = frame.other_controllers[id]
            if owner then return api.CCountryDataBase.GetTag(owner) end
        end }
    end
    api.CConstructBuildingCommand = function(owner, building, id, serial)
        local site = province(id)
        local kind = "building"
        if building.key == "underground" and id == target then
            kind = "underground"
            site = setmetatable({ id = id }, prototype)
        end
        local valid = owner == tag and serial == 1 and allowed(building, site)
        return { kind = kind, key = building.key, province = id, serial = serial,
            valid = valid, IsValid = function() return valid end,
            cost = buildCost(frame, building, 0, false), commit = function() reserve(id, building.key, serial) end }
    end
end

local modulus, sign = 4294967296, 2147483648
local function product(left, right)
    return ((left % 65536) * right + math.floor(left / 65536) * (right % 65536) * 65536) % modulus
end

local function xor(left, right, mask)
    local result, place = 0, 1
    while left > 0 or right > 0 do
        local bit = right % 2
        if mask then
            bit = bit * (mask % 2)
            mask = math.floor(mask / 2)
        end
        if left % 2 ~= bit then result = result + place end
        left, right, place = math.floor(left / 2), math.floor(right / 2), place * 2
    end
    return result
end

local function shift(value, divisor)
    if value >= sign then value = value - modulus end
    return math.floor(value / divisor) % modulus
end

local function workerDraw(seed)
    local current, pair = seed
    for ordinal = 1, 397 do
        if current >= sign then current = modulus - 1 - current end
        if current >= 1073741824 then current = current + 1 - 2 * (current % 2) end
        current = (product(current, 1812433253) + ordinal) % modulus
        if ordinal == 1 then pair = seed - seed % sign + current % sign end
    end
    local word = xor(current, shift(pair, 2))
    if pair < sign and pair % 2 == 1 then word = xor(word, 0x9908B0DF) end
    word = xor(word, shift(word, 2048))
    word = xor(word, word * 128 % modulus, 0xFF3A58AD * 128 % modulus)
    word = xor(word, word * 32768 % modulus, 0xFFFFDF8C * 32768 % modulus)
    return xor(word, shift(word, 262144))
end

local function sharedTransports(frame, key)
    local count = frame[key]
    if not count or count < 0 then unavailable("auto_work." .. key) end
    return count
end

local function prioritize(frame)
    if #frame.queue < 2 then return nil end
    local head, rest, known = {}, {}, {}
    local urgency = frame.minister_desperation
    for _, line in ipairs(frame.queue) do
        if not line.id or line.id < 0 or known[line.id] then return nil end
        known[line.id] = true
        local move = false
        local first = line.parts[1] and frame.types[line.parts[1].key]
        if line.status and line.status >= 0 and line.status < 0.98 then
            if line.kind == "convoy" then
                move = frame.convoys * 2 < sharedTransports(frame, "transports_needed")
            elseif line.kind == "military" and urgency and urgency > 600 and first and first.branch == "land" then
                local raw = math.floor(line.status * 1000)
                if raw == 0 then
                    move = true
                elseif line.duration and line.duration > 0 and line.progress and line.progress >= 0 then
                    local days = quotient((milli(line.duration) - milli(line.progress)) * 1000, raw)
                    move = quotient(days, 1000) < 120
                end
            end
        end
        local destination = move and head or rest
        destination[#destination + 1] = line.id
    end
    if #head == 0 or (#head == 1 and head[1] == frame.queue[1].id) then return nil end
    local order = script.list()
    for index = #head, 1, -1 do order[#order + 1] = head[index] end
    for _, id in ipairs(rest) do order[#order + 1] = id end
    return order
end

local function orderGap(frame)
    if frame.orders_ready == 1 then return nil end
    local facts = frame.order_gaps and frame.order_gaps[1]
    if not facts then return "orders_ready" end
    if not facts.catalog then return "technology.catalog_ready" end
    if facts.current ~= 1 then return "technology.source_levels" end
    if not facts.difficulty then return "modifier_inputs.difficulty_ready" end
    if #facts.missing > 0 then return "modifier_inputs.missing:" .. table.concat(facts.missing, ",") end
    return "triggered_modifier.definition"
end

local function tick(frame)
    frame.at_war = frame.wars > 0
    local used, building = queueCost(frame)
    if not used or frame.ic <= 0 or frame.production_q15 < 0 or frame.production_q15 > scale then
        return { status = "budget" }
    end
    local given = math.floor(frame.production_q15 * frame.ic * 1000 / scale)
    local orders = script.list()
    frame.requisitions = script.list()
    local country, tag = countryFor(frame)
    country.GetICPart = function(_, category)
        assert(category == "production")
        return fixed(given)
    end
    country.GetUsedIC = function() return fixed(used) end
    country.GetActingCapitalLocation = function()
        return { GetProvinceID = function() return frame.capital end }
    end
    local technology = { GetLevel = function(_, key)
            assert(key == "superior_firepower")
            return frame.firepower
    end }
    country.GetTechnologyStatus = function() return technology end
    local spare, gap = spareManpower(frame)
    gap = orderGap(frame) or gap
    if not frame.catalog then gap = "catalog"
    elseif not frame.seed then gap = "seed"
    elseif not frame.origin then gap = "world.clock.origin_units"
    elseif not frame.registration or #frame.registration ~= 1 then gap = "country.registry_position"
    elseif not gap and not (frame.building_index and frame.building_index[1]) then gap = "building_index" end
    country.HasExtraManpowerLeft = function() return spare end
    country.GetNumOfPorts = function() return frame.ports end
    country.GetNumOfAirfields = function() return frame.airfields end
    country.GetTotalConvoyTransports = function()
        return sharedTransports(frame, "transports_at_sharing")
    end
    country.GetTotalNeededConvoyTransports = function()
        return sharedTransports(frame, "transports_on_convoys_at_sharing") + sharedTransports(frame, "transports_needed")
    end
    country.GetEscorts = function() return frame.escorts end
    country.GetConvoyBuildCost = function() return fixed(required(convoyPrice(frame, "convoy"), "convoy_inputs.convoy")) end
    country.GetEscortBuildCost = function() return fixed(required(convoyPrice(frame, "escort"), "convoy_inputs.escort")) end
    local remaining, pool = given - used, milli(frame.manpower)
    frame.manpower_left = frame.manpower
    local ai = { Post = function(_, order)
        if not order.valid or not order.cost or order.cost <= 0 then return end
        if order.manpower and order.manpower > pool then return end
        remaining = math.max(0, remaining - order.cost)
        pool = pool - (order.manpower or 0)
        if order.commit then
            order.commit()
            order.commit = nil
        end
        order.IsValid = nil
        orders[#orders + 1] = order
    end }
    local priority
    local minister = {
        PrioritizeBuildQueue = function() priority = prioritize(frame) end,
        GetCountryTag = country.GetCountryTag,
        GetOwnerAI = function() return ai end,
        CountTransportsUnderConstruction = function() return building.convoy end,
        CountEscortsUnderConstruction = function() return building.escort end
    }
    local construct = ConstructConvoys
    local api = {
        CDistributionSetting = { _PRODUCTION_PRODUCTION_ = "production" },
        CCurrentGameState = {
            GetPlayer = function() return frame.player end,
            GetCurrentDate = function() return { GetYear = function() return frame.year end } end
        },
        CTechnologyDataBase = { GetTechnology = function(key) return key end },
        defines = { economy = { CONVOY_CONSTRUCTION_SIZE = frame.rules.batch_size } },
        CConstructConvoyCommand = function(owner, escort, serial)
            assert(owner == tag and serial > 0 and serial == math.floor(serial))
            return { kind = "shipping", escort = escort, serial = serial, valid = true,
                cost = convoyPrice(frame, escort and "escort" or "convoy") }
        end,
        ConstructConvoys = function(available)
            if frame.rules.batch_size <= 0 then unavailable("convoy_definition.batch_size") end
            if frame.capital <= 0 then unavailable("capital.source_id") end
            local left = construct(available)
            if gap and left > 0.1 then unavailable(gap) end
            return left
        end
    }
    if not gap then
        prepareRelations(frame, country, api, tag)
        prepareUnits(frame, country, api, technology, ai, tag)
        prepareBuildings(frame, country, api, technology, tag)
    end
    if not math.mod then api.math = setmetatable({ mod = math.fmod }, { __index = math }) end
    if frame.seed and frame.origin and frame.registration and #frame.registration == 1 then
        local seed = (product(frame.origin, 2654435761) + frame.seed % modulus * 40503
            + math.floor(frame.seed / modulus) + product(frame.registration[1] + 1, 2246822519)
            + 4 * 0x9E3779B9) % modulus
        math.randomseed(seed)
        api.CCurrentGameState.GetAIRand = function() return workerDraw(seed) end
    else
        api.CCurrentGameState.GetAIRand = function() unavailable(gap) end
    end
    local success, reason = runWith("tick", frame, api, function() ProductionMinister_Tick(minister) end)
    if not success then
        return { status = failure(reason),
            orders = orders, priority = priority, unused_milli = remaining }
    end
    return { status = #orders > 0 and "ordered" or (#frame.requisitions > 0 and "enquiry" or
            (priority and "prioritized" or "idle")),
        orders = orders, requisitions = frame.requisitions, priority = priority, unused_milli = remaining }
end

local landRoles = {
    police_brigade = 5, garrison_brigade = 5, militia_brigade = 5,
    bergsjaeger_brigade = 6, marine_brigade = 7, paratrooper_brigade = 8
}

local function brigadeRole(division)
    if division.radio > 1000 then return 0 end
    return landRoles[division.key] or (division.softness < 500 and 3)
        or (division.width < 1000 and 1) or (division.speed >= 6000 and 4) or 2
end

local function formation(target)
    target.count = #target.parts
    if target.branch == "naval" then
        target.transports, target.submarines = target.count > 0, true
        for _, part in ipairs(target.parts) do
            if part.key ~= "transport_ship" then target.transports = false end
            if part.key ~= "submarine" then target.submarines = false end
        end
    elseif target.branch == "land" then
        local softness, speed, role = 0, 0, 9
        target.wide, target.narrow = 0, 0
        for _, part in ipairs(target.parts) do
            if part.key == "hq_brigade" then role = 0 end
            role = math.min(role, landRoles[part.key] or 9)
            softness, speed = softness + part.softness, speed + part.speed
            if part.base_width < 1000 then target.narrow = target.narrow + 1
            else target.wide = target.wide + 1 end
        end
        if target.count > 0 then
            if role ~= 0 and math.floor(softness / target.count) < 500 then role = 3 end
            if role == 9 then
                role = math.floor(speed / target.count) >= 6000 and 4 or target.narrow * 2 >= target.count and 1 or 2
            end
        end
        target.role = role
    end
end

local widthClasses, wideOnly, zeroOnly = 3, 1, 2

local function queueKind(target)
    if target.branch == "land" then
        if target.role == 0 or target.count > 3 then return end
        local role = target.role >= 3 and target.role <= 8 and target.role or 0
        return role * widthClasses + (target.wide == 3 and zeroOnly or target.narrow > 0 and wideOnly or 0)
    end
    if target.count * 10 >= 100000 then return end
    if target.branch == "air" then
        if target.aboard == 1 then return "cag" end
        if target.aboard == 0 and target.count <= 2 then return "air" end
    elseif target.branch == "naval" then
        return target.submarines and "submarine" or target.transports and "transport_ship" or "mixed"
    end
end

local function beforeTarget(left, right)
    return left.count < right.count or left.count == right.count and left.index < right.index
end

local function enqueue(queues, target, kind)
    if not kind then return end
    if not queues[kind] then queues[kind] = {} end
    local heap = queues[kind]
    local index = #heap + 1
    while index > 1 do
        local parent = math.floor(index / 2)
        if not beforeTarget(target, heap[parent]) then break end
        heap[index] = heap[parent]
        index = parent
    end
    heap[index] = target
end

local function refreshHead(queues, kind, target)
    local heap, current = queues[kind], target
    local nextKind = queueKind(target)
    if nextKind ~= kind then
        current = table.remove(heap)
        enqueue(queues, target, nextKind)
        if #heap == 0 then return end
    end
    local index = 1
    while index * 2 <= #heap do
        local child = index * 2
        if heap[child + 1] and beforeTarget(heap[child + 1], heap[child]) then child = child + 1 end
        if not beforeTarget(heap[child], current) then break end
        heap[index] = heap[child]
        index = child
    end
    heap[index] = current
end

local function head(queues, kind)
    local heap = queues[kind]
    return heap and heap[1]
end

local function earlier(left, right)
    if right and (not left or beforeTarget(right, left)) then return right end
    return left
end

local function landHead(queues, role, width)
    local base = role * widthClasses
    local candidate = head(queues, base)
    if width == 0 then return earlier(candidate, head(queues, base + zeroOnly)) end
    if width >= 1000 then return earlier(candidate, head(queues, base + wideOnly)) end
    return candidate
end

local function weighted(best, factor, other, weight)
    if other then
        if not best then return other, weight end
        local score, challenger = best.count * factor, other.count * weight
        if challenger < score or challenger == score and other.index < best.index then return other, weight end
    end
    return best, factor
end

local function joinTarget(area, order)
    local queues, target = area.queues
    if order.branch == "land" then
        local role, width = brigadeRole(order), order.width
        target = landHead(queues, 0, width)
        if role == 3 or role == 4 then
            local factor
            target, factor = weighted(target, 2, landHead(queues, role, width), 1)
            target = weighted(target, factor, landHead(queues, 7 - role, width), 6)
        elseif role >= 5 and role <= 8 then
            target = earlier(target, landHead(queues, role, width))
        end
    elseif order.branch == "naval" then
        target = head(queues, "submarine")
        if order.key ~= "submarine" then target = earlier(target, head(queues, "mixed")) end
        if order.key == "transport_ship" then target = earlier(target, head(queues, "transport_ship")) end
    elseif order.branch == "air" then
        target = head(queues, order.cag and "cag" or "air")
    end
    if not target then return end
    local kind = queueKind(target)
    target.count = target.count + 1
    if order.branch == "land" then
        if order.width < 1000 then target.narrow = target.narrow + 1
        else target.wide = target.wide + 1 end
    elseif order.branch == "naval" then
        target.transports = order.key == "transport_ship" and (target.transports or target.count == 1)
        target.submarines = target.submarines and order.key == "submarine"
    end
    refreshHead(queues, kind, target)
    return target
end

local function supplyOrder(network)
    if not network then return end
    local edges, positions, stack, position = {}, {}, {}, 0
    for _, site in ipairs(network.provinces) do edges[site.province] = site.edges end
    for _, site in ipairs(network.provinces) do
        if not positions[site.province] then
            stack[1] = site.province
            while #stack > 0 do
                local province = stack[#stack]
                stack[#stack] = nil
                if not positions[province] then
                    position = position + 1
                    positions[province] = position
                    local borders = edges[province]
                    for index = #borders, 1, -1 do
                        local neighbor = borders[index]
                        if edges[neighbor] and not positions[neighbor] then stack[#stack + 1] = neighbor end
                    end
                end
            end
        end
    end
    return positions
end

local function deploymentThreat(reserve, penalty)
    if reserve == nil then return nil end
    local amount = milli(defines.diplomacy.REGULAR_CONSTRUCTION_THREAT_IMPACT)
    if not reserve then return amount end
    local factor = 1000 + milli(required(penalty, "production_modifier_fields.reserves_penalty_size"))
    return quotient(quotient(amount * factor, 1000) * 1000, 5000)
end

local function orderedDeployment(frame)
    local commands = script.list()
    local order, target = frame.waiting[1], frame.targets[1]
    if #frame.waiting == 1 and #frame.targets == 1 and order.count == 1
        and order.branch == target.branch and order.cag_count == 0 then
        local province, nearest
        for _, area in ipairs(frame.areas) do
            if area.branch == order.branch then
                for _, site in ipairs(area.places) do
                    if site == target.province then
                        province = site
                        break
                    end
                    if order.branch == "land" then
                        local squared = require("dillen_map_distance").squared(target.province, site)
                        if squared then
                            local distance = math.floor(math.sqrt(squared))
                            if not nearest or distance < nearest or distance == nearest and site < province then
                                province, nearest = site, distance
                            end
                        end
                    end
                end
            end
        end
        if province then
            commands[1] = {
                project = order.id, recipient = 1, province = province, station = target.province,
                attach = false, threat = deploymentThreat(order.reserve, frame.penalty)
            }
        end
    end
    return { status = #commands > 0 and "ready" or "idle", commands = commands }
end

local function deployment(frame)
    if frame.mode == "ordered" then return orderedDeployment(frame) end
    local areas, commands = {}, script.list()
    local positions = supplyOrder(frame.traversal and frame.traversal[1])
    for _, area in ipairs(frame.areas) do
        area.home, area.queues = {}, {}
        for _, province in ipairs(area.places) do area.home[province] = true end
        local first
        for _, province in ipairs(area.best) do
            local position = positions and positions[province]
            if area.home[province] and (not area.destination or position and (not first or position < first)) then
                area.destination, first = province, position
            end
        end
        areas[area.branch] = area
    end
    for index, target in ipairs(frame.targets) do
        local area = areas[target.branch]
        if area and area.home[target.province] and #target.parts == target.count
            and (target.branch ~= "land" or target.count <= 3) then
            formation(target)
            target.index = index
            enqueue(area.queues, target, queueKind(target))
        end
    end
    local fleets = frame.carriers[1] and frame.carriers[1].fleets
    local vacant, posted
    if fleets then
        for _, fleet in ipairs(fleets) do
            if fleet.free > 0 then
                vacant = fleet
                break
            end
        end
    end
    for _, order in ipairs(frame.waiting) do
        local area = areas[order.branch]
        if area and order.count > 0 then
            order.cag = order.branch == "air" and required(order.cag_count, "waiting.cag_count") == order.count
            local target = order.count == 1 and joinTarget(area, order)
            local province
            if target then
                province = target.province
            elseif not order.cag then
                province = area.destination
            elseif vacant and (not posted or vacant == fleets[1]) then
                posted = true
                if #vacant.sites == 1 and area.home[vacant.sites[1]] then province = vacant.sites[1] end
            end
            if province then
                posted = true
                commands[#commands + 1] = {
                    project = order.id, province = province, recipient = target and target.index or 0,
                    attach = frame.played == 1 and not target and not order.cag,
                    threat = deploymentThreat(order.reserve, frame.penalty)
                }
            end
        end
    end
    return { status = #commands > 0 and "ready" or "idle", commands = commands }
end

local function commandFigures(frame)
    local totals = { soft_attack = 0, hard_attack = 0, air_attack = 0, sea_attack = 0, strategic_attack = 0 }
    local adjusters = { river = 0, fort = 0, amphibious = 0 }
    local slowest, submarines = nil, 0
    for _, part in ipairs(frame.parts) do
        local function stat(key)
            return milli(part.paid[key] or part.base[key] or 0)
        end
        local speed = stat("maximum_speed")
        if not slowest or speed < slowest then slowest = speed end
        if part.base.is_sub then submarines = submarines + 1 end
        local counts = frame.kind == "navy" or frame.kind == "air" or stat("combat_width") > 0
        if not counts then
            local strength, organisation = part.strength[1], part.organisation[1]
            if not strength or not organisation then unavailable("force.military") end
            counts = milli(strength) >= 100 and milli(organisation) >= 1000
        end
        if counts then
            for key, amount in pairs(totals) do totals[key] = amount + stat(key) end
            for key, amount in pairs(adjusters) do
                local terrain = part.base[key]
                if terrain and terrain.attack then adjusters[key] = amount + milli(terrain.attack) end
            end
        end
    end
    local count = #frame.parts
    local function positive(amount)
        return count > 0 and quotient(amount, count) > 0
    end
    local fast = slowest and slowest > 4000
    return {
        defence_modifier = (not slowest or slowest < 3000) and 10000,
        offence_modifier = fast and 10000,
        combat_move_speed = fast and 10000,
        river_attack = positive(adjusters.river) and 20000,
        fort_attack = positive(adjusters.fort) and 20000,
        amph_attack = positive(adjusters.amphibious) and 20000,
        defender_softness = totals.soft_attack > totals.hard_attack and 5000,
        strategic_attack = totals.strategic_attack > totals.air_attack and 10000,
        naval_attack = totals.sea_attack > totals.air_attack and 10000,
        tactical_attack = totals.soft_attack + totals.hard_attack > totals.air_attack and 10000
    }, submarines
end

local function serviceFile(path)
    local file = path:match("([^/\\]+%.txt)$")
    if not file then return end
    for position = 1, #file do
        if file:byte(position) > 127 then return end
    end
    return file
end

local function fileBefore(left, right)
    for position = 1, math.min(#left, #right) do
        local first, second = left:byte(position), right:byte(position)
        if first ~= second then return first < second end
    end
    return #left < #right
end

local function firstInService(officers, tied)
    if #tied == 1 then return tied[1] end
    local first, earliest, firstFile
    for _, index in ipairs(tied) do
        local origin = officers[index].service[1]
        local file = origin and serviceFile(origin.path)
        if not file or origin.line < 1 then return end
        if not earliest or fileBefore(file, firstFile) then
            first, earliest, firstFile = index, origin, file
        elseif file == firstFile then
            if origin.path ~= earliest.path then return end
            if origin.line < earliest.line or origin.line == earliest.line and origin.column < earliest.column then
                first, earliest = index, origin
            elseif origin.line == earliest.line and origin.column == earliest.column then
                first = nil
            end
        end
    end
    return first
end

local function deploymentCommander(frame)
    if #frame.officers == 0 then return { status = "idle" } end
    local traits = {}
    for _, trait in ipairs(frame.traits) do traits[string.lower(trait.source_key)] = trait end
    local suits, submarines = commandFigures(frame)
    local prefix = ({ navy = "NAVAL_RANK_", air = "AIR_RANK_" })[frame.kind]
    local function choose(firstSubmarine)
        suits.submarine_attack = firstSubmarine and 20000
        local best, tied = 0, {}
        for index, officer in ipairs(frame.officers) do
            local rank, skill = officer.state.rank, officer.state.skill
            if not skill or skill < 0 then unavailable("commander.state.skill") end
            local score = (skill + 1) * 1000
            if prefix then
                local key = prefix .. (rank >= 2 and rank <= 4 and rank or 1)
                local cap = defines.military[key]
                if not cap then unavailable(key) end
                if quotient(milli(cap), 1000) < #frame.parts then score = quotient(score, 100) end
            end
            for _, name in ipairs(officer.traits) do
                if #frame.traits == 0 then unavailable("commander.trait.definition") end
                local trait = traits[string.lower(name)]
                if trait then
                    for effect, bonus in pairs(suits) do
                        if bonus and trait[effect] ~= nil then score = score + bonus end
                    end
                end
            end
            if score > best then best, tied = score, { index }
            elseif score == best and score > 0 then tied[#tied + 1] = index end
        end
        return firstInService(frame.officers, tied)
    end
    local selected = choose(submarines > 0)
    if not selected or submarines > 0 and submarines < #frame.parts and choose(false) ~= selected then
        return { status = "missing_inputs" }
    end
    return { status = "ready", index = selected }
end

local function guarded(scope, callback)
    return function(frame)
        local success, result = pcall(callback, frame)
        if success then return result end
        diagnose(scope, frame, result)
        return { status = failure(result) }
    end
end

local function fundLine(frame)
    local scale = 32768
    local function fraction(pool, need)
        return math.min(scale, math.floor(pool * scale / need))
    end
    local function productQ15(left, right)
        return math.floor(left * right / scale)
    end
    local pool, free = frame.pool_q15, frame.free_q15
    local need = math.floor(frame.cost_milli * scale / 1000)
    local amount, spent = 0, 0
    if pool > 0 and need <= 0 then
        amount = 1000
    elseif pool > 0 then
        local first = frame.opening_free_q15 > 0 and fraction(free, need) or 0
        local provided = productQ15(first, need)
        amount = productQ15(first, 1000)
        free = free - provided
        pool = pool - provided
        if first < scale then
            local rest = fraction(math.max(0, pool), need - provided)
            local extra = productQ15(rest, scale - first)
            local wanted = productQ15(productQ15(extra, need), 1000)
            local book = frame.book
            local supported = math.min(quotient(frame.energy, 2) - frame.spent - book.consumer_charge_raw,
                frame.metal - frame.spent - book.consumer_charge_raw,
                (frame.rare - book.production_rare_raw - quotient(book.consumer_charge_raw, 2)) * 2)
            if wanted <= supported then
                spent = wanted
                pool = math.max(0, pool - (need - provided))
                amount = amount + productQ15(extra, 1000)
                if frame.opening_free_q15 > 0 and amount >= 999 then amount = 1000 end
            end
        end
    end
    local progress = frame.remainder_milli + amount
    return {
        pool_q15 = math.max(0, pool), free_q15 = free,
        spent_milli = spent, amount_milli = amount,
        production_rare_raw = frame.book.production_rare_raw + quotient(spent, 2),
        increase_cents = math.floor(progress / 10), remainder_milli = progress % 10
    }
end

local function aidDistribution(frame)
    local request, whole = frame.request, 100000
    local total, count, sum = 0, 0, 0
    local weights, locks, rows = {}, {}, {}
    for _, gift in ipairs(frame.entries) do
        total = total + gift.weight
    end
    for _, gift in ipairs(frame.entries) do
        local selected = gift.id == request.id
        local locked = frame.locks[gift.key] == true
        if selected and request.mode == "lock" then locked = not locked end
        if locked then locks[gift.key] = true end
        local slider = total > 0 and quotient(whole * gift.weight, total) or 0
        if not locked then
            if not selected then
                count = count + 1
            elseif request.mode == "drag" then
                slider = request.amount
            elseif request.mode == "more" then
                slider = math.min(whole, slider + 10)
            elseif request.mode == "less" then
                slider = math.max(0, slider - 10)
            end
        end
        weights[gift.key] = slider
        sum = sum + slider
    end
    local gap, spread = whole - sum, 0
    if request.id > 0 and request.mode ~= "lock" and count > 0 and math.abs(gap) > 5 then
        if math.abs(gap) < 10 then gap = gap < 0 and -10 or 10 end
        spread = quotient(gap, count)
    end
    for _, gift in ipairs(frame.entries) do
        local slider = weights[gift.key]
        if not locks[gift.key] and gift.id ~= request.id then
            slider = math.max(0, math.min(whole, slider + spread))
            weights[gift.key] = slider
        end
        if frame.ic then
            local raw = quotient(quotient(slider, 100) * frame.ic, 1000)
            rows[gift.key] = {
                position = slider, editable = not locks[gift.key],
                amount = string.format("%d.%03d", quotient(raw, 1000), raw % 1000)
            }
        end
    end
    return { weights = weights, locks = locks, rows = rows }
end

return {
    production_aid_distribution = aidDistribution,
    production_fund_line = fundLine,
    production_open_spending = openSpending,
    production_upkeep_terms = upkeepTerms,
    production_upkeep_batches = upkeepBatches,
    production_upkeep_batch = upkeepBatch,
    production_close_spending = closeSpending,
    production_sliders = guarded("sliders", sliders),
    production_balance = guarded("balance", balance),
    production_tick = guarded("tick", tick),
    production_deploy = guarded("deploy", deployment),
    production_commander = guarded("commander", deploymentCommander),
    production_licence = guarded("licence", licence),
    production_underground = guarded("underground", underground)
}
