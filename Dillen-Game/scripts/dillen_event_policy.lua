#!lua binary64
local singleLimit = 16777216
local nativeSingle = singleLimit + 1 == singleLimit
local minimumNormal = math.ldexp(1, -126)
local overflowThreshold = math.ldexp(33554431, 103)

local function single(value)
    if value == 0 then return 0 end
    local magnitude = math.abs(value)
    if magnitude >= overflowThreshold then
        return value < 0 and -math.huge or math.huge
    end
    if nativeSingle and magnitude >= minimumNormal then return value + 0 end
    local _, exponent = math.frexp(magnitude)
    local shift = math.max(exponent - 24, -149)
    local integral, fraction = math.modf(math.ldexp(magnitude, -shift))
    if fraction > 0.5 or (fraction == 0.5 and math.fmod(integral, 2) ~= 0) then
        integral = integral + 1
    end
    local rounded = math.ldexp(integral, shift)
    return value < 0 and -rounded or rounded
end

local function fixed(value)
    if value == math.floor(value) then return value end
    if math.abs(value) < 0.001 then return 0 end
    local decimal = string.format("%.15g", value)
    return tonumber(string.match(decimal, "^%-?%d+%.?%d?%d?%d?"))
end

local function thousandths(value)
    return tonumber((string.gsub(string.format("%.3f", value), "%.", "")))
end

local function chance(frame)
    local days = single(frame.days or 1)
    for _, modifier in ipairs(frame.modifiers or {}) do
        local factor = fixed(modifier)
        if math.abs(factor) > 16777.216 then
            factor = tonumber(string.format("%.0fe-3", single(thousandths(factor))))
        end
        days = single(days * factor)
    end
    if not (days > 0) then return 1 end
    local power = single(math.log(0.5) / days)
    local half = single(math.exp(power))
    if half == 0 then return 1 end
    half = single(math.exp(single(math.log(half))))
    return single(1 - half)
end

local limbBits, limbCount = 10, 7
local limbBase = 2 ^ limbBits
local topBase = 2 ^ (64 - (limbCount - 1) * limbBits)
local signBit = topBase / 2

local function splitInteger(number)
    local digits = {}
    for index = 1, limbCount do
        digits[index] = math.fmod(number, limbBase)
        number = math.modf(math.ldexp(number, -limbBits))
    end
    return digits
end

local function divideThousand(digits)
    local remainder, nonzero = 0, false
    for index = limbCount, 1, -1 do
        local value = remainder * limbBase + digits[index]
        digits[index] = math.floor(value / 1000)
        nonzero = nonzero or digits[index] ~= 0
        remainder = math.fmod(value, 1000)
    end
    return remainder, nonzero
end

local function modifiedDays(days, modifiers)
    if not modifiers or #modifiers == 0 then return days end
    local digits = splitInteger(thousandths(math.abs(days)))
    local negative = days < 0
    for _, modifier in ipairs(modifiers) do
        local raw = thousandths(fixed(modifier))
        if raw == 0 then return 0 end
        negative = negative ~= (raw < 0)
        local multiplier = splitInteger(math.abs(raw))
        local product, carry = {}, 0
        for index = 1, limbCount do
            for offset = 1, index do
                carry = carry + digits[offset] * multiplier[index + 1 - offset]
            end
            product[index] = math.fmod(carry, limbBase)
            carry = math.floor(carry / limbBase)
        end
        product[limbCount] = math.fmod(product[limbCount], topBase)
        if product[limbCount] >= signBit then
            carry = 1
            for index = 1, limbCount do
                carry = carry + limbBase - 1 - product[index]
                product[index] = math.fmod(carry, limbBase)
                carry = math.floor(carry / limbBase)
            end
            product[limbCount] = math.fmod(product[limbCount], topBase)
            negative = product[limbCount] == signBit or not negative
        end
        divideThousand(product)
        digits = product
    end
    local decimal, more = "", true
    while more do
        local group
        group, more = divideThousand(digits)
        decimal = string.format("%03d", group) .. decimal
    end
    local result = tonumber(decimal .. "e-3")
    return negative and -result or result
end

local function totalWeight(options, weights)
    local total = 0
    for index, option in ipairs(options) do
        local days = modifiedDays(option.days or 1, option.modifiers)
        local weight = single(single(days) * single(fixed(option.factor or 1)))
        if weights then weights[index] = weight end
        total = single(total + weight)
    end
    return total
