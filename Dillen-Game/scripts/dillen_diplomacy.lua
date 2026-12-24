#!lua binary64
local function missing(field, owner, peer)
    return { kind = "missing_input", field = field, owner = owner, peer = peer }
end

local function diagnose(scope, reason, subject, target)
    local report = rawget(_G, "dillen_diagnostic")
    if not report then return end
    local absent = type(reason) == "table" and reason.kind == "missing_input"
    local actor = subject or (absent and reason.owner) or "?"
    local other = target or (absent and (reason.peer or reason.owner)) or actor
    local message = (absent and reason.kind or "lua_error") .. " subject=" .. tostring(actor) .. " target=" .. tostring(other)
    if absent then
        message = message .. " field=" .. tostring(reason.field)
        if reason.owner and reason.owner ~= actor then message = message .. " owner=" .. tostring(reason.owner) end
        if reason.peer and reason.peer ~= other then message = message .. " peer=" .. tostring(reason.peer) end
    else
        message = message .. " error=" .. tostring(reason)
    end
    report(scope, message)
end

local function required(value, field, owner, peer)
    if value == nil then error(missing(field, owner, peer), 0) end
    return value
end

local function contains(values, name)
    for _, value in ipairs(values) do
        if value == name then return true end
    end
    return false
end

local function fighting(row, name)
    return contains(row.attackers, name) or contains(row.defenders, name)
end

local function atWar(row)
    return #row.attackers + #row.defenders > 0
end

local function rounded(value)
    local whole = math.floor(value)
    local fraction = value - whole
    if fraction > 0.5 or (fraction == 0.5 and whole % 2 ~= 0) then
        whole = whole + 1
    end
    return whole
end

local function single(value)
    if value == 0 or (value % 1 == 0 and value >= -16777216 and value <= 16777216) then return value end
    local mantissa, exponent = math.frexp(value)
    return math.ldexp(rounded(mantissa * 16777216), exponent - 24)
end

local function fixed(value)
    return {
        Get = function() return single(value) end,
        GetTruncated = function()
            if value < 0 then return math.ceil(value) end
            return math.floor(value)
        end
    }
end

local function iterator(values)
    local index = 0
    return function()
        index = index + 1
        return values[index]
    end
end

local tagMeta = { __tostring = function(tag) return tag.name end }

local function tagFor(name, country)
    return setmetatable({
        name = name,
        GetCountry = function() return country end
    }, tagMeta)
end

local function strategy(frame)
    return {
        GetFriendliness = function() return frame.friendliness end,
        GetAntagonism = function() return frame.antagonism end
    }
end

local function relation(frame)
    return {
        GetValue = function() return fixed(frame.relation) end,
        GetThreat = function() return fixed(frame.threat_milli / 1000) end,
        HasWar = function() return frame.at_war == 1 end,
        AllowDebts = function() return frame.debt == 1 end,
        IsGuaranteed = function() return frame.guaranteed == 1 end,
        HasFriendlyAgreement = function() return frame.friendly_agreement == 1 end,
        IsFightingWarTogether = function() return frame.fighting_together == 1 end
    }
end

local function ideology(key)
    local group = { GetKey = function() return key end }
    return { GetGroup = function() return group end }
end

local function rulingGroup(key)
    return { GetGroup = function() return key end }
end

local function capital(continents)
    return { GetContinent = function() return required(continents[1], "capital.continent") end }
end

local function treatyCountry(frame)
    return {
        GetStrategy = function() return strategy(frame) end,
        IsNonExileNeighbour = function() return frame.neighbour == 1 end,
        GetDiplomaticDistance = function() return fixed(frame.distance) end,
        GetRelation = function() return relation(frame) end
    }
end

local function nonAggression(frame)
    local actor = tagFor(frame.sender)
    local recipient = tagFor(frame.recipient, treatyCountry(frame))
    local ai = {
        GetRelation = function() return relation(frame) end,
        GetNumberOfOwnedProvinces = function(self, tag)
            if tag == actor then return frame.sender_owned end
            return frame.recipient_owned
        end
    }
    return DiploScore_NonAgression(ai, actor, recipient, recipient)
end

local function withApi(key, api, callback)
    local saved = _G[key]
    _G[key] = api
    local ok, result = pcall(callback)
    _G[key] = saved
    if not ok then error(result) end
    return result
end

