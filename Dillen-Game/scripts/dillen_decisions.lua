#!lua binary64
local function integerScore(score, name)
    if type(score) ~= "number" then
        error("ForeignMinister_EvaluateDecision: nonnumeric score for " .. name)
    end
    local rounded = math.floor(score)
    local fraction = score - rounded
    if fraction > 0.5 or (fraction == 0.5 and rounded % 2 ~= 0) then
        rounded = rounded + 1
    end
    if rounded ~= rounded or rounded < -2147483648 or rounded > 2147483647 then
        return -2147483648
    end
    return rounded
end

local function decisionAPI(frame, preparations)
    local countries = {}
    local tags = {}
    local function getTag(name)
        if not tags[name] then
            tags[name] = setmetatable({
                GetCountry = function()
                    return assert(countries[name], "missing decision country: " .. name)
                end
            }, { __tostring = function() return name end })
        end
        return tags[name]
    end

    local function getCountryTag() return getTag(frame.tag) end
    local function getCountry() return countries[frame.tag] end
    local owner = { GetCountry = getCountry }
    local minister = {
        GetCountryTag = getCountryTag,
        GetCountry = getCountry,
        GetOwnerAI = function() return owner end
    }
    local strategy = {
        GetCountry = getCountry,
        GetCountryTag = getCountryTag,
        PrepareWarDecision = function(self, target, weight, decision, limited)
            preparations[#preparations + 1] = {
                  tag = tostring(target), weight = weight,
                decision = decision:GetKey(), limited = limited
            }
        end
    }
    local flags = {
        IsFlagSet = function(self, key) return frame.flags[key] ~= nil end
    }
    local faction = {
        GetTag = function()
            assert(#frame.factions <= 1, "ambiguous decision faction")
            return frame.factions[1] or ""
        end
    }
    local desperation = {
        Get = function()
            if frame.at_war == false then return 0 end
            return frame.desperation
        end
    }
    countries[frame.tag] = {
        GetCountryTag = getCountryTag,
        GetStrategy = function() return strategy end,
        GetFlags = function() return flags end,
        IsAtWar = function() return frame.at_war end,
        IsMajor = function() return frame.major end,
        HasFaction = function() return #frame.factions > 0 end,
        GetFaction = function() return faction end,
        CalcDesperation = function() return desperation end
    }
    local provinces = {}
    for _, observation in ipairs(frame.observations) do
        for _, peer in ipairs(observation.countries) do
            countries[peer.tag] = { Exists = function() return peer.owned > 0 end }
        end
        for _, province in ipairs(observation.provinces) do
            provinces[province.id] = {
                GetController = function()
                    assert(#province.controllers == 1, "missing or ambiguous controller: " .. province.id)
                    return getTag(province.controllers[1])
                end
            }
        end
    end
    local date = {
        GetYear = function() return frame.year end,
        GetMonthOfYear = function() return frame.month - 1 end,
        GetDayOfMonth = function() return frame.day - 1 end
    }
    local state = {
        GetCurrentDate = function() return date end,
        GetPlayer = function() return getTag(frame.player) end,
        GetProvince = function(id)
            return assert(provinces[id], "missing decision province: " .. id)
        end
    }
    return minister, state, { GetTag = getTag }
end

local function evaluateDecisions(frame)
    assert(type(frame.seed) == "number" and math.floor(frame.seed) == frame.seed, "integer decision seed required")
    local result = { scores = {}, preparations = script.list(), posted = script.list() }
    if #frame.decisions == 0 then return result end
    local minister, state, database = decisionAPI(frame, result.preparations)
    local scope = {}
    local function evaluate()
        for _, name in ipairs(frame.decisions) do
            local decision = { GetKey = function() return name end }
            local score = ForeignMinister_EvaluateDecision(minister, decision, scope)
            result.scores[name] = integerScore(score, name)
            if result.scores[name] > 0 then
                result.posted[#result.posted + 1] = name
            end
        end
    end
    local previousState, previousDatabase = CCurrentGameState, CCountryDataBase
    CCurrentGameState, CCountryDataBase = state, database
    local success, message = pcall(evaluate)
    CCurrentGameState, CCountryDataBase = previousState, previousDatabase
    if not success then error(message, 0) end
    return result
end

local function dispatchDecisions(frame)
    local turns, byTag = script.list(), {}
    for _, post in ipairs(frame.posts) do
        local turn = byTag[post.tag]
        if not turn then
            assert(frame.positions[post.tag] ~= nil, "missing decision country position: " .. post.tag)
            turn = { tag = post.tag, decisions = script.list(), walk = false }
            byTag[post.tag] = turn
            turns[#turns + 1] = turn
        end
        if post.walk then
            turn.walk = true
        else
            for _, name in ipairs(post.decisions) do
                turn.decisions[#turn.decisions + 1] = name
            end
        end
    end
    table.sort(turns, function(left, right) return frame.positions[left.tag] < frame.positions[right.tag] end)
    return turns
end

local function storePreparation(frame)
    local proposal = frame.proposal
    assert(type(proposal.tag) == "string" and type(proposal.weight) == "number")
    for _, row in ipairs(frame.current) do
        if row.tag == proposal.tag then
            row.weight = proposal.weight
            return frame.current
        end
    end
    assert(type(proposal.decision) == "string" and type(proposal.limited) == "boolean")
    frame.current[#frame.current + 1] = {
        tag = proposal.tag, weight = proposal.weight, decision = proposal.decision,
        limited = proposal.limited, since = frame.since
    }
    return frame.current
end

return {
    ai_evaluate_decisions = evaluateDecisions,
    ai_dispatch_decisions = dispatchDecisions,
    ai_store_preparation = storePreparation
}
