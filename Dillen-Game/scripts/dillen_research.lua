#!lua binary64
local function whole(value, minimum, maximum)
    return type(value) == "number" and math.floor(value) == value and value >= minimum and value <= maximum
end

local function diagnose(scope, reason)
    local report = rawget(_G, "dillen_diagnostic")
    if report then report("research." .. scope, tostring(reason)) end
end

local function techHalves(frame)
    if type(frame.tag) ~= "string" or type(frame.player) ~= "string" then
        diagnose("control", "missing_country")
        return false, false
    end
    if frame.tag ~= frame.player then return true, true end
    local mode = frame.technology
    return mode == 1 or mode == 3, mode == 1 or mode == 2
end

local function single(value)
    if value == 0 then return 0 end
    local mantissa, exponent = math.frexp(value)
    local rounded, fraction = math.modf(mantissa * 16777216)
    if fraction > 0.5 or (fraction == 0.5 and rounded % 2 ~= 0) then
        rounded = rounded + 1
    end
    return math.ldexp(rounded, exponent - 24)
end

local function fixed(value)
    return { Get = function() return single(value) end }
end

local function runMinister(frame, country, api, receive, sliders)
    local tag = setmetatable({ GetCountry = function() return country end },
        { __tostring = function() return frame.tag end })
    local owner = { Post = receive, GetCountry = function() return country end }
    local minister = {
        GetCountryTag = function() return tag end,
        GetOwnerAI = function() return owner end,
        GetCountry = function() return country end,
        CanResearch = function(self, technology) return technology.allowed end
    }
    country.GetCountryTag = minister.GetCountryTag
    country.IsMajor = function() return frame.major end
    api.CCurrentGameState.GetPlayer = function()
        if frame.player == frame.tag then return tag end
        return frame.player
    end
    local previous = {}
    local previousInfra = lbInfra
    for name, binding in pairs(api) do
        previous[name] = _G[name]
        _G[name] = binding
    end
    local success, reason = pcall(TechMinister_Tick, minister, sliders, not sliders)
    for name in pairs(api) do
        _G[name] = previous[name]
    end
    lbInfra = previousInfra
    if not success then diagnose(sliders and "sliders" or "plan", reason) end
    return success
end

local slotNames = { "officers", "diplomacy", "espionage", "research" }
local allocationReady = { applied_initial_shares = true, applied_native_reset = true, applied_command = true }

local function currentSlots(total, share)
    local scaled = math.floor(share * 1000 / 32768)
    local milli = math.floor(total / 1000) * scaled + math.floor(total % 1000 * scaled / 1000)
    local count = math.floor(milli / 1000)
    if milli % 1000 > 500 or (milli % 1000 == 500 and count % 2 == 1) then
        count = count + 1
    end
    return count
end

local function submitBudget(frame, fractions, result)
    if not allocationReady[frame.status] or not whole(frame.revision, 0, 9007199254740990)
        or type(frame.slots) ~= "table" then
        diagnose("sliders", "missing_allocation country=" .. frame.tag .. " status=" .. tostring(frame.status))
        return
    end
    local weights, total = {}, 0
    local efficiencies = script.list()
    for index, name in ipairs(slotNames) do
        local slot = frame.slots[name]
        if type(slot) ~= "table" or not whole(slot.share_q15, 0, 32768)
            or not whole(slot.efficiency_q15, 0, 2147483647) then
            diagnose("sliders", "missing_input country=" .. frame.tag .. " field=slots." .. name)
            return
        end
        efficiencies[index] = slot.efficiency_q15
        local weight = fractions[index]
        if type(weight) ~= "number" then
            diagnose("sliders", "invalid_share country=" .. frame.tag .. " field=" .. name)
            return
        end
        weights[index] = weight > 0 and single(weight) or 0
        total = total + weights[index]
    end
    total = single(total)
    local shares, changed = script.list(), false
    for index, name in ipairs(slotNames) do
        local share = total > 0 and math.floor(single(weights[index] / total) * 32768 + 0.5) or 0
        shares[index] = share
        if share ~= frame.slots[name].share_q15 then changed = true end
    end
    if changed then
        result.changes[1] = {
            source = "ai_tech_minister", revision = frame.revision + 1,
            shares_q15 = shares, efficiencies_q15 = efficiencies
        }
    end
