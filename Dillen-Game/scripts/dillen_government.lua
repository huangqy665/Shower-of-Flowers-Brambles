#!lua binary64
local missing, pending = {}, {}

local function absent(field, target)
    if not field then return missing end
    return { kind = missing, field = field, target = target }
end

local function is_missing(reason)
    return reason == missing or (type(reason) == "table" and reason.kind == missing)
end

local function missing_fields(reason)
    return (reason.target and " target=" .. reason.target or "") .. (reason.field and " field=" .. reason.field or "")
end

local function diagnose(scope, reason, tag, additional)
    local report = rawget(_G, "dillen_diagnostic")
    if not report or reason == pending then return end
    local actor = tag and " tag=" .. tag or ""
    local message
    if is_missing(reason) then
        message = "missing_input" .. actor .. missing_fields(reason) .. (additional or "")
    else
        message = (tag and "native_script_error" .. actor .. " " or "") .. tostring(reason)
    end
    report("government." .. scope, message)
end

local function required(value, field, target)
    if value == nil then error(absent(field, target), 0) end
    return value
end

local function constant(value, field, target)
    return function() return required(value, field, target) end
end

local function iterator(values)
    local cursor = 0
    return function()
        cursor = cursor + 1
        return values[cursor]
    end
end

local function keyed(values, more)
    local result = {}
    for _, value in ipairs(values) do result[value] = true end
    if more then
        for _, value in ipairs(more) do result[value] = true end
    end
    return result
end

local function with_api(scope, bindings, run, fallback, tag)
    local previous = {}
    for key, value in pairs(bindings) do
        previous[key] = _G[key]
        _G[key] = value
    end
    local ok, result = pcall(run)
    for key in pairs(bindings) do _G[key] = previous[key] end
    if ok then return result end
    diagnose(scope, result, tag)
    return fallback
end

local modulus = 4294967296
local sign = modulus / 2
local floor = math.floor

local random = require("dillen_random")

local function worker_seed(clock, salt)
    return (script.mul32(clock.seed % modulus, 2654435761) + clock.hour % modulus * 40503 +
        floor(clock.hour / modulus) + script.mul32(clock.position + 1, 2246822519) + salt * 0x9E3779B9) % modulus
end

local function random_math(seed)
    math.randomseed(seed)
    return setmetatable({ mod = math.fmod }, { __index = math })
end

local function make_tag(key, country)
    return setmetatable({ GetCountry = constant(country) }, { __tostring = constant(key) })
end

local function politics_task(clock)
    local task = ""
    local seed = worker_seed(clock, 1)
    local country = {}
    local tag = make_tag(clock.tag, country)
    country.GetCountryTag = constant(tag)
    local function branch(name)
        return function() task = name end
    end
    return with_api("politics_task", {
        CCurrentGameState = { GetAIRand = random.source(seed) },
        math = random_math(seed),
        Mobilization = branch("mobilization"),
        Laws = branch("laws"),
        OfficeManagement = branch("office"),
        Puppets = function()
            if Utils.HasCountryAIFunction(tag, "HandlePuppets") then task = "puppets" end
        end,
        Liberation = function()
            if task == "" then task = "sovereignty" end
        end
    }, function()
        PoliticsMinister_Tick({ GetCountryTag = constant(tag), GetOwnerAI = constant({ GetCountry = constant(country) }) })
        return task
    end, "")
end

