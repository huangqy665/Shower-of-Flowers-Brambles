local function automatedTrades(frame)
    local offers = frame.offers
    for index, offer in ipairs(offers) do
        offer.position = index
    end
    table.sort(offers, function(left, right)
        if left.created ~= right.created then return left.created < right.created end
        return left.position < right.position
    end)

    local state = 1
    local function draw()
        state = (script.mul32(state, 214013) + 2531011) % 4294967296
        return math.floor(state / 65536) % 32768
    end

    local replies = {}
    local accepted = false
    for _, offer in ipairs(offers) do
        local roll = draw() * draw() % 100
        if #offer.scores == 1 then
            local reply = "reject"
            if roll < offer.scores[1] then
                reply = accepted and "keep" or "accept"
                accepted = true
            end
            replies[offer.key] = { roll = roll, reply = reply }
        end
    end
    return replies
end

return { diplomacy_automated_trades = automatedTrades }
