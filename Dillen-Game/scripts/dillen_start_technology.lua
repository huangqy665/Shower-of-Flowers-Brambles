#!lua binary64
local function declarationOrder(rows)
    local ordered, positions = {}, {}
    assert(#rows > 0, "missing technology catalog")
    for _, row in ipairs(rows) do
        assert(type(row.order) == "number", "missing declaration order: " .. row.key)
        local index = row.order + 1
        assert(index == math.floor(index) and index >= 1 and index <= #rows
            and not ordered[index] and not positions[row.key:lower()],
            "invalid declaration order: " .. row.key)
        ordered[index] = row
        positions[row.key:lower()] = index
    end
    return ordered, positions
end

local function quotient(amount, divisor)
    if amount < 0 then return -math.floor(-amount / divisor) end
    return math.floor(amount / divisor)
end

local function raw(value)
    if value < 0 then return -math.floor(-value * 1000 + 0.5) end
    return math.floor(value * 1000 + 0.5)
end

local function abilityTerm(amount)
    local counted = math.min(math.max(amount, 0), 20000) - 5000
    if counted > 1000 then
        local guess = quotient(counted, 2)
        local difference
        repeat
            difference = quotient(guess * guess, 1000) - counted
            guess = guess - quotient(difference * 1000, 2 * guess)
        until math.abs(difference) <= counted
        counted = guess
    end
    return quotient(counted * 100, 1000)
end

local function abilityTerms(frame)
    local terms = {}
    for _, group in ipairs(frame.groups) do
        for _, name in ipairs(group) do
            terms[name:lower()] = raw(frame.knowledge[name] or 0)
        end
    end
    for _, provider in ipairs(frame.providers) do
        local name = provider.key:lower()
        assert(terms[name] and #provider.amounts == 1, "invalid sharing provider: " .. name)
        terms[name] = math.max(terms[name], raw(provider.amounts[1]))
    end
    for name, amount in pairs(terms) do terms[name] = abilityTerm(amount) end
    return terms
end

local function cost(row, terms, receipt)
    local bonus = row.nuclear and receipt.nuclear_raw or 0
    for name, weight in pairs(row.bonuses[1] or {}) do
        local term = terms[name:lower()]
        if term then
            bonus = bonus + quotient(term * raw(weight), 1000)
        else
            receipt.ignored_categories[name] = true
        end
    end
    local base = quotient((1000 + quotient(row.difficulty, 1) * 100) * 125000, 1000)
    local price = quotient(base * (1000 - math.min(900, bonus)), 1000)
    assert(price >= 100, "non-debiting technology " .. row.key)
    return price
end

local function due(row, level)
    if level <= 1 then return row.start end
    return row.first + (level - 2) * row.step
end

local function allows(block, any, levels, receipt, dependents, index, ordered, positions)
    local unknown
    for name, value in pairs(block) do
        if name == "or" or name == "and" or name == "not" then
            for _, group in ipairs(value) do
                local pass, reason = allows(group, name == "or", levels, receipt, dependents, index, ordered, positions)
                if reason then
                    unknown = reason
                else
                    if name == "not" then pass = not pass end
                    if pass == any then return any end
                end
            end
        elseif name == "any_owned_province" then
            for _, group in ipairs(value) do
                local building = group.has_building
                assert(building and receipt.buildings[building] ~= nil and next(group, "has_building") == nil
                    and next(group) == "has_building", "unsupported owned-province condition")
                if (receipt.buildings[building] > 0) == any then return any end
            end
        else
            local pass
            if name == "num_of_ports" then
                pass = receipt.home_ports >= value
            elseif name == "total_ic" then
                if receipt.ic_min < value and receipt.ic_max >= value then
                    unknown = "indeterminate total_ic"
                else
                    pass = receipt.ic_min >= value
                end
            else
                local dependency = assert(positions[name:lower()], "unsupported allow: " .. name)
                local watchers = dependents[dependency] or {}
                dependents[dependency] = watchers
                watchers[index] = true
                pass = (levels[ordered[dependency].key] or 0) >= value
            end
            if pass == any then return any end
        end
    end
    if unknown then return nil, unknown end
    return not any
end

local function buy(frame)
    local start = assert(tonumber(defines.start_date:match("^(%d+)%.")), "missing defines.start_date")
    local years = (frame.year - start) * 1000 + quotient((frame.month - 2) * 1000, 12) + 2000
    local core = 0
    for _, amount in ipairs(frame.cores) do core = core + raw(amount) end
    local initial = quotient(quotient(years * 3650, 1000) * math.min(5000, core), 1000)
    local receipt = {
        status = "applied", year = frame.year, month = frame.month, start_year = start,
        core_raw = core, initial_raw = initial, remaining_raw = initial, null_level = 0,
        purchases = script.list(), ignored_categories = {}, nuclear_raw = raw(frame.nuclear),
        home_ports = frame.home_ports, buildings = frame.buildings,
        ic_min = math.floor(frame.base_ic + frame.home_industry * frame.factory),
        ic_max = math.floor(frame.base_ic + frame.controlled_industry * frame.factory)
    }
    local catalog, positions = declarationOrder(frame.catalog)
    local levels = frame.levels
    if initial <= 0 then return { levels = levels, receipt = receipt } end
    local terms = abilityTerms(frame)
    local dependents, prices, scores = {}, {}, {}

    local function refresh(index)
        local row = catalog[index]
        local level = levels[row.key] or 0
        scores[index] = nil
        if row.folder:lower() == "theory_folder" or level >= math.max(1, row.limit)
            or (row.step == 0 and level >= 1) or due(row, level) >= frame.year then return end
        for _, clause in ipairs(row.allow) do
            local admitted, reason = allows(clause, false, levels, receipt, dependents, index, catalog, positions)
            if reason then error(row.key .. ": " .. reason) end
            if not admitted then return end
        end
        prices[index] = prices[index] or cost(row, terms, receipt)
        scores[index] = prices[index] * (due(row, level + 1) >= frame.year and 2 or 1)
    end

    for index = 1, #catalog do refresh(index) end
    while receipt.remaining_raw > 0 do
        local best, pick = receipt.null_level == 0 and 125000 or 99999000, nil
        for index = 1, #catalog do
            local score = scores[index]
            if score and score < best then best, pick = score, index end
        end
        if best == 99999000 then break end
        local key, level, price = "notech", 1, 125000
        if pick then
            key, price = catalog[pick].key, prices[pick]
            level = (levels[key] or 0) + 1
            levels[key] = level
            refresh(pick)
            if dependents[pick] then
                for index in pairs(dependents[pick]) do
                    if index ~= pick then refresh(index) end
                end
            end
        else
            receipt.null_level = 1
        end
        receipt.remaining_raw = receipt.remaining_raw - quotient(price, 100)
        receipt.purchases[#receipt.purchases + 1] = {
            key = key, level = level, cost_raw = price, ranked_raw = best, source_order = pick and pick - 1 or -1
        }
    end
    return { levels = levels, receipt = receipt }
end

local function evaluate(frame)
    local success, result = pcall(buy, frame)
    if success then return result end
    local report = rawget(_G, "dillen_diagnostic")
    if report then report("technology.start", frame.tag .. ": " .. tostring(result)) end
    return { receipt = { status = "unsupported", reason = tostring(result) } }
end

return { start_technology_buy = evaluate }