local function intelligence_draw(clock)
    local draw = random.source(worker_seed(clock, 2))()
    local due = script.list()
    if draw % 9 ~= 0 then return due end
    local checks = clock.checks
    if checks then
        local fields = {}
        if not checks.unity then fields[#fields + 1] = "political_values.national_unity" end
        if checks.mode == "" then fields[#fields + 1] = "spy_placement.mode" end
        if checks.home_priority < 0 or checks.home_priority > 3 then fields[#fields + 1] = "spy_placement.home_priority" end
        if checks.foreign_priority < 0 then fields[#fields + 1] = "spy_placement.foreign_priority" end
        if #fields > 0 then
            diagnose("intelligence.home", absent(table.concat(fields, ",")), clock.tag)
            return due
        end
    end
    due[1] = draw
    return due
end

local function fixed(value)
    return { Get = constant(value) }
end

local function ideology(key, group)
    local family = { GetKey = constant(group) }
    return { GetKey = constant(key), GetGroup = constant(family) }
end

local null_party = { ideology = "noIdeology", group = "" }

local function ruling_party(row)
    local parties = required(row.parties, "political_values.ruling_ideology", row.tag)
    if #parties == 0 then return null_party end
    if #parties ~= 1 then error(absent("political_values.ruling_ideology", row.tag), 0) end
    return parties[1]
end

local function calendar(frame)
    return {
        GetYear = constant(frame.year),
        GetMonthOfYear = function() return frame.month - 1 end,
        GetTotalDays = function() return floor(frame.clock.hour / frame.units_per_day) end
    }
end

local function sovereignty(frame)
    local country, approved, candidates = {}, {}, {}
    local tag = make_tag(frame.actor, country)
    local ai = {}
    local minister = { GetCountryTag = constant(tag), GetOwnerAI = constant(ai) }
    local function command(recipient, actor)
        if actor ~= tag or not candidates[recipient] then error("invalid sovereignty command") end
        return { recipient = recipient }
    end
    function ai:Post(order)
        approved[tostring(order.recipient)] = true
    end
    local possible = {}
    for _, row in ipairs(frame.candidates) do
        local candidate = make_tag(row.tag)
        candidates[candidate] = row
        possible[#possible + 1] = candidate
    end
    if #possible == 0 then return {} end
    local function options() return iterator(possible) end
    if frame.action == "release" then
        country.CanCreatePuppet = constant(#possible > 0)
        country.GetPossiblePuppets = options
        return with_api("puppets", { CCreateVassalCommand = command }, function()
            Puppets(minister, tag, country)
            return approved
        end, approved)
    end
    country.MayLiberateCountries = constant(#possible > 0)
    country.GetPossibleLiberations = options
    function minister:IsCapitalSafeToLiberate(target)
        local row = candidates[target]
        if #row.continents ~= 1 or row.unsafe > 0 then return false end
        for _, side in ipairs({ frame.attackers, frame.defenders }) do
            for _, enemy in ipairs(side) do
                if #enemy.continents ~= 1 or enemy.continents[1] == row.continents[1] then return false end
            end
        end
        return true
    end
    return with_api("liberation", { CLiberateCountryCommand = command }, function()
        Liberation(ai, minister, tag, country)
        return approved
    end, approved)
end

local function politics_context(frame, post, queries)
    local country = {
        IsAtWar = constant(frame.war),
        GetRulingIdeology = constant(ideology(frame.ideology, frame.group)),
        IsMobilized = constant(frame.mobilized),
        GetNeutrality = constant(fixed(frame.neutrality)),
        GetTotalIC = constant(frame.ic)
    }
    local tag = make_tag(frame.clock.tag, country)
    local opponents = keyed(frame.attacking, frame.defending)
    local pacts = keyed(frame.pacts)
    local function relation(_, other)
        return {
            HasWar = constant(opponents[tostring(other)] == true),
            HasNap = constant(pacts[tostring(other)] == true)
        }
    end
    local date = calendar(frame)
    local ai = {
        Post = function(_, command) post(command) end,
        GetCurrentDate = constant(date),
        GetRelation = function(_, actor, other)
            if actor == tag then return country:GetRelation(other) end
            error(missing, 0)
        end
    }
    country.GetCountryTag = constant(tag)
    country.GetRelation = relation
    local tags = { [frame.clock.tag] = tag }
    local function get_tag(name)
        if not tags[name] then tags[name] = make_tag(name) end
        return tags[name]
    end
    local api = {
        CCurrentGameState = { Post = post, GetCurrentDate = constant(date) },
        CCountryDataBase = { GetTag = get_tag },
        math = random_math(worker_seed(frame.clock, 1))
    }
    function api.CCurrentGameState.GetProvince(number)
        if queries then
            queries[#queries + 1] = number
            error(pending, 0)
        end
        for _, province in ipairs(frame.provinces or {}) do
            if province.number == number and #province.controllers == 1 then
                return { GetController = constant(get_tag(province.controllers[1])) }
            end
        end
        error(absent("province." .. number .. ".controller"), 0)
    end
    return api, { GetCountryTag = constant(tag), GetOwnerAI = constant(ai) }, country
end

local law_order = {
    "civil_law", "conscription_law", "economic_law", "education_investment_law",
    "industrial_policy_laws", "press_laws", "training_laws"
}

local function unassigned(country, key)
    local origin = country.origins[key]
    return origin == "missing" or (country.no_file and (not origin or origin == ""))
end

local function opening_neutrality(country, owners, ordered)
    if country.origins.neutrality ~= "applied" and not unassigned(country, "neutrality") then return end
    local upper = math.min(100, math.max(0, country.neutrality))
    if country.tag == "REB" then return upper, upper end
    if not ordered or not country.position then return nil, upper end
    local excluded = keyed(country.excluded)
    for _, other in ipairs(owners) do
        if other.position >= country.position then break end
        if not excluded[other.tag] and (not country.factions[1] or country.factions[1] ~= other.factions[1]) then
            local threat = country.felt_milli[other.tag]
            if not threat then return nil, upper end
            return math.min(100, math.max(0, country.neutrality - threat / 1000)), upper
        end
    end
    return upper, upper
end

local function opening_condition(country, key, value)
    if key == "war" then
        if value == "yes" or value == "no" then return country.war == (value == "yes") end
    elseif key == "government" then
        if not country.forms[value] then return false end
        if country.government and country.government ~= "" then
            if country.forms[country.government] then return country.government == value end
        elseif unassigned(country, "government") or country.origins.government == "catalog_baseline" then
            return false
        end
    elseif key == "ideology" or key == "ideology_group" then
        if country.party then return country.party[key] == value end
        if unassigned(country, "ideology") then return false end
    else
        local limit = tonumber(value)
        if not limit then return end
        if key == "national_unity" and (country.origins.national_unity == "applied"
                or unassigned(country, "national_unity")) then
            return country.unity >= limit
        elseif key == "popularity" then
            if not country.party and unassigned(country, "ideology") then return false end
            local support = country.party and country.popularity[country.party.ideology]
            if support then return support >= limit end
        elseif key == "neutrality" then
            if country.effective then return country.effective >= limit end
            if country.upper and country.upper < limit then return false end
        elseif key == "total_ic" and country.total_ic then
            return country.total_ic >= limit
        end
    end
end

local function opening_block(country, block, any)
    local unresolved
    for key, items in pairs(block) do
        for _, item in ipairs(items) do
            local answer, gap
            if key == "and" or key == "or" or key == "not" then
                answer, gap = opening_block(country, item, key ~= "and")
                if key == "not" and answer ~= nil then answer = not answer end
            else
                answer = opening_condition(country, key, item)
            end
            if answer == any then return answer end
            if answer == nil then unresolved = unresolved or gap or key end
        end
    end
    if unresolved then return nil, unresolved end
    return not any
end

local function opening_choice(country, group, options)
    local current = country.selected[group]
    local origin = country.origins[group]
    if current then
        if origin ~= "applied" and origin ~= "catalog_baseline"
            and not (country.no_file and origin == "") then return nil, "history" end
    elseif not unassigned(country, group) then
        return nil, "history"
    end
    for _, law in ipairs(options) do
        if law.id == current or law.experience ~= 0 then return end
        local allowed, gap = opening_block(country, { ["and"] = law.allow }, false)
        if allowed == nil then return nil, gap end
        if allowed then return law.id end
    end
end

local function valid_selection(country, catalog)
    for group, id in pairs(country.selected) do
        if not catalog[id] or catalog[id].group ~= group then
            diagnose("laws.start", absent("laws.selected." .. group), country.tag)
            return false
        end
    end
    return true
end

local function start_laws(frame)
    local groups, owners, moved = {}, {}, {}
    local forms = keyed(frame.forms)
    local ordered = true
    for id, law in pairs(frame.catalog) do
        law.id = id
        local options = groups[law.group] or {}
        options[#options + 1] = law
        groups[law.group] = options
    end
    for _, options in pairs(groups) do
        table.sort(options, function(left, right) return left.order > right.order end)
    end
    for _, country in ipairs(frame.countries) do
        country.position = frame.positions[country.tag]
        country.no_file = country.history == false and country.has_digest == false and country.has_fields == false
        if country.owned > 0 and country.tag ~= "REB" then
            if country.position then owners[#owners + 1] = country else ordered = false end
        end
    end
    table.sort(owners, function(left, right) return left.position < right.position end)
    for _, country in ipairs(frame.countries) do
        if not country.no_file and not (country.history and country.has_digest and country.has_fields) then
            diagnose("laws.start", absent("history"), country.tag)
        elseif valid_selection(country, frame.catalog) then
            country.forms = forms
            country.party = country.parties[1]
            country.government = country.governments[1]
            country.total_ic = country.industry[1]
            country.effective, country.upper = opening_neutrality(country, owners, ordered)
            local gaps, vacant, changed = {}, {}, false
            for _, group in ipairs(law_order) do
                local options = groups[group]
                local choice, gap
                if options and #options > 0 then
                    choice, gap = opening_choice(country, group, options)
                else
                    gap = "catalog"
                end
                if choice then
                    country.selected[group] = choice
                    changed = true
                elseif gap then
                    gaps[#gaps + 1] = group .. ":" .. gap
                elseif not country.selected[group] then
                    vacant[group] = true
                end
            end
            if changed or next(vacant) then
                moved[country.tag] = { selected = country.selected, vacant = vacant }
            end
            if #gaps > 0 then diagnose("laws.start", absent(table.concat(gaps, ",")), country.tag) end
        end
    end
    return moved
end


local function laws(request)
    local frame = request.plan or request
    local changes = script.list()
    local queries = request.lookup and script.list()
    if queries then
        local has_hook = false
        for _, name in ipairs(law_order) do
            if Utils.HasCountryAIFunction(frame.clock.tag, "CallLaw_" .. name) then
                has_hook = true
                break
            end
        end
        if not has_hook then return queries end
    end
    local function post(command)
        if command.enabled then changes[#changes + 1] = command.key end
    end
    local api, minister, country = politics_context(frame, post, queries)
    local groups, by_key, database, selected = {}, {}, {}, {}
    local null_group = { GetIndex = constant(0), GetKey = constant("noLawgroup") }
    local null_law = {
        GetGroup = constant(null_group), GetIndex = constant(0),
        GetKey = constant("noLaw"), ValidFor = constant(true)
    }
    database[0], selected[null_group] = null_law, null_law
    local blocked, proposals = {}, {}
    local function valid_for(key, group)
        if selected[group] == null_law and not (frame.vacant and frame.vacant[group:GetKey()]) then
            if not blocked[group] and not queries and not request.approved then
                proposals[#proposals + 1] = "laws.selected." .. group:GetKey() .. ":" .. key
                blocked[group] = true
            end
            return false
        end
        if request.approved then return request.approved == key end
        changes[#changes + 1] = key
        return false
    end
    for index, key in ipairs(law_order) do
        local group = { GetIndex = constant(index), GetKey = constant(key), members = {} }
        by_key[key] = group
        groups[index] = group
    end
    for _, row in ipairs(frame.laws) do
        local group = by_key[row.group]
        if not group then diagnose("laws.group", absent("laws.group:" .. row.group), frame.clock.tag) return script.list() end
        group.members[#group.members + 1] = row
    end
    for _, group in ipairs(groups) do
        local current = frame.current_laws[group:GetKey()]
        if #group.members == 0 then
            diagnose("laws.group", absent("laws.catalog." .. group:GetKey()), frame.clock.tag)
            return script.list()
        end
        table.sort(group.members, function(left, right) return left.order < right.order end)
        for _, row in ipairs(group.members) do
            local key = row.key
            local law = {
                GetGroup = constant(group), GetIndex = constant(#database + 1),
                GetKey = constant(key), ValidFor = function() return valid_for(key, group) end
            }
            database[#database + 1] = law
            if row.key == current then selected[group] = law end
        end
        if current == nil then selected[group] = null_law end
        if not selected[group] then diagnose("laws.current", absent("laws.selected." .. group:GetKey()), frame.clock.tag) return script.list() end
    end
    table.insert(groups, 1, null_group)
    api.CLawDataBase = {
        GetGroups = function() return iterator(groups) end,
        GetLaw = function(index) return database[index] end,
        GetNumberOfLaws = constant(#database + 1)
    }
    country.GetLaw = function(_, group) return selected[group] end
    local call_country = Utils.CallCountryAI
    api.Utils = setmetatable({
        CallCountryAI = function(...)
            local ok, result = pcall(call_country, ...)
            if ok then return result end
            if result ~= pending and not is_missing(result) then error(result, 0) end
            diagnose("laws.country", result, frame.clock.tag)
        end
    }, { __index = Utils })
    api.CChangeLawCommand = function(actor, law, group)
        if actor ~= minister:GetCountryTag() or law:GetGroup() ~= group then error("invalid law") end
        return { key = law:GetKey(), SetEnablePostMessage = function(command, enabled) command.enabled = enabled end }
    end
    local result = with_api("laws", api, function()
        Laws(minister)
        return queries or changes
    end, queries or changes, frame.clock.tag)
    if #proposals > 0 then
        diagnose("laws.adopt", absent(table.concat(proposals, ",")), frame.clock.tag, " previous=noLaw")
    end
    return result
end

local function single(value)
    if value == 0 then return value end
    local mantissa, exponent = math.frexp(value)
    local scaled = mantissa * 16777216
    local rounded = floor(scaled)
    local fraction = scaled - rounded
    if fraction > 0.5 or (fraction == 0.5 and rounded % 2 == 1) then rounded = rounded + 1 end
    return math.ldexp(rounded, exponent - 24)
end

local function distance(left, right, source, target)
    local function difference(axis)
        local origin = required(required(left, "alignment", source)[axis], "alignment." .. axis, source)
        local other = required(required(right, "alignment", target)[axis], "alignment." .. axis, target)
        return floor(origin * 1000 + 0.5) - floor(other * 1000 + 0.5)
    end
    local horizontal, vertical = difference("x"), difference("y")
    local squares = floor(horizontal ^ 2 / 1000) + floor(vertical ^ 2 / 1000)
    local root = single(math.sqrt(single(single(squares) / 1000)))
    local rounded = floor(single(single(root + single(0.0005)) * 1000))
    return fixed(single(rounded / 1000))
end

local function war_ceiling(frame, target)
    local ceiling = math.max(0, target.felt_milli, target.reverse_milli)
    if target.claims then
        ceiling = ceiling + floor(defines.diplomacy.NEUT_REDUCTION_AT_CLAIMS * 1000)
    end
    if target.remote == 1 then
        if target.continents_known ~= 1 then error(absent("capital.continent", target.tag), 0) end
        ceiling = ceiling - floor(defines.diplomacy.NEUT_INCREASE_DIFF_CONTINENT * 1000)
    end
    if #frame.factions > 0 then
        if #frame.factions ~= 1 or #frame.faction_neutrality ~= 1 then error(absent("faction.neutrality"), 0) end
        ceiling = ceiling + floor(frame.faction_neutrality[1] * 1000 + 0.5)
    end
    return single(math.max(0, ceiling) / 1000)
end

local function preparation_targets(frame, api, country)
    local active, targets, limits = false, {}, {}
    local enemies = keyed(frame.attacking, frame.defending)
    for _, row in ipairs(frame.preparations) do
        local target = row.countries and row.countries[1]
        if not target or #row.countries ~= 1 or target.tag ~= row.tag then
            error(absent("war_targets.countries", row.tag), 0)
        end
        if row.tag ~= frame.clock.tag then
            local owns_land = target.owned > 0
            local same_faction = frame.factions[1] and frame.factions[1] == target.factions[1]
            local puppet = target.overlords[1] == frame.clock.tag
            if (owns_land or target.exile) and not same_faction and not puppet then active = true end
            if owns_land and not target.exile and not enemies[row.tag] and target.kind == "country" then
                local ceiling = war_ceiling(frame, target)
                if ceiling then
                    local other = { Exists = constant(owns_land) }
                    local tag = make_tag(row.tag, other)
                    tag.IsValid = constant(row.tag ~= "")
                    tag.IsReal = constant(target.kind == "country")
                    other.GetCountryTag = constant(tag)
                    targets[#targets + 1] = other
                    limits[row.tag] = ceiling
                end
            end
        end
    end
    api.CCurrentGameState.GetCountries = function() return iterator(targets) end
    country.GetMaxNeutralityForWarWith = function(_, target) return fixed(limits[tostring(target)]) end
    return active, limits
end

local function truncate(value)
    if value < 0 then return math.ceil(value) end
    return floor(value)
end

local function thousandths(value)
    return floor(single(single(value + single(0.0005)) * 1000))
end

local function militarist(profile)
    if #required(profile.governments, "governments", profile.tag) ~= 1 then
        error(absent("governments", profile.tag), 0)
    end
    local parties = profile.governments[1]
    local share = floor(single(single(single(1 / math.max(#parties, 1)) + 0.0005) * 1000))
    local military, capital, diplomacy = 0, 0, 0
    for _, party in ipairs(parties) do
        local across, above, weight = party.across, party.above, party.weight * share
        local score = truncate(above / 2)
        if above > 0 then
            score = score + truncate((across < 0 and 330 or 500) * (above + math.abs(across)) / 1000)
        end
        local wealth = across < 0 and -across or (above < 0 and truncate((across + above) / 2) or 0)
        local influence = (200 - math.abs(truncate(across / 1000))) * 500 - truncate(above / 2)
        military = military + truncate(score * weight / 1000)
        capital = capital + truncate(wealth * weight / 1000)
        diplomacy = diplomacy + truncate(influence * weight / 1000)
    end
    return truncate(military * 1000 / math.max(military + diplomacy + capital, 1000)) >= 400
end

local geography = require("dillen_map_distance")

local function radar_visibility(report)
    local controller = report.controllers[1]
    if not controller or #report.transmitters == 0 then return 1000 end
    local signal = 1000
    for _, parts in ipairs(report.transmitters) do
        local first
        for _, part in ipairs(parts) do
            if not first or part.line < first.line or (part.line == first.line and part.column < first.column) then
                first = part
            end
        end
        if first then signal = math.max(signal, thousandths(first.strength)) end
    end
    local technology = math.max(100, truncate(thousandths(controller.technology) / 100))
    return 1000 + truncate(truncate(signal * technology / 1000) * thousandths(defines.military.BASE_RADIO_STRENGTH) / 1000)
end

local function radar_contacts(forces)
    local sighted = {}
    if not forces.networks or #forces.networks == 0 then return sighted end
    local range = thousandths(defines.military.RADAR_RANGE)
    for _, report in ipairs(forces.reports) do
        local controller = report.controllers[1]
        local encryption = controller and thousandths(controller.encryption) or 0
        local visibility
        for _, network in ipairs(forces.networks) do
            if thousandths(network.decryption) >= encryption then
                visibility = visibility or radar_visibility(report)
                for _, station in ipairs(network.sites) do
                    local reach = station.level * truncate(range * visibility / 1000)
                    local radius = truncate(250000 * reach / 1000000)
                    if assert(geography.squared(report.id, station.id)) < radius * radius then
                        sighted[report.id] = true
                        break
                    end
                end
            end
            if sighted[report.id] then break end
        end
    end
    return sighted
end

local function perception(forces, factor, draw, observer)
    local weights = required(forces.weights, "spy_placement.foreign_by_tag.weights", observer)
    if #weights ~= SpyMission.SPYMISSION_MAX then error(absent("spy_placement.foreign_by_tag.weights", observer), 0) end
    local total = 0
    for _, weight in ipairs(weights) do total = total + weight end
    local share = total == 0 and 0 or floor(weights[SpyMission.SPYMISSION_MILITARY + 1] * 1000 / total)
    local bonus = floor(defines.country.SPY_INTEL_MISSION_BONUS * share)
    local known = thousandths(single(single(bonus / 1000) + factor))
    local chance = truncate(known * defines.country.SPY_UNIT_DETECTION_CHANCE / 10)
    local uncertainty = math.max(single(0.2), math.min(1, single(1 - factor + 0.2)))
    local seen, hidden = 0, 0
    local radar = radar_contacts(forces)
    for _, unit in ipairs(forces.units) do
        local roll = draw()
        if unit.strength ~= 0 then
            if #unit.sectors ~= 1 then error(absent("force.location", observer), 0) end
            local sector = unit.sectors[1]
            local limit = chance + (sector.sea == 1 and forces.naval or forces.land)
            if sector.sighted > 0 or radar[sector.id] or roll % 100 < limit then
                seen = seen + unit.strength
            else
                hidden = hidden + unit.strength
            end
        end
    end
    local scale = truncate(thousandths(single(1 + uncertainty)) * hidden / 1000)
    local centred = single(single(draw() / sign) - 0.5)
    local spread = thousandths(single(centred * uncertainty))
    return single((seen + math.max(0, hidden + truncate(spread * scale / 1000))) / 1000)
end

local stream_work = 900000

local function mobilization_advance(frame)
    local model = frame.readings.observations[1]
    if frame.position > 0 and model then
        local remaining = frame.position * (#model.units + 1)
        if remaining * 90 > stream_work then
            diagnose("mobilization.stream", "instruction_budget tag=" .. frame.clock.tag .. " target=" .. frame.readings.tag)
            return { readings = { tag = frame.readings.tag }, unavailable = true }
        end
        local state = random.generator(worker_seed(frame.clock, 1))
        local block = #state.words
        while remaining > 0 do
            random.draw(state, sign)
            local skip = math.min(remaining - 1, block - state.index)
            state.index = (state.index + skip) % block
            state.draws = state.draws + skip
            remaining = remaining - 1 - skip
        end
        frame.snapshot = state
    end
    return frame
end

local function estimate(frame)
    local readings = frame.readings
    local own = required(readings.own[1], "strength_milli", readings.tag)
    if own < 0 then error(absent("strength_milli", readings.tag), 0) end
    local perceived = readings.perceived[1]
    if perceived then
        perceived = single(perceived / 1000)
    else
        local model = required(readings.observations[1], "intel.observations", readings.tag)
        if #model.units * 370 > stream_work then
            diagnose("mobilization.estimate", "instruction_budget tag=" .. frame.clock.tag .. " target=" .. readings.tag)
            return { tag = readings.tag }
        end
        local draw
        if frame.snapshot then
            draw = function() return random.draw(frame.snapshot, sign) end
        else
            draw = random.source(worker_seed(frame.clock, 1))
        end
        draw()
        perceived = perception(model, single(frame.factor_milli / 1000), draw, readings.tag)
    end
    return { tag = readings.tag, own = single(own / 1000), perceived = perceived }
end

local function mobilization_estimate(frame)
    if frame.unavailable then return { tag = frame.readings.tag } end
    local ok, result = pcall(estimate, frame)
    if ok then return result end
    diagnose("mobilization.estimate", result, frame.clock.tag)
    return { tag = frame.readings.tag }
end

local function border_tags(groups)
    local tags, seen = script.list(), {}
    for _, group in ipairs(groups) do
        if type(group) == "string" then group = { group } end
        for _, name in ipairs(group) do
            if not seen[name] then
                tags[#tags + 1] = name
                seen[name] = true
            end
        end
    end
    return tags
end

local function by_tag(rows)
    local lookup = {}
    for _, row in ipairs(rows or {}) do lookup[row.tag] = row end
    return lookup
end

local function mobilization_probe(request)
    local previous = request.previous
    if previous and previous.done then return previous end
    local frame = request.plan or request
    local clock = frame.clock
    local result = {
        done = true, enable = false, countries = script.list(), provinces = script.list(),
        neighbours = script.list(), risks = script.list(), forces = script.list()
    }
    local function query(list, key)
        list[#list + 1] = key
        result.done = false
        error(pending, 0)
    end
    local api, minister, country = politics_context(frame, function(command)
        if command.actor == clock.tag and command.enable == true then result.enable = true end
    end)
    local actor, ai = minister:GetCountryTag(), minister:GetOwnerAI()
    country.HasFaction = constant(#frame.factions > 0)
    country.GetFaction = function()
        if #frame.factions ~= 1 or #frame.leaders ~= 1 then error(absent("faction.leader"), 0) end
        local leader = frame.leaders[1]
        return { GetFactionLeader = constant(make_tag(leader.tag, { IsAtWar = constant(leader.war) })) }
    end
    country.GetNeutrality = function() return fixed(single(required(frame.neutrality, "political_values.neutrality"))) end
    local active, limits
    local function preparing()
        if active == nil then active, limits = preparation_targets(frame, api, country) end
        return active
    end
    country.GetStrategy = constant({
        IsPreparingWar = preparing,
        IsPreparingWarWith = function(_, target)
            if not limits then preparing() end
            return limits[tostring(target)] ~= nil
        end
    })
    local lookup = request.lookup or {}
    local foreign = by_tag(lookup.countries)
    local adjacent = by_tag(lookup.neighbours)
    local risks = by_tag(request.risks)
    local forces = by_tag(request.forces)
    local get_tag = api.CCountryDataBase.GetTag
    local function neighbours(rows)
        local tags, positions, seen = {}, {}, {}
        for _, row in ipairs(rows) do
            if not seen[row.tag] then
                if row.position < 0 then error(absent("spy_placement.home_position", row.tag), 0) end
                local tag = get_tag(row.tag)
                positions[tag] = row.position
                tags[#tags + 1] = tag
                seen[row.tag] = true
            end
        end
        table.sort(tags, function(left, right) return positions[left] < positions[right] end)
        return iterator(tags)
    end
    local function industry(row)
        if not row.capacity_known then error(absent("daily.capacity_known", row.tag), 0) end
        return floor(required(row.ic, "daily.ic", row.tag))
    end
    local function bind_country(name)
        local tag = get_tag(name)
        if tag == actor then return tag end
        local other, frontier, risk = foreign[name], adjacent[name], risks[name]
        tag.GetCountry = function()
            if not request.lookup then query(result.countries, name) end
            if not other and not frontier then error(absent("countries", name), 0) end
            return {
                GetCountryTag = constant(tag),
                IsAtWar = function() return required(required(other).war) end,
                GetTotalIC = function() return industry(required(frontier)) end,
                GetNeighbours = function() return neighbours(required(other).neighbours) end,
                GetRelation = function(_, peer)
                    local enemies = keyed(required(other).attacking, other.defending)
                    return { HasWar = constant(enemies[tostring(peer)] == true) }
                end,
                GetNumberOfControlledProvinces = function() return required(required(risk).controlled) end,
                GetStrategy = function()
                    local function weight(key)
                        local pair = required(required(risk, "risks", name).weights[1], "strategy_pair." .. key, name)
                        return required(pair[key], "strategy_pair." .. key, name)
                    end
                    return {
                        GetAntagonism = function() return weight("antagonism") end,
                        GetFriendliness = function() return weight("friendliness") end,
                        IsMilitarist = function() return militarist(required(risk)) end
                    }
                end
            }
        end
        return tag
    end
    api.CCountryDataBase.GetTag = bind_country
    for name in pairs(adjacent) do bind_country(name) end
    function api.CCurrentGameState.GetProvince(number)
        for _, provinces in ipairs({ lookup.provinces or {}, request.provinces or {} }) do
            for _, row in ipairs(provinces) do
                if row.number == number then
                    if #row.controllers ~= 1 then error(absent("province." .. number .. ".controller"), 0) end
                    return { GetController = constant(get_tag(row.controllers[1])) }
                end
            end
        end
        if not request.lookup then
            result.neighbours[1] = clock.tag
        elseif request.provinces or #lookup.countries == 0 then
            error(absent("province." .. number .. ".controller"), 0)
        end
        query(result.provinces, number)
    end
    local relation = country.GetRelation
    function country:GetRelation(other)
        local status = relation(self, other)
        status.GetThreat = function() return fixed(single(required(required(adjacent[tostring(other)]).felt_milli) / 1000)) end
        return status
    end
    function country:IsNonExileNeighbour(other)
        local row = required(foreign[tostring(other)])
        return not row.exile and row.adjacent > 0
    end
    function country:GetTotalIC() return industry(frame) end
    function country:GetNeighbours()
        if not request.lookup then query(result.neighbours, clock.tag) end
        return neighbours(required(lookup.neighbours))
    end
    function country:GetNumberOfControlledProvinces() return required(request.controlled) end
    function ai:GetCountryAlignmentDistance(left, right)
        if left ~= country then error(missing, 0) end
        local target = tostring(right:GetCountryTag())
        return distance(frame.alignment, required(adjacent[target], "neighbours", target).alignment, clock.tag, target)
    end
    function ai:CanDeclareWar(source, target)
        if target ~= actor then error(missing, 0) end
        local name = tostring(source)
        if not request.risks then query(result.risks, name) end
        local pair = required(risks[name], "risks", name).declaration
        if #pair ~= 1 then error(absent("declaration_review", name), 0) end
        return pair[1]
    end
    api.CAIIntel = function(source, target)
        local name = tostring(source)
        local risk = required(risks[name], "risks", name)
        if target ~= actor then error(missing, 0) end
        local factor = single(required(risk.factor[1], "intel_factor_milli", name) / 1000)
        local strength = forces[name]
        return {
            GetFactor = constant(factor),
            CalculateTheirPercievedMilitaryStrengh = function()
                if not request.forces then query(result.forces, { tag = name, factor_milli = risk.factor[1] }) end
                return required(required(strength, "forces", name).perceived, "perceived_strength_milli", name)
            end,
            CalculateOurMilitaryStrength = function() return required(required(strength, "forces", name).own, "strength_milli", name) end
        }
    end
    local native = CalculateWarDesirability
    api.CalculateWarDesirability = function(...)
        local ok, score = pcall(native, ...)
        if ok then return score end
        if score ~= pending then error(score, 0) end
        return 0
    end
    api.CToggleMobilizationCommand = function(source, enable) return { actor = tostring(source), enable = enable } end
    return with_api("mobilization", api, function()
        Mobilization(minister)
        return result
    end, result, clock.tag)
end

local function mobilization(request)
    local result = mobilization_probe(request)
    if not result.done then diagnose("mobilization.lookup", absent("lookup"), (request.plan or request).clock.tag) end
    return result.done and result.enable
end

local offices = {
    "head_of_state", "head_of_government", "foreign_minister", "armament_minister",
    "minister_of_security", "minister_of_intelligence", "chief_of_staff",
    "chief_of_army", "chief_of_navy", "chief_of_air"
}

local function cabinet_window(frame)
    local excluded, numbers = keyed(frame.removed), {}
    for _, number in ipairs(frame.roster) do
        if not excluded[number] then
            numbers[#numbers + 1] = number
            excluded[number] = true
        end
    end
    table.sort(numbers)
    local intervals = script.list()
    for _, number in ipairs(numbers) do
        local last = intervals[#intervals]
        if last and number == last.upper + 1 then
            last.upper = number
        else
            intervals[#intervals + 1] = { lower = number, upper = number }
        end
    end
    if #intervals == 0 then return script.list() end
    local result = script.list()
    result[1] = { lower = numbers[1], upper = numbers[#numbers], intervals = intervals }
    return result
end

local function cabinet_index(frame)
    local removed, positions, result = keyed(frame.removed), {}, {}
    for position, id in ipairs(frame.roster) do
        if not removed[id] and not positions[id] then positions[id] = position end
    end
    for _, person in ipairs(frame.people) do
        if positions[person.id] then result[person.key] = positions[person.id] end
    end
    return result
end

local function pick_minister(eligible, post, ruling, opening)
    local first, family
    for _, nominee in ipairs(eligible) do
        if (not opening and post:GetIndex() == 1) or nominee:CanTakePosition(post) then
            if nominee.party == ruling.ideology then return nominee.id end
            if nominee.family == ruling.group then family = nominee.id end
            first = first or nominee.id
        end
    end
    return family or first
end

local function resource_values(frame, country)
    local goods = {
        [CGoodsPool._METAL_] = "metal", [CGoodsPool._ENERGY_] = "energy",
        [CGoodsPool._RARE_MATERIALS_] = "rare_materials", [CGoodsPool._CRUDE_OIL_] = "crude_oil"
    }
    local function amount(value, field, target)
        if type(value) ~= "number" or value < 0 then error(absent(field, target), 0) end
        return value
    end
    local function account()
        local rows = required(frame.ledgers, "ledgers")
        if #rows == 1 and rows[1].tag == frame.tag then return rows[1] end
        if #rows ~= 0 then error(absent("ledgers.tag"), 0) end
        local inputs = required(frame.ledger_inputs, "ledger_inputs")
        local fields = {}
        if not inputs.base_ic_known then fields[#fields + 1] = "daily.base_ic_known" end
        if not inputs.capacity_known then fields[#fields + 1] = "daily.capacity_known" end
        if not inputs.technology_ic then fields[#fields + 1] = "capacity.technology_ic" end
        if not inputs.global_complete then fields[#fields + 1] = "capacity.global_ic.complete" end
        if not inputs.global_total then fields[#fields + 1] = "capacity.global_ic.total" end
        if not inputs.capacity_known and inputs.stocks then
            for _, good in ipairs({ "energy", "metal", "rare_materials" }) do
                if not inputs.stocks[good] then fields[#fields + 1] = "stockpiles.amounts." .. good end
            end
        end
        if not inputs.technology_ic and inputs.technology_gap and inputs.technology_gap ~= "" then
            fields[#fields + 1] = "capacity.technology_gap:" .. inputs.technology_gap
        end
        if not inputs.global_complete and inputs.global_missing and #inputs.global_missing > 0 then
            fields[#fields + 1] = "capacity.global_ic.missing:" .. table.concat(inputs.global_missing, "+")
        end
        if #fields == 0 then fields[1] = "trade_from/trade_to.cardinality" end
        error(absent(table.concat(fields, ",")), 0)
    end
    local function as_float(value)
        return single(single(floor(value * 1000 + 0.5)) / 1000)
    end
    local function production(row)
        local output = required(row.output, "daily.totals")
        local fields = {}
        for _, name in ipairs({ "energy", "metal", "rare_materials", "crude_oil" }) do
            if type(output[name]) ~= "number" or output[name] < 0 then fields[#fields + 1] = "daily.totals." .. name end
        end
        if #fields == 0 then return output end
        if #fields == 4 and row.opening_base and #row.opening_base == 1 then
            local base = amount(row.opening_base[1], "base_values.ic")
            return { energy = base * 2, metal = base, rare_materials = base / 2, crude_oil = 0 }
        end
        error(absent(table.concat(fields, ",")), 0)
    end
    local function balances()
        local row, result = account(), {}
        local capacity, output = required(row.capacity, "daily.totals.capacity"), production(row)
        local base = amount(row.base_ic, "daily.base_ic")
        local industry = single((as_float(required(capacity.tech, "capacity.technology_ic")) +
            as_float(required(capacity.global, "capacity.global_ic.total"))) * base + base)
        local needs = { metal = industry, energy = industry * 2, rare_materials = industry / 2 }
        for _, key in pairs(goods) do
            local cost
            if key ~= "crude_oil" then
                cost = amount(required(capacity.ordinary, "ordinary_stock_cost")[key], "ordinary_stock_cost." .. key)
            elseif row.refinery_status == "settled" and row.refined and row.refined >= 0 then
                cost = row.refined
            end
            result[key] = { expense = cost, paid = 0, home = as_float(output[key]), incoming = 0 }
        end
        for _, route in ipairs(required(row.routes, "trade.routes")) do
            if not route.active or (route.sender ~= row.tag and route.recipient ~= row.tag) then
                error(absent("trade.active/sender/recipient"), 0)
            end
            local target = route.sender == row.tag and route.recipient or route.sender
            if route.settled == "settled" then
                local source = route.sender == row.tag and "trade_from" or "trade_to"
                local name = "trade.delivered." .. source
                local debits = required(required(route.delivered, "trade.delivered", target)[source], name, target)
                for key, book in pairs(result) do
                    book.paid = book.paid + amount(debits[key], name .. "." .. key, target)
                end
            elseif route.settled ~= "unattempted" and route.settled ~= "inactive_convoy" and
                route.settled ~= "insufficient_stock" then
                error(absent("trade.last_result:" .. tostring(route.settled), target), 0)
            end
        end
        if #required(row.deliveries, "convoys.routes") ~= row.convoy_count then
            error(absent("convoys.routes.count"), 0)
        end
        for index, delivery in ipairs(row.deliveries) do
            local name = "convoys.routes[" .. index .. "]."
            if delivery.last_day ~= amount(row.delivery_day, "convoys.last_day") then
                error(absent(name .. "last_day:" .. tostring(delivery.last_day) .. "/" .. row.delivery_day), 0)
            end
            if delivery.status == "settled" then
                local source, destination = delivery.source_pool_kind, delivery.destination_pool_kind
                if source ~= "local" and source ~= "nation" then error(absent(name .. "source_pool_kind"), 0) end
                if destination ~= "local" and destination ~= "nation" then error(absent(name .. "destination_pool_kind"), 0) end
                local daily = required(delivery.daily, name .. "daily")
                local posting = daily.posting
                local inbound, outbound = destination == "nation", source == "nation"
                if posting ~= nil then
                    if type(posting) ~= "table" or type(posting.inbound) ~= "boolean"
                        or type(posting.outbound) ~= "boolean" or type(posting.milli) ~= "table" then
                        error(absent(name .. "posting"), 0)
                    end
                    inbound, outbound = posting.inbound, posting.outbound
                end
                for key, book in pairs(result) do
                    local moved = amount(daily[key], name .. "daily." .. key)
                    local raw = posting and posting.milli[key]
                    if posting then
                        if raw == nil and moved == 0 then raw = 0 end
                        if type(raw) ~= "number" or raw < 0 or raw ~= math.floor(raw) then error(absent(name .. "posting." .. key), 0) end
                        moved = raw / 1000
                    end
                    if outbound then book.paid = book.paid + (raw or moved * 1000) end
                    if inbound then book.incoming = book.incoming + moved end
                end
            elseif delivery.status ~= "same_pool_noop" then
                error(absent(name .. "status:" .. tostring(delivery.status)), 0)
            end
        end
        for key, book in pairs(result) do
            if book.expense then
                book.expense = math.max(as_float(book.expense + book.paid / 1000), needs[key] or 0)
            end
            book.incoming = as_float(book.incoming)
        end
        return result
    end
    local ledger
    local function read(self, owner, index)
        if owner ~= country then error(absent("resource.owner"), 0) end
        ledger = ledger or balances()
        local book = required(ledger[goods[index]], "goods." .. tostring(index))
        self.vDailyExpense, self.vDailyHome, self.vConvoyedIn = book.expense, book.home, book.incoming
    end
    local function unresolved(_, key)
        if key == "vDailyExpense" then
            local row = frame.ledgers[1]
            local details = row.refinery_missing and table.concat(row.refinery_missing, ",") or ""
            error(absent("refinery_receipt.crude_used status=" .. tostring(row.refinery_status) ..
                (details ~= "" and " missing=" .. details or "")), 0)
        end
    end
    return function() return setmetatable({ GetResourceValues = read }, { __index = unresolved }) end
end

local function cabinet(frame)
    local opening = frame.task == "opening"
    local scheduled = opening or (frame.day - 1) % 7 == 0
    if not scheduled and frame.task ~= "office" then return {} end
    local ruling = ruling_party(frame)
    local order, groups, posts, people, eligible, chosen = {}, {}, {}, {}, {}, {}
    for index, number in ipairs(frame.roster) do order[number] = order[number] or index end
    local function party(key, group)
        groups[group] = groups[group] or { GetKey = constant(group) }
        return { GetKey = constant(key), GetGroup = constant(groups[group]) }
    end
    for index, key in ipairs(offices) do
        if not frame.holders[key] or #frame.holders[key] > 1 then diagnose("cabinet.holder", absent("holders." .. key), frame.tag) return {} end
        posts[index] = { GetKey = constant(key), GetIndex = constant(index) }
    end
    for _, row in ipairs(frame.pool) do
        if order[row.id] and row.start <= frame.hour then
            if people[row.id] then diagnose("cabinet.roster", absent("roster." .. row.id), frame.tag) return {} end
            local traits = {}
            for _, item in ipairs(row.positions) do traits[item.post] = item.trait end
            local nominee = {
                id = row.id, party = row.ideology, family = row.group,
                joined = math.max(frame.origin, row.start),
                GetIdeology = constant(party(row.ideology, row.group)),
                CanTakePosition = function(_, post) return traits[post:GetKey()] ~= nil end,
                GetPersonality = function(_, post) return { GetKey = constant(traits[post:GetKey()]) } end
            }
            people[row.id] = nominee
            eligible[#eligible + 1] = nominee
        end
    end
    table.sort(eligible, function(left, right)
        if left.joined ~= right.joined then return left.joined < right.joined end
        return order[left.id] < order[right.id]
    end)
    if scheduled then
        for index, key in ipairs(offices) do
            if #frame.holders[key] == 0 then chosen[key] = pick_minister(eligible, posts[index], ruling, opening) end
        end
    end
    if frame.task ~= "office" then return chosen end
    local country = {
        GetRulingIdeology = constant(party(ruling.ideology, ruling.group)),
        GetPossibleMinisters = function() return iterator(eligible) end,
        GetMinister = function(_, post) return people[frame.holders[post:GetKey()][1]] end,
        GetFaction = function()
            if #frame.factions > 1 then error(absent("in_faction.cardinality"), 0) end
            return { GetTag = constant(frame.factions[1] or "") }
        end,
        GetManpower = function() return fixed(required(frame.manpower[1], "stockpiles.manpower")) end,
        IsAtWar = constant(frame.war)
    }
    local tag = make_tag(frame.tag, country)
    country.GetCountryTag = constant(tag)
    local ai = { GetCountry = constant(country), GetCountryTag = constant(tag) }
    function ai:Post(command)
        if command and command.id ~= frame.holders[command.post][1] then chosen[command.post] = command.id end
    end
    local api = {
        CGovernmentPositionDataBase = { GetGovernmentPositionByIndex = function(index) return posts[index] end },
        CChangeMinisterCommand = function(actor, nominee, post)
            if actor == tag and people[nominee.id] == nominee and nominee:CanTakePosition(post) then
                return { id = nominee.id, post = post:GetKey() }
            end
        end,
        CResourceValues = resource_values(frame, country)
    }
    local scope, gap, additional
    local function optional(name, callback)
        return function(...)
            local ok, reason = pcall(callback, ...)
            if not ok then
                if not is_missing(reason) then error(reason, 0) end
                if gap then
                    additional = (additional or "") .. " also=" .. name .. missing_fields(reason)
                else
                    scope, gap = "cabinet." .. name, reason
                end
            end
        end
    end
    api.ArmamentMinister = optional("armament", ArmamentMinister)
    if frame.war and not frame.manpower[1] then api.ChiefOfStaff = optional("staff", ChiefOfStaff) end
    if #frame.factions > 1 then api.ForeignMinister = optional("foreign", ForeignMinister) end
    local appointments = with_api("cabinet", api, function()
        OfficeManagement({ GetOwnerAI = constant(ai), GetCountryTag = constant(tag) })
        return chosen
    end, chosen, frame.tag)
    if gap then diagnose(scope, gap, frame.tag, additional) end
    return appointments
end

local function presence(priority, weights, target)
    if type(priority) ~= "number" or priority < 0 or priority > 3 or priority % 1 ~= 0 then return nil, "priority" end
    if not weights or #weights ~= SpyMission.SPYMISSION_MAX then return nil, "weights" end
    local primary, peak = SpyMission.SPYMISSION_MAX, 0
    for index, value in ipairs(weights) do
        if type(value) ~= "number" or value < 0 or value > 3 or value % 1 ~= 0 then return nil, "weights[" .. index .. "]" end
        if value > peak then primary, peak = index - 1, value end
    end
    return {
        GetPriority = constant(priority), GetPrimaryMission = constant(primary),
        GetMissionPriority = function(_, mission)
            if mission < 0 or mission >= SpyMission.SPYMISSION_MAX then return 0 end
            local value = weights[mission + 1]
            if value == nil then error(absent("spy_placement.weights[" .. (mission + 1) .. "]", target), 0) end
            return value
        end
    }
end

local function intelligence_surrender(row)
    if row.exile then return fixed(0) end
    if row.surrender_known then
        return fixed(single(required(row.surrender, "daily.surrender_progress", row.tag) / 100))
    end
    local report = required(row.victory and row.victory[1], "daily.surrender_known", row.tag)
    if required(report.controlled, "victory.controlled", row.tag) == 0 then return fixed(1) end
    local unity = required(report.unity and report.unity[1], "political_values.national_unity", row.tag)
    if unity < 0 or unity > 100 then error(absent("political_values.national_unity", row.tag), 0) end
    local divisor = floor(floor(unity * 1000 + 0.5) / 100)
    if divisor == 0 then return fixed(1) end
    local total, held = 0, 0
    for _, core in ipairs(required(report.cores, "victory.cores", row.tag)) do
        if not core.points or core.points < 0 or (core.held ~= 0 and core.held ~= 1) then
            error(absent("victory.core_points", row.tag), 0)
        end
        total = total + core.points
        held = held + core.points * core.held
    end
    local occupied = total > 0 and 1000 - floor(held * 1000 / total) or 0
    return fixed(single(math.min(1000, floor(occupied * 1000 / divisor)) / 1000))
end

local function current_industry_bound(bound, hour, units)
    if not bound or not bound.resolved or bound.resolved < 0 then return false end
    if bound.day == floor(hour / units) then return true end
    return hour % units == 0 and bound.stamp and bound.stamp >= 0
        and bound.stamp == hour - units and bound.day == floor(bound.stamp / units)
        and bound.economic_day == bound.day
end

local function intelligence(frame)
    local clock = frame.clock
    local countries, tags, factions, capitals, presences = {}, {}, {}, {}, {}
    local enemies, allies, neighbours = keyed(frame.attacking, frame.defending), keyed(frame.allies), keyed(frame.neighbours)
    local spies, foreign, camps, orders = {}, {}, {}, {}
    local profiles, positions, placement_errors = {}, {}, {}
    local order_error
    for _, row in ipairs(frame.profiles) do profiles[row.tag] = row end
    local home = clock.tag
    local function get_tag(name)
        if not tags[name] then
            tags[name] = make_tag(name, countries[name])
            if not countries[name] then tags[name].GetCountry = constant(nil, "countries", name) end
        end
        return tags[name]
    end
    for _, row in ipairs(frame.countries) do
        countries[row.tag] = { facts = row }
    end
    for _, camp in ipairs(frame.leaders) do
        for _, leader in ipairs(camp.members) do
            countries[leader.tag] = countries[leader.tag] or { facts = leader }
        end
    end
    local actor = countries[home]
    if not actor then diagnose("intelligence.actor", absent("countries"), home) return {} end
    local actor_tag = get_tag(home)
    local null_leader = make_tag("---", { facts = { tag = "---", alignment = { x = 0, y = 0 } } })
    local function faction(name)
        if not factions[name] then
            local leader = name == "" and null_leader or nil
            for _, row in ipairs(frame.leaders) do
                if row.faction == name then
                    if row.member_count == 0 then leader = null_leader
                    elseif #row.members == 1 then leader = get_tag(row.members[1].tag) end
                end
            end
            factions[name] = { GetTag = constant(name), GetFactionLeader = constant(leader, "faction." .. name .. ".leader") }
        end
        return factions[name]
    end
    for _, row in ipairs(frame.leaders) do camps[#camps + 1] = faction(row.faction) end
    for _, row in ipairs(frame.countries) do
        local country, tag = countries[row.tag], get_tag(row.tag)
        local camp = row.factions[1]
        local seat = row.continents[1]
        if seat then capitals[seat] = capitals[seat] or { GetKey = constant(seat) } end
        if row.capital_count == 0 and not seat and #row.controllers == 0 then
            country.GetCapitalLocation = constant({
                GetContinent = function() return nil end,
                GetController = constant(get_tag("---"))
            })
        elseif row.capital_count and row.capital_count ~= 1 then
            country.GetCapitalLocation = constant(nil, "capital_region.cardinality", row.tag)
        else
            country.GetCapitalLocation = constant({
                GetContinent = constant(#row.continents == 1 and capitals[seat] or nil, "capital.continent", row.tag),
                GetController = constant(#row.controllers == 1 and get_tag(row.controllers[1]) or nil, "capital.controller", row.tag)
            })
        end
        country.GetCountryTag = constant(tag)
        country.Exists = constant(row.owned > 0)
        if #row.factions > 1 then
            country.HasFaction = constant(nil, "in_faction.cardinality", row.tag)
            country.GetFaction = country.HasFaction
        else
            country.HasFaction = constant(camp ~= nil)
            country.GetFaction = constant(faction(camp or ""))
        end
        country.IsGovernmentInExile = constant(row.exile)
        local profile = profiles[row.tag]
        country.IsMajor = function()
            if required(profile, "country.definition", row.tag).major then return true end
            if row.industry[1] then return floor(row.industry[1]) > 100 end
            local bound = row.industry_bound[1]
            if current_industry_bound(bound, clock.hour, frame.units_per_day)
                and frame.revolt_ic[1] and frame.revolt_ic[1] <= 0 then
                if bound.resolved <= 100 then return false end
                if frame.revolt_ic[1] == 0 then return true end
            end
            error(absent("daily.base_ic_known/base_ic", row.tag), 0)
        end
        country.GetSurrenderLevel = function() return intelligence_surrender(row) end
        local party_info = ruling_party(row)
        country.GetRulingIdeology = function()
            return ideology(required(party_info.ideology, "ruling_ideology.source_key", row.tag),
                required(party_info.group, "ruling_ideology.group", row.tag))
        end
        country.AccessIdeologyPopularity = constant({
            GetValue = function(_, party)
                local key = party:GetKey()
                if key == null_party.ideology then return fixed(0) end
                local figures = required(party_info.popularity, "political_values.popularity", row.tag)
                if #figures ~= 1 then error(absent("political_values.popularity", row.tag), 0) end
                local popularity = figures[1]
                local value = tonumber(popularity[key])
                if value == nil then
                    local keys = {}
                    for member in pairs(popularity) do keys[#keys + 1] = tostring(member) end
                    table.sort(keys)
                    error(absent("political_values.popularity." .. key .. " source=values.popularity" ..
                        " type=" .. type(popularity[key]) .. " keys=" .. table.concat(keys, ","), row.tag), 0)
                end
                return fixed(value)
            end
        })
        if row.tag == home then
            presences[tag], placement_errors[tag] = presence(frame.home_priority, frame.home_weights, home)
        elseif row.owned > 0 then
            presences[tag], placement_errors[tag] = presence(row.priority, row.weights, row.tag)
            if not row.position or row.position < 0 or positions[row.position] then
                order_error = order_error or absent("spy_placement.home_position", row.tag)
            else
                positions[row.position] = true
                foreign[#foreign + 1] = country
            end
            if row.incoming_level > 0 then
                if not profile then
                    diagnose("intelligence.inbound", absent("country.definition.actor_class", row.tag), home)
                    return {}
                end
                if profile.kind == "country" then
                    local inbound, reason = presence(row.incoming_priority, row.incoming_weights, row.tag)
                    country.GetSpyPresence = constant(inbound, reason and "incoming." .. reason, row.tag)
                    spies[#spies + 1] = tag
                end
            end
        end
    end
    if not presences[actor_tag] then
        diagnose("intelligence.home", absent("spy_placement.home_" .. placement_errors[actor_tag]), home)
        return {}
    end
    table.sort(foreign, function(left, right) return left.facts.position < right.facts.position end)
    if not order_error then
        table.sort(spies, function(left, right)
            return countries[tostring(left)].facts.position < countries[tostring(right)].facts.position
        end)
    end
    actor.GetNationalUnity = function()
        if not frame.unity or frame.unity < 0 then error(absent("political_values.national_unity"), 0) end
        return fixed(frame.unity)
    end
    actor.IsAtWar = constant(frame.war)
    actor.GetSpyPresence = function(_, target)
        if not presences[target] then
            error(absent("spy_placement.foreign_by_tag." .. (placement_errors[target] or "presence"), tostring(target)), 0)
        end
        return presences[target]
    end
    actor.GetSpyingOnUs = function() return iterator(spies) end
    actor.GetRelation = function(_, target) return { HasWar = constant(enemies[tostring(target)] == true) } end
    actor.IsNonExileNeighbour = function(_, target)
        return neighbours[tostring(target)] == true and not target:GetCountry():IsGovernmentInExile()
    end
    actor.CalculateIsAllied = function(_, target)
        local other = target:GetCountry()
        return allies[tostring(target)] == true or (actor:HasFaction() and actor:GetFaction() == other:GetFaction())
    end
    local ai = {}
    function ai:GetCountryAlignmentDistance(left, right)
        return distance(left.facts.alignment, right.facts.alignment, left.facts.tag, right.facts.tag)
    end
    function ai:Post(command)
        local target = command.target
        local current = presences[target]
        if command.actor ~= actor_tag or not current then return end
        local previous = command.mission and current:GetMissionPriority(command.mission) or current:GetPriority()
        local delta = (command.value - previous) % 4
        if delta == 0 then return end
        local key = tostring(target)
        orders[key] = orders[key] or script.list()
        local steps = orders[key]
        local forward = delta ~= 3
        local action
        if command.mission then
            action = forward and "cycle_spy_mission" or "reverse_spy_mission"
        elseif target == actor_tag then
            action = forward and "cycle_home_priority" or "reverse_home_priority"
        else
            action = forward and "cycle_target_priority" or "reverse_target_priority"
        end
        for index = 1, (delta == 2 and 2 or 1) do
            steps[#steps + 1] = { action = action, mission = command.mission }
        end
    end
    local api = {
        math = random_math(worker_seed(clock, 2)),
        CSpyPresence = { MAX_SPY_PRIORITY = 3, MAX_SPY_LEVEL = 10 },
        CCurrentGameState = {
            GetAIRand = constant(frame.draw),
            GetCurrentDate = constant(calendar(frame)),
            GetPlayer = constant(get_tag(frame.player)),
            GetFactions = function() return iterator(camps) end,
            GetCountries = function()
                if order_error then error(order_error, 0) end
                return iterator(foreign)
            end
        },
        CChangeSpyMission = function(source, target, mission, value)
            return { actor = source, target = target, mission = mission, value = value }
        end,
        CChangeSpyPriority = function(source, target, value)
            return { actor = source, target = target, value = value }
        end
    }
    local abroad = ManageSpiesAbroad
    api.ManageSpiesAbroad = function()
        if order_error then error(order_error, 0) end
        local cursor = 0
        local function advance()
            cursor = cursor + 1
            return foreign[cursor]
        end
        local get_countries = api.CCurrentGameState.GetCountries
        repeat
            local start = cursor
            api.CCurrentGameState.GetCountries = function()
                api.CCurrentGameState.GetCountries = get_countries
                return advance
            end
            local ok, reason = pcall(abroad)
            api.CCurrentGameState.GetCountries = get_countries
            if ok then return end
            local target = foreign[cursor]
            if cursor <= start or not target or not is_missing(reason)
                or reason.target ~= target.facts.tag then error(reason, 0) end
            orders[reason.target] = nil
            diagnose("intelligence.target", reason, home)
        until cursor == #foreign
    end
    return with_api("intelligence", api, function()
        IntelligenceMinister_Tick({ GetCountryTag = constant(actor_tag), GetOwnerAI = constant(ai) })
        return orders
    end, orders, home)
end

local function unity_day(frame)
    local function fp15(value)
        return truncate(value * 32768 / 1000)
    end
    local unity = math.floor(frame.current * 1000 + 0.5)
    local impacts = frame.convoy + frame.allies + frame.bombing
    local modifiers = frame.spy + math.floor(frame.events * 1000 + 0.5)
    local daily = truncate((fp15(impacts) + math.max(fp15(modifiers), -32768)) / 30)
    if (unity < 49000 and daily < 0) or (unity > 51000 and daily > 0) then
        local distance = math.abs(50 - truncate(unity / 1000))
        daily = truncate(daily / math.max(1, math.floor(math.sqrt(distance))))
    end
    local delta = math.floor(daily * 1000 / 32768)
    return math.max(1000, math.min(100000, unity + truncate(delta * (1000 + frame.effect) / 1000)))
end

return {
    government_unity_day = unity_day,
    government_politics_task = politics_task,
    government_intelligence_draw = intelligence_draw,
    government_start_laws = start_laws,
    government_laws = laws,
    government_cabinet_window = cabinet_window,
    government_cabinet_index = cabinet_index,
    government_cabinet = cabinet,
    government_sovereignty = sovereignty,
    government_border_tags = border_tags,
    government_mobilization_probe = mobilization_probe,
    government_mobilization_advance = mobilization_advance,
    government_mobilization_estimate = mobilization_estimate,
    government_mobilization = mobilization,
    government_intelligence = intelligence
}