end

local function leadership(frame, result)
    local sliders, projects = techHalves(frame)
    if not sliders and not projects then return end
    if frame.leadership_status ~= "complete" or not whole(frame.total, 1, 140737488355327)
        or not whole(frame.today, 0, 9007199254740991) or not whole(frame.day, 0, frame.today) then
        diagnose("budget", "missing_total_leadership country=" .. frame.tag
            .. " day=" .. tostring(frame.day) .. " today=" .. tostring(frame.today)
            .. " status=" .. tostring(frame.leadership_status))
        return
    end
    local current = frame.day == frame.today
    if not current then
        diagnose("budget", "stale_leadership country=" .. frame.tag
            .. " day=" .. tostring(frame.day) .. " today=" .. tostring(frame.today))
    end
    if not sliders then
        local researchSlot = type(frame.slots) == "table" and frame.slots.research
        local share = type(researchSlot) == "table" and researchSlot.share_q15
        if allocationReady[frame.status] and whole(share, 0, 32768) then
            result.slots = currentSlots(frame.total, share)
        else
            diagnose("plan", "missing_input country=" .. frame.tag .. " field=slots.research.share_q15")
        end
        return
    end
    if not current and not projects then return end
    local missing
    local ratio = frame.officers and frame.officers[1]
    if type(ratio) ~= "number" or ratio < 0 then
        missing = "officers.ratio status=" .. tostring(frame.officer_status)
    elseif type(frame.influence) ~= "number" or frame.influence < 0 then
        missing = "influence"
    elseif type(frame.major) ~= "boolean" then
        missing = "major"
    elseif not whole(frame.factions, 0, 1) then
        missing = "factions"
    elseif not whole(frame.active, 0, 9007199254740991) then
        missing = "active"
    end
    if missing then
        diagnose("sliders", "missing_input country=" .. frame.tag .. " field=" .. missing)
        return
    end
    local country = {
        CalculateNumberOfActiveInfluences = function() return frame.active end,
        GetDiplomaticInfluence = function() return fixed(frame.influence) end,
        GetTotalLeadership = function() return fixed(frame.total / 1000) end,
        GetOfficerRatio = function() return fixed(ratio) end,
        HasFaction = function() return frame.factions == 1 end
    }
    local api = {
        CCurrentGameState = {},
        CChangeLeadershipCommand = function(tag, officers, diplomacy, espionage, research)
            assert(tag == country:GetCountryTag())
            return { officers, diplomacy, espionage, research }
        end
    }
    local proposed, projectedSlots
    if projects then
        local balance = BalanceLeadershipSliders
        api.BalanceLeadershipSliders = function(data, apply)
            local allocation = balance(data, apply)
            projectedSlots = math.ceil(allocation.Slots_Research)
            return allocation
        end
    end
    local function receive(self, command)
        proposed = command
    end
    if not runMinister(frame, country, api, receive, true) then return end
    if projects and whole(projectedSlots, 0, 9007199254740991) then
        result.slots = projectedSlots
    end
    if proposed and current then submitBudget(frame, proposed, result) end
end

local function budget(frame)
    local result = { changes = script.list() }
    local success, reason = pcall(leadership, frame, result)
    if not success then diagnose("budget", reason) end
    return result
end

local function techYear(technology, level)
    if level <= 1 then return technology.start end
    return technology.first + (level - 2) * technology.step
end

local function iterator(items)
    local index = 0
    return function()
        index = index + 1
        return items[index]
    end
end

local function technologyObject(row)
    local folder = { GetKey = function() return row.folder end }
    return {
        GetKey = function() return row.key end,
        GetFolder = function() return folder end,
        IsValid = function() return true end,
        data = row
    }
end

