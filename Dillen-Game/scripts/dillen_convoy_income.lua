#!lua binary64
local goods = { "money", "crude_oil", "metal", "energy", "rare_materials" }

local function emptyTotals()
    return { money = 0, crude_oil = 0, metal = 0, energy = 0, rare_materials = 0 }
end

local function valid(amount)
    return type(amount) == "number" and amount >= 0 and amount <= 9007199254740991 and amount == math.floor(amount)
end

local function add(totals, key, amount)
    if not valid(amount) or not valid(totals[key] + amount) then return false end
    totals[key] = totals[key] + amount
    return true
end

local function receivedByConvoy(frame)
    local totals = emptyTotals()
    for _, transfer in ipairs(frame.transfers) do
        if transfer.last_day ~= frame.day or frame.transfer_day ~= frame.day then return nil end
        if transfer.status == "settled" then
            local daily = transfer.daily
            if type(daily) ~= "table" then return nil end
            local posting = daily.posting
            if type(posting) ~= "table" or type(posting.inbound) ~= "boolean" then return nil end
            if posting.inbound then
                if transfer.receiver ~= frame.tag or type(posting.milli) ~= "table" then return nil end
                for _, key in ipairs(goods) do
                    local raw = posting.milli[key]
                    if raw == nil and daily[key] == 0 then raw = 0 end
                    if not add(totals, key, raw) then return nil end
                end
            end
        elseif transfer.status ~= "same_pool_noop" then
            return nil
        end
    end
    return totals
end

local function tradeCredit(totals, row, incoming)
    if type(row) ~= "table" then return false end
    for _, key in ipairs(goods) do
        local amount = row[key == "money" and "money_milli" or key]
        if not valid(amount) or (incoming and not add(totals, key, amount)) then return false end
    end
    return true
end

local function receivedByTrade(frame)
    local totals = emptyTotals()
    for _, route in ipairs(frame.trades) do
        local receipt = route.delivered
        if route.active or route.attempt == frame.day or receipt.day == frame.day then
            if #route.senders ~= 1 or #route.recipients ~= 1 then return nil end
            local sender, recipient = route.senders[1], route.recipients[1]
            if sender.tag == recipient or (sender.tag ~= frame.tag and recipient ~= frame.tag)
                or not valid(sender.position) or not valid(frame.position) then return nil end
            if sender.position <= frame.position then
                if receipt.day == frame.day then
                    if route.attempt ~= frame.day
                        or not tradeCredit(totals, receipt.trade_to, sender.tag == frame.tag)
                        or not tradeCredit(totals, receipt.trade_from, recipient == frame.tag) then return nil end
                elseif route.active and (route.attempt ~= frame.day
                    or (route.result ~= "inactive_convoy" and route.result ~= "insufficient_stock")
                    or next(receipt) ~= nil) then
                    return nil
                end
            end
        end
    end
    return totals
end

local function convoyIncome(frame)
    local result = { day = frame.day }
    if frame.account.day == frame.day then result.home_produced = frame.account.home_produced end
    result.convoyed_in = receivedByConvoy(frame)
    result.traded_for = receivedByTrade(frame)
    return result
end

return { convoy_resource_income = convoyIncome }