end

local function addVotes(total, votes, roll)
    if type(total) == "number" then
        local nextTotal = total + votes
        if math.abs(nextTotal) < singleLimit then return nextTotal, roll <= nextTotal end
        total = splitInteger(total)
    end
    local terms = splitInteger(votes)
    local carry, higher = 0, false
    for index = 1, limbCount do
        local sum = total[index] + terms[index] + carry
        carry = math.floor(sum / limbBase)
        total[index] = sum - carry * limbBase
        if index == limbCount then total[index] = math.fmod(total[index], topBase) end
        if index > 1 and total[index] ~= 0 then higher = true end
    end
    return total, total[limbCount] < signBit and (higher or roll <= total[1])
end

local function choose(frame)
    local options = frame.options
    if #options == 0 then return "" end
    local weights = {}
    local total = totalWeight(options, weights)
    if total > 0 then
        local share = single(total / 100)
        local running, reached = 0, false
        for index, weight in ipairs(weights) do
            running, reached = addVotes(running, math.modf(single(weight / share)), frame.roll)
            if reached then return options[index].entry end
        end
    end
    return options[1].entry
end

local function recipients(frame)
    local byTag, all, human, automated = {}, {}, {}, {}
    for _, country in ipairs(frame.countries) do
        local row = { ids = script.list(), ai = country.ai }
        byTag[country.tag] = row
        all[#all + 1] = row
        local group = country.ai and automated or human
        group[#group + 1] = row
    end
    for _, record in ipairs(frame.records) do
        local tag = string.upper(record.tag)
        local ai = string.lower(record.ai)
        if tag:match("^[A-Z0-9][A-Z0-9][A-Z0-9]$") then
            local row = byTag[tag]
            if row and (ai == "yes" and row.ai or ai == "no" and not row.ai or ai ~= "yes" and ai ~= "no") then
                row.ids[#row.ids + 1] = record.id
            end
        else
            local group = ai == "yes" and automated or ai == "no" and human or all
            for _, row in ipairs(group) do
                row.ids[#row.ids + 1] = record.id
            end
        end
    end
    local result = {}
    for _, country in ipairs(frame.countries) do result[country.tag] = byTag[country.tag].ids end
    return result
end

local function expired(frame)
    local elapsed = frame.age * frame.units_per_tick
    local day = math.floor((frame.units - elapsed) / frame.units_per_day)
    local months = frame.month_lengths
    local length = 0
    for _, days in ipairs(months) do length = length + days end
    day = day % length
    local month = 1
    while day >= months[month] do
        day = day - months[month]
        month = month + 1
    end
    local window = 0
    for offset = 0, 3 do
        window = window + months[(month - 1 + offset) % #months + 1]
    end
    return elapsed > window * frame.units_per_day
end

local function actionIndex(frame)
    local byId, result = {}, {}
    for _, event in ipairs(frame.events) do
        local id, occurrence = event.identity:match("^(%d+)%.occurrence%.(%d+)$")
        id, occurrence = id or event.identity, tonumber(occurrence) or 1
        if not byId[id] or occurrence > byId[id].ordinal then
            byId[id] = {
                ordinal = occurrence,
                event = { identity = event.identity, province = tonumber(event.at) or 0, national = not event.province }
            }
        end
    end
    for _, action in ipairs(frame.actions) do
        local channel = { province = script.list(), country = script.list(), missing = script.list() }
        for _, entry in ipairs(action.entries) do
            local chosen = byId[entry.id]
            if chosen then
                channel.province[#channel.province + 1] = chosen.event
                if chosen.event.national then channel.country[#channel.country + 1] = chosen.event end
            else
                channel.missing[#channel.missing + 1] = entry.id
            end
        end
        result[action.key] = channel
    end
    return result
end

return {
    event_action_index = actionIndex,
    interaction_recipients = recipients,
    event_expired = expired,
    event_default = function(frame) return frame.options[1] end,
    event_chance = chance,
    event_threshold = function(frame) return math.ceil(math.ldexp(chance(frame), 31)) end,
    event_choose = choose,
    event_has_weight = function(frame) return totalWeight(frame.options) > 0 end
}