local function candidates(frame)
    local latest = tonumber(string.match(defines.end_date, "^(%d+)%."))
    local categories = {}
    for _, members in ipairs(frame.groups) do
        for _, name in ipairs(members) do
            categories[name] = (categories[name] or 0) + 1
        end
    end
    local shared = {}
    for _, provider in ipairs(frame.providers) do
        if #provider.amounts == 1 then
            shared[provider.key] = math.max(frame.knowledge[provider.key] or 0, provider.amounts[1])
        else
            categories[provider.key] = nil
        end
    end
    local function known(name)
        local amount = shared[name] or frame.knowledge[name]
        return categories[name] and amount ~= nil and amount >= 0
    end
    local function eligible(row)
        if row.admitted ~= 1 or not known(row.completion) then return false end
        for _, group in ipairs(row.bonuses) do
            for key in pairs(group) do
                if not known(key) then return false end
            end
        end
        return true
    end
    local database, available, queued, inQueue = {}, {}, {}, {}
    for _, key in ipairs(frame.queue) do inQueue[key] = true end
    for _, row in ipairs(frame.catalog) do
        assert(not database[row.key], "duplicate_technology")
        local technology = technologyObject(row)
        database[row.key] = technology
        latest = math.max(latest, techYear(row, math.max(1, row.limit)))
        if not inQueue[row.key] and eligible(row) then
            technology.allowed = true
            available[#available + 1] = technology
        end
    end
    for _, key in ipairs(frame.queue) do
        assert(type(key) == "string" and key ~= "", "missing_project_key")
        if database[key] then
            queued[#queued + 1] = database[key]
        else
            diagnose("queue", "unknown_technology:" .. key)
        end
    end
    return database, available, queued, latest
end

local function research(frame)
    local orders = script.list()
    local _, projects = techHalves(frame)
    if not projects then return orders end
    if not whole(frame.slots, 0, 9007199254740991) or type(frame.queue) ~= "table"
        or type(frame.major) ~= "boolean" then
        diagnose("plan", "missing_input")
        return orders
    end
    if #frame.queue >= frame.slots then return orders end
    local database, available, queued, latest = candidates(frame)
    if #available == 0 then return orders end
    local status = {
        GetLevel = function(self, technology) return frame.levels[technology:GetKey()] or 0 end,
        GetYear = function(self, technology, level) return techYear(technology.data, level) end,
        IsBuildingAvailable = function(self, building) return frame.buildings[building] == true end,
        IsUnitAvailable = function(self, unit) return frame.units[unit] == true end
    }
    local atWar = {}
    for _, side in ipairs(frame.opponents) do
        for _, name in ipairs(side) do
            atWar[name] = true
        end
    end
    local country = {
        GetTechnologyStatus = function() return status end,
        GetAllowedResearchSlots = function() return frame.slots end,
        GetNumberOfCurrentResearch = function() return #frame.queue end,
        GetCurrentResearch = function() return iterator(queued) end,
        GetNumOfPorts = function() return frame.ports end,
        GetNumOfAirfields = function() return frame.airfields end,
        GetTotalIC = function() return frame.ic end,
        IsAtWar = function() return next(atWar) ~= nil end,
        GetRelation = function(self, name)
            return { HasWar = function() return atWar[tostring(name)] == true end }
        end
    }
    local api = {
        CCurrentGameState = {
            GetCurrentDate = function() return { GetYear = function() return frame.year end } end,
            GetProvince = function(id)
                assert(id == 1409)
                return { GetController = function()
                    if frame.moscow == 1 then return country:GetCountryTag() end
                end }
            end
        },
        CCountryDataBase = { GetTag = function(name)
            if name == frame.tag then return country:GetCountryTag() end
            return name
        end },
        CBuildingDataBase = { GetBuilding = function(name) return name end },
        CSubUnitDataBase = { GetSubUnit = function(name) return name end },
        CTechnologyDataBase = {
            GetTechnology = function(name) return database[name] end,
            GetTechnologies = function() return iterator(available) end,
            GetLatestTechYear = function() return latest end
        },
        CStartResearchCommand = function(tag, technology)
            assert(tag == country:GetCountryTag() and technology.allowed)
            return technology:GetKey()
        end
    }
    local posted = {}
    local function receive(self, key)
        if not posted[key] then
            orders[#orders + 1] = { key = key }
            posted[key] = true
        end
    end
    math.randomseed(frame.seed)
    if not runMinister(frame, country, api, receive, false) then return script.list() end
    return orders
end

local function plan(frame)
    local success, orders = pcall(research, frame)
    if success then return orders end
    diagnose("plan", orders)
    return script.list()
end

return { ai_research_budget = budget, ai_research_plan = plan }