local function peace(frame)
    local actor = tagFor(frame.sender, {
        GetNumberOfControlledProvinces = function() return frame.sender_controlled end,
        GetSurrenderLevel = function() return fixed(frame.sender_surrender / 100) end
    })
    local recipient = tagFor(frame.recipient, {
        GetNumberOfControlledProvinces = function() return frame.recipient_controlled end,
        GetSurrenderLevel = function() return fixed(frame.recipient_surrender / 100) end,
        GetStrategy = function() return strategy(frame) end
    })
    local function intel()
        return {
            GetFactor = function() return single(frame.intel_milli / 1000) end,
            CalculateTheirPercievedMilitaryStrengh = function() return single(frame.perceived_milli / 1000) end,
            CalculateOurMilitaryStrength = function() return single(frame.own_milli / 1000) end
        }
    end
    local saved = _G.score
    local function evaluate()
        return DiploScore_PeaceAction({}, actor, recipient, recipient)
    end
    local ok, result = pcall(withApi, "CAIIntel", intel, evaluate)
    _G.score = saved
    if not ok then error(result) end
    return result
end

local function access(frame)
    local neighbours = {}
    local wars = {}
    for _, row in ipairs(frame.neighbours or {}) do
        local major = row.major
        local tag = tagFor(row.tag, { IsMajor = function() return major end })
        neighbours[#neighbours + 1] = tag
        wars[tag] = row.at_war == 1
    end
    local applicant = tagFor(frame.applicant, {
        IsPuppet = function() return frame.applicant_puppet == 1 end,
        GetRulingIdeology = function() return rulingGroup(frame.applicant_group) end,
        GetMaxIC = function() return frame.applicant_ic end
    })
    local grantor = tagFor(frame.grantor, {
        IsPuppet = function() return frame.grantor_puppet == 1 end,
        HasFaction = function() return frame.grantor_affiliated == 1 end,
        GetRulingIdeology = function() return rulingGroup(frame.grantor_group) end,
        GetMaxIC = function() return frame.grantor_ic end,
        GetEffectiveNeutrality = function() return fixed(frame.effective_milli / 1000) end,
        GetNeighbours = function() return iterator(neighbours) end
    })
    local ai = {
        GetRelation = function(self, source, target)
            if source == grantor then return relation(frame) end
            return { HasWar = function() return wars[target] end }
        end
    }
    if frame.kind == "offer_access" then
        return DiploScore_OfferMilitaryAccess(ai, grantor, applicant, applicant)
    end
    return DiploScore_DemandMilitaryAccess(ai, applicant, grantor, grantor)
end

local function opponents(frame, makeCountry)
    local tags, seen = {}, {}
    local function add(rows)
        for _, row in ipairs(rows) do
            if not seen[row.tag] then
                local tag = tagFor(row.tag, makeCountry(row))
                tag.position = row.position
                tags[#tags + 1] = tag
                seen[row.tag] = tag
            end
        end
    end
    add(frame.defenders)
    add(frame.attackers)
    table.sort(tags, function(left, right) return left.position < right.position end)
    return tags, seen
end

local function alliance(frame)
    local country = treatyCountry(frame)
    local sender = {}
    local actor = tagFor(frame.sender, sender)
    local recipient = tagFor(frame.recipient, country)
    sender.HasFaction = function() return frame.sender_affiliated == 1 end
    country.HasFaction = function() return frame.recipient_affiliated == 1 end
    country.GetOverlord = function()
        if frame.overlords[1] == frame.sender then return actor end
        if frame.overlords[1] then return tagFor(frame.overlords[1]) end
    end
    if frame.defenders then
        local enemies, byName = opponents(frame, function(row) return row end)
        sender.IsAtWar = function() return #enemies > 0 end
        sender.GetCurrentAtWarWith = function() return iterator(enemies) end
        sender.GetRelation = function(self, other)
            return { HasWar = function() return byName[tostring(other)] ~= nil end }
        end
        sender.GetFaction = function() return frame.sender_factions[1] end
        sender.GetRulingIdeology = function() return rulingGroup(frame.sender_group) end
        sender.GetActingCapitalLocation = function() return capital(frame.sender_continents) end
        country.GetRulingIdeology = function() return rulingGroup(frame.recipient_group) end
        country.GetActingCapitalLocation = function() return capital(frame.recipient_continents) end
        country.GetEffectiveNeutrality = function() return fixed(frame.effective_milli / 1000) end
        country.IsAtWar = function() return frame.recipient_at_war == 1 end
        country.IsEnemy = function(self, other)
            return other.name ~= frame.recipient and
                (other.name == "REB" or frame.recipient == "REB" or other:GetCountry().at_war == 1)
        end
        country.IsFriend = function(self, other) return other:GetCountry().friendly == 1 end
    end
    return withApi("CCountryDataBase", { GetTag = function(name) return tagFor(name) end }, function()
        return DiploScore_Alliance({}, actor, recipient, recipient)
    end)
end

local geography = require("dillen_map_distance")

local function capitalDistance(home, away)
    if not home or not away or home.wrap ~= geography.width or away.wrap ~= geography.width then return end
    local squared = geography.squared(home.province, away.province)
    if squared then return math.floor(math.sqrt(squared)) end
end

local function alignmentDistance(left, right)
    local origin = left.row and left.row.tag or left.tag
    local destination = right.row and right.row.tag or right.tag
    local deltaX = required(left.x, "alignment.x", origin) - required(right.x, "alignment.x", destination)
    local deltaY = required(left.y, "alignment.y", origin) - required(right.y, "alignment.y", destination)
    local squares = math.floor(deltaX * deltaX / 1000) + math.floor(deltaY * deltaY / 1000)
    local root = single(math.sqrt(single(single(squares) / 1000)))
    return fixed(math.floor(single(single(root + single(0.0005)) * 1000)) / 1000)
end

local function factionApi(frame)
    local factions, byName = {}, {}
    local placeholder
    local function nullTag()
        if not placeholder then
            local empty = function() return false end
            placeholder = tagFor("---", {
                tag = "---", x = 0, y = 0,
                Exists = empty, IsAtWar = empty, HasFaction = empty,
                GetFlags = function() return { IsFlagSet = empty } end,
                GetRelation = function() return { HasWar = empty } end
            })
            placeholder.IsValid = empty
            placeholder.IsReal = function() return true end
        end
        return placeholder
    end
    local function faction(name)
        local key = name or ""
        if not byName[key] then
            byName[key] = {
                IsValid = function() return key ~= "" end,
                GetTag = function() return key end,
                GetFactionLeader = function(self) return required(self.leader, "faction.leader", nil, key) end
            }
            if key == "" then byName[key].leader = nullTag() end
        end
        return byName[key]
    end
    for _, row in ipairs(frame.camps or {}) do
        local camp = faction(row.faction)
        if #row.heads == 1 then
            local head = row.heads[1]
            local coords = head.positions[1]
            camp.leader = tagFor(head.tag, { tag = head.tag, x = coords and coords.x, y = coords and coords.y })
        elseif #row.heads == 0 and row.members == 0 then
            camp.leader = nullTag()
        end
        factions[#factions + 1] = camp
    end
    local state = {
        IsPlayer = function(tag) return tag.name == frame.sender and frame.player == 1 end,
        GetFactions = function()
            required(frame.camps, "camps")
            return iterator(factions)
        end,
        GetFaction = faction
    }
    local ai = {
        GetCountryAlignmentDistance = function(self, left, right) return alignmentDistance(left, required(right, "alignment.country")) end,
        GetRelation = function() return relation(frame) end
    }
    return ai, state, faction
end

local function position(positions)
    if positions and positions[1] then return positions[1].x, positions[1].y end
end

local scoreLease = DiploScore_RequestLendLease
local scoreInvitation = DiploScore_InviteToFaction

local function requestLease(frame)
    local recipientX, recipientY = position(frame.recipient_positions)
    local ai, state, faction = factionApi(frame)
    local sender = {
        GetMaxIC = function() return frame.sender_ic end,
        HasFaction = function() return #frame.sender_factions > 0 end,
        GetFaction = function() return faction(frame.sender_factions[1]) end,
        GetCurrentAtWarWith = function()
            local enemies = opponents(frame, function(row)
                return {
                    HasFaction = function() return row.affiliated == 1 end,
                    IsEnemy = function(self, leader)
                        if row.tag == leader.name then return false end
                        if row.tag == "REB" or leader.name == "REB" then return true end
                        return fighting(row, leader.name)
                    end
                }
            end)
            return iterator(enemies)
        end
    }
    local receiver = {
        x = recipientX, y = recipientY,
        IsEnemy = function() return frame.enemy == 1 end,
        GetMaxIC = function() return frame.recipient_ic end,
        GetFaction = function() return faction(frame.recipient_factions[1]) end
    }
    local actor = tagFor(frame.sender, sender)
    local recipient = tagFor(frame.recipient, receiver)
    return withApi("CCurrentGameState", state, function()
        return scoreLease(ai, actor, recipient, recipient)
    end)
end

local function offerLease(frame)
    local actor = tagFor(frame.sender)
    local recipient = tagFor(frame.recipient)
    return DiploScore_OfferLendLease({}, actor, recipient, recipient)
end

local function licence(frame)
    local senderX, senderY = position(frame.sender_positions)
    local recipientX, recipientY = position(frame.recipient_positions)
    local ai, state, faction = factionApi(frame)
    local buyer = {
        x = senderX, y = senderY,
        GetFaction = function() return faction(frame.sender_factions[1]) end,
        HasFaction = function() return #frame.sender_factions > 0 end,
        GetRulingIdeology = function() return ideology(frame.sender_group) end,
        GetActingCapitalLocation = function() return capital(frame.sender_continents) end,
        IsAtWar = function() return frame.sender_at_war == 1 end,
        IsNonExileNeighbour = function() return frame.neighbour == 1 end,
        GetPool = function() return { Get = function() return fixed(frame.money) end } end
    }
    local seller = {
        x = recipientX, y = recipientY,
        GetFaction = function() return faction(frame.recipient_factions[1]) end,
        HasFaction = function() return #frame.recipient_factions > 0 end,
        GetRulingIdeology = function() return ideology(frame.recipient_group) end,
        GetActingCapitalLocation = function() return capital(frame.recipient_continents) end,
        GetStrategy = function() return strategy(frame) end
    }
    local design = {
        GetBuildCostIC = function() return fixed(frame.build_cost_ic) end,
        GetBuildTime = function() return fixed(frame.build_time) end
    }
    local command = {
        GetSubunit = function() return design end,
        GetParalell = function() return frame.parallel end,
        GetSerial = function() return frame.serial end,
        GetMoney = function() return fixed(frame.money_milli / 1000) end
    }
    local actor = tagFor(frame.sender, buyer)
    local recipient = tagFor(frame.recipient, seller)
    return withApi("CCurrentGameState", state, function()
        return DiploScore_LicenceTechnology(ai, actor, recipient, recipient, command)
    end)
end

local function callAlly(frame)
    local ai, state, faction = factionApi(frame)
    local actor = tagFor(frame.sender, {
        HasFaction = function() return #frame.sender_factions > 0 end,
        GetFaction = function() return faction(frame.sender_factions[1]) end
    })
    local recipient = tagFor(frame.recipient, {
        HasFaction = function() return #frame.recipient_factions > 0 end,
        GetFaction = function() return faction(frame.recipient_factions[1]) end,
        GetOverlord = function()
            if frame.overlords[1] == frame.sender then return actor end
            if frame.overlords[1] then return tagFor(frame.overlords[1]) end
        end
    })
    return withApi("CCurrentGameState", state, function()
        return DiploScore_CallAlly(ai, actor, recipient, recipient)
    end)
end

local function surrenderLevel(row)
    if row.exiled then return fixed(0) end
    local daily = row.surrender and row.surrender[1]
    if daily ~= nil then return fixed(daily / 100) end
    local report = required(row.victory and row.victory[1], "surrender_or_victory", row.tag)
    if required(report.controlled, "victory.controlled", row.tag) == 0 then return fixed(1) end
    local unity = math.floor(rounded(required(report.unity and report.unity[1], "national_unity", row.tag) * 1000) / 100)
    if unity == 0 then return fixed(1) end
    local total, held = required(report.total, "victory.total", row.tag), required(report.held, "victory.held", row.tag)
    local occupied = total > 0 and 1000 - math.floor(held * 1000 / total) or 0
    return fixed(math.max(0, math.min(1000, math.floor(occupied * 1000 / unity))) / 1000)
end

local function invitation(frame)
    local ai, state, faction = factionApi(frame)
    local profiles = {}
    for _, row in ipairs(frame.profiles) do
        local data = row
        profiles[data.tag] = tagFor(data.tag, {
            Exists = function() return data.owned > 0 end,
            IsPuppet = function() return #data.overlords > 0 end,
            IsGovernmentInExile = function() return data.exiled end,
            HasFaction = function() return #data.factions > 0 end,
            GetFaction = function() return faction(data.factions[1]) end,
            GetSurrenderLevel = function() return surrenderLevel(data) end,
            GetRelation = function(self, other)
                return {
                    HasWar = function() return fighting(data, other.name) end,
                    HasAlliance = function() return contains(data.alliances, other.name) end
                }
            end
        })
    end
    state.GetCurrentDate = function()
        local date = required(frame.dates[1], "invitation.date")
        return {
            GetYear = function() return date.year end,
            GetMonthOfYear = function() return date.month - 1 end
        }
    end
    state.GetProvince = function(number)
        if number ~= 5405 then error(missing("province", nil, number), 0) end
        return {
            GetController = function()
                for _, row in ipairs(frame.profiles) do
                    if row.controls_5405 == 1 then return profiles[row.tag] end
                end
                error(missing("province.controller", nil, number), 0)
            end
        }
    end
    local database = { GetTag = function(name) return required(profiles[name], "invitation.profile", name) end }
    local actor = tagFor(frame.sender, {
        GetFaction = function() return faction(frame.faction) end,
        GetRulingIdeology = function() return rulingGroup(frame.sender_group) end,
        IsAtWar = function() return atWar(frame.leader) end,
        GetRelation = function(self, other)
            return { HasWar = function() return fighting(frame.leader, other.name) end }
        end
    })
    local recipient = tagFor(frame.recipient, {
        GetRulingIdeology = function() return rulingGroup(frame.recipient_group) end,
        GetEffectiveNeutrality = function() return fixed(frame.effective_milli / 1000) end,
        GetNeutrality = function() return fixed(frame.neutrality) end,
        GetTotalIC = function() return frame.ic end,
        IsLandSafeToJoin = function() return not atWar(frame.leader) end,
        IsAtWar = function() return atWar(frame.joiner) end,
        GetRelation = function(self, other)
            return { HasWar = function() return fighting(frame.joiner, other.name) end }
        end,
        GetDiplomacy = function()
            local statuses = {}
            local function add(enemies)
                for _, name in ipairs(enemies) do
                    local target = tagFor(name)
                    target.IsValid = function() return true end
                    statuses[#statuses + 1] = {
                        GetTarget = function() return target end,
                        HasWar = function() return true end
                    }
                end
            end
            add(frame.joiner.attackers)
            add(frame.joiner.defenders)
            return iterator(statuses)
        end
    })
    local observer = frame.observer == frame.sender and actor or recipient
    return withApi("CCurrentGameState", state, function()
        return withApi("CCountryDataBase", database, function()
            return scoreInvitation(ai, actor, recipient, observer)
        end)
    end)
end

local function expedition(frame)
    local expense = frame.used + frame.exports
    local actor = tagFor(frame.sender)
    local recipient = tagFor(frame.recipient, {
        IsAtWar = function() return frame.recipient_at_war == 1 end,
        GetPool = function() return { Get = function() return fixed(frame.supplies) end } end,
        GetDailyExpense = function() return fixed(expense) end,
        GetDailyBalance = function() return fixed(frame.produced + frame.imports - expense) end
    })
    return DiploScore_SendExpeditionaryForce({}, actor, recipient, recipient)
end

local goodsKeys = {
    crude_oil = "vCrudeOil", fuel = "vFuel", supplies = "vSupplies",
    metal = "vMetal", rare_materials = "vRareMaterials", energy = "vEnergy", money = "vMoney"
}

local scorers = {
    expedition = expedition,
    call_ally = callAlly,
    join_faction = invitation,
    invite_faction = invitation,
    alliance = alliance,
    non_aggression = nonAggression,
    request_access = access,
    offer_access = access,
    offer_lend_lease = offerLease,
    request_lend_lease = requestLease,
    peace = peace,
    licence = licence
}

local function effective(frame)
    local greatest = 0
    for _, threat in ipairs(frame.threats) do
        if threat < 0 then error(missing("felt_milli", frame.tag), 0) end
        greatest = math.max(greatest, threat)
    end
    if required(frame.neutrality, "neutrality", frame.tag) < 0 then error(missing("neutrality", frame.tag), 0) end
    return math.max(0, math.min(100000, math.floor(frame.neutrality * 1000) - greatest))
end

local function evaluate(kind, frame)
    if frame.threats then
        frame = setmetatable({ effective_milli = effective(frame) }, { __index = frame })
    end
    return scorers[kind](frame)
end

local function score(frame)
    local result = evaluate(frame.kind, frame)
    assert(type(result) == "number", "expected a numeric diplomatic score")
    local points = rounded(result)
    if points ~= points or points < -2147483648 or points > 2147483647 then return -2147483648 end
    return points
end

local function optionalScore(frame)
    local ok, result = pcall(score, frame)
    if not ok then
        diagnose("diplomacy." .. tostring(frame.kind), result, frame.recipient, frame.sender)
        return {}
    end
    return { score = result }
end

local function milli(value)
    return rounded(value * 1000)
end

local function cut(value)
    return value < 0 and math.ceil(value) or math.floor(value)
end

local function threatMission(frame)
    local ten = cut(frame.level * milli(defines.country.SPY_THREAT_INCREASE_ACTION) / 1000)
    return cut(cut(ten * frame.share / 1000) / 10)
end

local function ideologicalDistance(group, origin)
    local dx = milli(group.x) - milli(origin.x)
    local dy = milli(group.y) - milli(origin.y)
    return math.floor(dx * dx / 1000) + math.floor(dy * dy / 1000)
end

local function spreadToAll(frame)
    local changes, borders, factions = {}, {}, {}
    local origin = frame.source
    for _, tag in ipairs(frame.neighbours) do borders[tag] = true end
    for _, group in ipairs(frame.groups) do factions[group.faction] = group end
    local whole = cut(math.abs(frame.amount) * (1000 + milli(frame.impact)) / 1000)
    if not factions[origin.factions[1]] then whole = cut(whole / 2) end
    if whole == 0 then return changes end
    local sign = frame.amount < 0 and -1 or 1
    local minimum = cut(whole * 50 / 1000)
    local radius = milli(defines.alignment.FACTION_THREAT_DIST)
    local span = math.floor(radius * radius / 1000)
    local factors = {}
    for _, group in ipairs(frame.groups) do
        factors[group] = radius == 0 and -1 or cut(ideologicalDistance(group, origin) * 1000 / span)
    end
    for _, holder in ipairs(frame.observers) do
        if holder.tag ~= origin.tag then
            local chosen = factions[holder.factions[1]]
            if not chosen then
                local best
                for _, group in ipairs(frame.groups) do
                    local score = ideologicalDistance(group, holder)
                    if not best or score < best or (score == best and group.order < chosen.order) then
                        chosen, best = group, score
                    end
                end
            end
            local reach = math.min(28 * holder.owned, 4000)
            local near = 1001
            if borders[holder.tag] then
                near = 1000
            elseif reach > 0 then
                local squared = assert(geography.squared(holder.capital, origin.capital, true))
                near = math.max(1000 - math.floor(math.floor(math.sqrt(squared)) * 1000 / reach), 0)
            end
            local felt = cut(whole * near / 1000)
            felt = cut(felt * (factors[chosen] or 0) / 1000)
            felt = cut(felt * (1000 - milli(holder.resistance)) / 1000)
            local delta = sign * math.max(felt, minimum)
            if delta ~= 0 then changes[holder.tag] = delta end
        end
    end
    return changes
end

local entries = {
    threat_mission = threatMission,
    threat_to_all = spreadToAll,
    diplomacy_capital_distance = function(frame)
        local result = script.list()
        result[1] = capitalDistance(frame.home, frame.away)
        return result
    end,
    diplomacy_offer_score = score,
    diplomacy_optional_score = optionalScore
}

local register = require("dillen_foreign")
local foreign = register({
    capitalDistance = capitalDistance,
    scorers = scorers, missing = missing, required = required, diagnose = diagnose,
    evaluate = evaluate, factionApi = factionApi, tagFor = tagFor, ideology = ideology,
    iterator = iterator, relation = relation, strategy = strategy, goodsKeys = goodsKeys,
    contains = contains, atWar = atWar, fighting = fighting, effective = effective,
    single = single, fixed = fixed, rounded = rounded, surrenderLevel = surrenderLevel
})
for name, entry in pairs(foreign) do
    assert(not entries[name], name)
    entries[name] = entry
end
return entries
