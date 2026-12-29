#!lua binary64
local function register(api)
    local required = api.required

    local function rulingGroup(row)
        local groups = required(row.groups, "ruling_ideology.groups", row.tag)
        if #groups == 0 and row.no_ruling_party == 1 then return "" end
        return required(groups[1], "ruling_ideology.group", row.tag)
    end

    local function expect(value, field, owner, peer)
        if not value then error(api.missing(field, owner, peer), 0) end
        return value
    end

    local function attempt(scope, subject, target, run, ...)
        local ok, result = pcall(run, ...)
        if not ok then api.diagnose(scope, result, subject, target) end
        return ok, result
    end

    local function safely(scope, subject, target, run)
        local ok, result = attempt(scope, subject, target, run)
        if ok then return result end
        return script.list()
    end

    local function bind(bindings, run)
        local saved = {}
        for key, value in pairs(bindings) do
            saved[key] = _G[key]
            _G[key] = value
        end
        local ok, result = pcall(run)
        for key in pairs(bindings) do _G[key] = saved[key] end
        if not ok then error(result, 0) end
        return result
    end

    local function product(left, right)
        return (left % 65536 * right + math.floor(left / 65536) * (right % 65536) * 65536) % 4294967296
    end

    local function warSources(frame)
        local sources = script.list()
        if Utils.HasCountryAIFunction(frame.tag, "ForeignMinister_ProposeWar") then
            local provinces = {
                GER = { 5191, 2613, 1482 },
                ITA = { 2613 },
                JAP = { 5825, 6394, 6236, 6142, 6507, 5868, 6467, 7417, 5862 },
                SOV = { 1409, 1964, 2250, 2135, 2021, 1790, 1616, 1524, 1255, 1128, 894, 604, 2018 }
            }
            local ids = provinces[frame.tag] or script.list()
            local camp = frame.factions and frame.factions[1]
            local dated = frame.year and frame.month
            local transports = frame.tag == "GER"
            if dated then
                local month = frame.month - 1
                if frame.tag == "GER" then
                    transports = camp == "axis" and frame.war == 1 and frame.year <= 1940 and month >= 2 and month <= 8
                    if camp ~= "axis" or (frame.war == 0 and frame.year < 1941) then ids = script.list() end
                elseif frame.tag == "ITA" and (camp ~= "axis" or month < 2 or month > 9) then
                    ids = script.list()
                elseif frame.tag == "JAP" and (frame.year < 1941 or (frame.year == 1941 and month < 10)) then
                    ids = script.list()
                elseif frame.tag == "SOV" and (camp ~= "comintern" or frame.war == 1) then
                    ids = script.list()
                end
            end
            local surveys = script.list()
            if dated and #ids > 3 then
                local first, last = ids[1], ids[1]
                for _, number in ipairs(ids) do
                    first, last = math.min(first, number), math.max(last, number)
                end
                surveys[1] = { first = first, last = last, ids = ids }
                ids = script.list()
            end
            local usesThreat = frame.tag == "USA" or frame.tag == "ENG"
            local pressureBlocs = {}
            if frame.tag == "ENG" and (not dated or (camp == "allies" and frame.war == 0 and frame.year < 1941)) then
                pressureBlocs.axis, pressureBlocs.comintern = true, true
            elseif frame.tag == "JAP" then
                pressureBlocs.cominterm = true
            end
            sources[1] = {
                provinces = ids, surveys = surveys, transports = transports,
                home_pressure = frame.tag == "GER" and (not dated or (camp == "axis" and frame.war == 1 and frame.year <= 1940)),
                pressure_blocs = pressureBlocs,
                adjacent = usesThreat and (not dated or (camp == "allies" and frame.war == 0)),
                neighbours = not usesThreat
            }
        end
        return sources
    end

    local function ministerFor(frame, ai, state, actor, player)
        state.GetPlayer = function() return player end
        state.IsPlayer = function(tag) return tag == player end
        state.GetCurrentDate = function()
            return {
                GetYear = function() return frame.year end,
                GetMonthOfYear = function() return frame.month - 1 end,
                GetDayOfMonth = function() return frame.day - 1 end,
                GetTotalDays = function() return math.floor(frame.hour / frame.units_per_day) end
            }
        end
        return {
            GetOwnerAI = function() return ai end,
            GetCountryTag = function() return actor end,
            GetCountry = function() return actor:GetCountry() end
        }
    end

    local function pressureFront(frame)
        local result = script.list()
        local holders = {}
        for _, group in ipairs(required(frame.occupiers, "occupiers")) do
            for _, tag in ipairs(group) do holders[tag] = true end
        end
        if required(frame.held_core, "held_core") ~= 1 or next(holders) then result[1] = holders end
        return result
    end

    local function pressureValue(frame)
        local capitals = required(frame.capitals, "capital_region")
        expect(#capitals == 1, "capital_region.count")
        local capital = capitals[1]
        local heldCapital = required(capital.held, "capital.controller")
        local penalty = (required(frame.displaced, "capital_lost") or heldCapital == 0) and 100 or 0
        local areas = required(capital.areas, "capital.areas")
        if #areas == 0 then return 1000 + penalty end
        expect(#areas == 1, "capital.areas.count")
        local survey = areas[1]
        if #survey == 0 then return penalty end
        expect(#survey == 1, "capital.front.count")
        local held, total = 0, 0
        for _, province in ipairs(survey[1]) do
            local weight = math.floor(required(province.manpower, "core.manpower")) + 1
            if required(province.near, "core.near") == 1 then
                weight = weight + math.floor(required(province.fort, "core.land_fort") / 1000)
            else
                weight = math.floor(weight / 5)
            end
            weight = math.max(1, weight)
            total = total + weight
            if required(province.held, "core.controller") == 1 then held = held + weight end
        end
        return 1000 - math.floor(held * 1000 / math.max(1, total)) + penalty
    end

    local function desperation(row, atWar, strict)
        if not atWar then return api.fixed(0) end
        local pressure = row.pressure and row.pressure[1]
        if pressure and pressure >= 0 then return api.fixed(pressure / 1000) end
        local lost = row.desperation_check and row.desperation_check[1]
        if lost ~= nil then return api.fixed(lost and 0.1 or 0) end
        if strict then error(api.missing("desperation.pressure", row.tag or row.sender), 0) end
        return { Get = function() return nil end }
    end

    local function warStatus(frame, war)
        local function months(units)
            local days, year = math.floor(units / frame.units_per_day), 0
            for _, length in ipairs(frame.month_lengths) do year = year + length end
            local current = days % year
            for index, length in ipairs(frame.month_lengths) do
                if current < length then return math.floor(days / year) * #frame.month_lengths + index end
                current = current - length
            end
        end
        return {
            IsLimited = function() return war.limited end,
            GetCurrentRunningTimeInMonths = function()
                if war.start < 0 then return 0 end
                return months(frame.hour) - months(war.start)
            end
        }
    end

    local function capital(row, continents)
        local key = required(row.continents and row.continents[1], "capital.continent", row.tag or row.recipient)
        if not continents[key] then continents[key] = { GetTag = function() return key end } end
        return { GetContinent = function() return continents[key] end }
    end

    local function byName(groups)
        local found = {}
        for _, group in ipairs(groups) do
            for _, value in ipairs(group) do found[value] = true end
        end
        return found
    end

    local function warPlans(frame, propose, data)
        local adjacent = byName(frame.adjacent or (frame.frontiers and frame.frontiers[1]) or {})
        local navy = frame.navy and frame.navy[1] or frame
        local continents = {}
        local ai, state, faction = api.factionApi(frame)
        local countries, tags, controllers, positions = {}, {}, {}, {}
        for _, seat in ipairs(frame.registry) do positions[seat.tag] = seat.position end
        local function lookup(name) return required(tags[name], "country", name) end
        local includes = api.contains
        local function countryOf(row)
            local country = { row = row }
            local tag = api.tagFor(row.tag, country)
            tags[row.tag] = tag
            tag.IsValid = function() return row.tag ~= "" end
            tag.IsReal = function() return row.tag ~= "REB" end
            if row.positions[1] then country.x, country.y = row.positions[1].x, row.positions[1].y end
            country.GetCountryTag = function() return tag end
            country.Exists = function() return row.owned > 0 end
            country.IsMajor = function() return row.major end
            country.IsGovernmentInExile = function() return row.exiled end
            country.IsAtWar = function() return #row.attackers + #row.defenders > 0 end
            country.HasFaction = function()
                expect(row.known == 1, "faction_known", row.tag)
                return #row.factions > 0
            end
            country.GetFaction = function()
                expect(row.known == 1, "faction_known", row.tag)
                return faction(row.factions[1])
            end
            country.GetFlags = function()
                return { IsFlagSet = function(self, key) return required(row.flags[key], key, row.tag) == 1 end }
            end
            country.GetRulingIdeology = function() return api.ideology(rulingGroup(row)) end
            country.GetSurrenderLevel = function() return api.surrenderLevel(row) end
            country.CalcDesperation = function()
                return desperation(row, country:IsAtWar(), row.tag ~= frame.tag)
            end
            country.GetCapitalLocation = function() return capital(row, continents) end
            country.GetDiplomacy = function()
                local statuses = {}
                for _, other in ipairs(countries) do
                    if other ~= country and (api.fighting(row, other.row.tag)
                        or (row.tag == frame.tag and other:Exists() and other.row.threats[1] and other.row.threats[1] > 0)) then
                        statuses[#statuses + 1] = country:GetRelation(other:GetCountryTag())
                    end
                end
                return api.iterator(statuses)
            end
            country.GetMaxNeutralityForWarWith = function(self, other)
                local target = other:GetCountry().row
                local own = required(target.threats[1], "felt_milli", row.tag, target.tag)
                local ceiling = math.max(own, required(target.reverse_threats[1], "felt_milli", target.tag, row.tag), 0)
                if country:GetCapitalLocation():GetContinent() ~= other:GetCountry():GetCapitalLocation():GetContinent()
                    and not adjacent[target.tag] then
                    ceiling = ceiling - defines.diplomacy.NEUT_INCREASE_DIFF_CONTINENT * 1000
                end
                assert(country:GetFaction():GetTag() == "allies")
                return api.fixed(math.max(0, ceiling) / 1000)
            end
            country.GetRelation = function(self, other)
                return {
                    GetTarget = function() return other end,
                    HasWar = function() return api.fighting(row, other.name) end,
                    GetWar = function()
                        for _, side in ipairs({row.attacks, row.defences}) do
                            for _, war in ipairs(side) do
                                if includes(war.opponents, other.name) then return warStatus(frame, war) end
                            end
                        end
                        error(api.missing("war.opponents", row.tag, other.name), 0)
                    end,
                    HasNap = function() return includes(row.pacts, other.name) end,
                    HasEmbargo = function()
                        return includes(row.embargoes, other.name) or includes(other:GetCountry().row.embargoes, row.tag)
                    end,
                    GetThreat = function()
                        assert(row.tag == frame.tag)
                        return api.fixed(required(other:GetCountry().row.threats[1], "felt_milli", row.tag, other.name) / 1000)
                    end
                }
            end
            return country
        end
        for _, row in ipairs(frame.countries) do countries[#countries + 1] = countryOf(row) end
        local knownFactions = {}
        state.GetFaction = function(name) return faction(knownFactions[name] and name or nil) end
        for _, camp in ipairs(frame.camps) do
            knownFactions[camp.faction] = true
            if #camp.heads == 1 then faction(camp.faction).leader = lookup(camp.heads[1].tag) end
        end
        for _, province in ipairs(frame.provinces) do
            if #province.holders == 1 and #province.holders[1] == 1 then
                controllers[province.id] = lookup(province.holders[1][1])
            end
        end
        for _, survey in ipairs(frame.surveys or {}) do
            local wanted, observed = {}, {}
            for _, number in ipairs(survey.ids) do wanted[number] = true end
            for _, district in ipairs(survey.districts) do
                local number = district.id
                if wanted[number] then
                    if observed[number] then
                        controllers[number] = nil
                    elseif #district.holders == 1 then
                        controllers[number] = lookup(district.holders[1])
                    end
                    observed[number] = true
                end
            end
        end
        local actor = lookup(frame.tag)
        local country = actor:GetCountry()
        local neighbours = {}
        local present = {}
        for _, group in ipairs(frame.neighbours or (frame.crossings and frame.crossings[1]) or {}) do
            for _, name in ipairs(group) do
                if name ~= frame.tag and not present[name] then
                    present[name] = true
                    neighbours[#neighbours + 1] = lookup(name)
                end
            end
        end
        local function earlier(left, right)
            return required(positions[left.row.tag], "registry.position", left.row.tag) < required(positions[right.row.tag], "registry.position", right.row.tag)
        end
        table.sort(countries, earlier)
        table.sort(neighbours, function(left, right) return earlier(left:GetCountry(), right:GetCountry()) end)
        country.GetControllerNeighbours = function() return api.iterator(neighbours) end
        country.IsNonExileNeighbour = function(self, other) return present[other.name] == true and not other:GetCountry():IsGovernmentInExile() end
        state.GetCountries = function() return api.iterator(countries) end
        state.GetProvince = function(number)
            return { GetController = function() return required(controllers[number], "province.controller", nil, number) end }
        end
        local plans = script.list()
        local pending = {}
        local function prepare(target, weight, limited)
            local other = required(target:GetCountry(), "country", target.name)
            if not other:Exists() or other.row.overlords[1] == frame.tag
                or (country:HasFaction() and country:GetFaction() == other:GetFaction()) then return end
            local plan = pending[target.name]
            if plan then
                plan.weight = weight
            else
                plan = { tag = target.name, weight = weight, decision = "", limited = limited }
                pending[target.name] = plan
                plans[#plans + 1] = plan
            end
        end
        local strategy = {
            IsPreparingWar = function()
                if #plans > 0 then return true end
                for _, name in ipairs(frame.targets) do
                    local target = tags[name] and tags[name]:GetCountry()
                    if target and (target:Exists() or target:IsGovernmentInExile())
                        and target.row.overlords[1] ~= frame.tag
                        and not (country:HasFaction() and country:GetFaction() == target:GetFaction()) then
                        return true
                    end
                end
                return false
            end,
            PrepareWar = function(self, target, weight) prepare(target, weight, false) end,
            PrepareLimitedWar = function(self, target, weight) prepare(target, weight, true) end
        }
        country.GetStrategy = function() return strategy end
        local counts, units = {}, {}
        for _, name in ipairs(navy.ships or {}) do counts[name] = (counts[name] or 0) + 1 end
        for _, name in ipairs(navy.ship_types or {}) do
            local key = name
            units[#units + 1] = {
                GetKey = function() return { GetString = function() return key end } end,
                GetIndex = function() return key end
            }
        end
        ai.GetDeployedSubUnitCounts = function()
            expect(#units > 0 and navy.ships, "navy.ship_types")
            return { GetAt = function(self, key) return counts[key] or 0 end }
        end
        local minister = ministerFor(frame, ai, state, actor, lookup(frame.player))
        data.minister, data.ministerAI, data.ministerTag = minister, ai, actor
        data.ministerCountry, data.humanTag, data.Strategy = country, state.GetPlayer(), strategy
        data.Faction = country:GetFaction()
        data.Desperation = desperation(country.row, country:IsAtWar(),
            frame.tag == "GER" and data.FactionName == "axis" and frame.year <= 1940):Get()
        return bind({
            CCurrentGameState = state, CCountryDataBase = { GetTag = lookup },
            CSubUnitDataBase = { GetSubUnitList = function() return api.iterator(units) end }
        }, function()
            propose(data)
            return plans
        end)
    end

    local function ministerTurn(clock)
        local turn = { call = false, access = false, plans = script.list(), peace = false, influence = false, align = false }
        turn.major = clock.major == true
        local report = clock.reports and clock.reports[1]
        local frame = report or clock
        local field
        if type(frame.year) ~= "number" then field = "year"
        elseif type(frame.month) ~= "number" then field = "month"
        elseif type(frame.day) ~= "number" then field = "day"
        elseif not frame.player then field = "player"
        elseif not (report or clock.factions) then field = "factions"
        elseif not clock.position then field = "registry.position"
        elseif not clock.seed then field = "seed"
        elseif not clock.hour then field = "hour"
        elseif not clock.units_per_day or clock.units_per_day <= 0 then field = "units_per_day" end
        if field then
            api.diagnose("foreign.turn", api.missing(field), clock.tag)
            return turn
        end
        turn.today = math.floor(clock.hour / clock.units_per_day)
        if clock.leadership_status == "complete" and clock.net_milli and clock.net_milli > 0 then
            turn.net_milli = clock.net_milli
        end
        local seed = product(clock.seed, 2654435761) + clock.hour % 4294967296 * 40503
            + math.floor(clock.hour / 4294967296) + product(clock.position + 1, 2246822519) + 3 * 0x9E3779B9
        math.randomseed(seed % 4294967296)
        local ai, state, faction = api.factionApi(frame)
        local row = clock
        if report then
            for _, peer in ipairs(report.countries) do
                if peer.tag == clock.tag then row = peer break end
            end
        end
        local country = {
            IsAtWar = function() return row.war == 1 or (row.attackers and api.atWar(row)) or false end,
            IsMajor = function() return row.major end,
            HasFaction = function() return #row.factions > 0 end,
            GetFaction = function() return faction(row.factions[1]) end,
            GetStrategy = function() return frame.targets end
        }
        country.CalcDesperation = function() return desperation(row, country:IsAtWar()) end
        local minister = ministerFor(frame, ai, state, api.tagFor(clock.tag, country), api.tagFor(frame.player))
        minister.ExecuteDiploDecisions = function() return clock.decisions end
        local utils = Utils
        local function hook(tag, name)
            local original = utils.HasCountryAIFunction(tag, name)
            if not original or name ~= "ForeignMinister_ProposeWar" then return original end
            return function(data)
                if report then
                    turn.plans = safely("foreign.war." .. clock.tag, clock.tag, nil, function() return warPlans(report, original, data) end)
                else
                    api.diagnose("foreign.war." .. clock.tag, api.missing("reports"), clock.tag)
                end
            end
        end
        return bind({
            CCurrentGameState = state,
            Utils = setmetatable({ HasCountryAIFunction = hook }, { __index = utils }),
            ForeignMinister_CallAlly = function() turn.call = country:IsAtWar() end,
            ForeignMinister_MilitaryAccess = function() turn.access = country:IsAtWar() end,
            ForeignMinister_HandlePeace = function() turn.peace = true end,
            ForeignMinister_Influence = function()
                if not turn.net_milli then
                    api.diagnose("foreign.influence", api.missing("leadership.net_milli", clock.tag), clock.tag)
                    return
                end
                turn.influence = true
            end,
            ForeignMinister_Alignment = function() turn.align = not country:HasFaction() end
        }, function()
            ForeignMinister_Tick(minister)
            return turn
        end)
    end

    local function byPosition(left, right)
        return left.registration[1] < right.registration[1]
    end

    local function align(frame)
        return safely("foreign.alignment", frame.tag, nil, function()
            local orders = script.list()
            local choices = {}
            local ai, state, faction = api.factionApi(frame)
            for _, camp in ipairs(frame.camps) do
                local leader = camp.heads[1]
                if #camp.heads == 1 then
                    local coords = leader.positions[1]
                    faction(camp.faction).leader = api.tagFor(leader.tag, { tag = leader.tag,
                        x = coords and coords.x, y = coords and coords.y,
                        IsAtWar = function() return leader.war == 1 end
                    })
                    choices[leader.tag] = leader
                end
            end
            local actor = { tag = frame.tag,
                x = frame.x, y = frame.y,
                IsAtWar = function() return frame.war == 1 end,
                IsMajor = function() return frame.major end,
                HasFaction = function() return #frame.factions > 0 end,
                GetFaction = function() return faction(frame.factions[1]) end,
                GetStrategy = function() return frame.targets end,
                CalcDesperation = function() return desperation(frame, frame.war == 1) end,
                GetRulingIdeology = function() return api.ideology(frame.group) end
            }
            local tag = api.tagFor(frame.tag, actor)
            local function alignment(source, target)
                assert(source == tag)
                if target.name == "---" then
                    return { SetValue = function() end, IsSelectable = function() return false end }
                end
                local choice = required(choices[target.name], "alignment.leader.position", target.name)
                return {
                    peer = target.name, enabled = true,
                    SetValue = function(self, value) self.enabled = value end,
                    IsSelectable = function(self)
                        if self.enabled then return choice.start end
                        return choice.stop == 1
                    end
                }
            end
            ai.PostAction = function(self, action)
                if action:IsSelectable() then
                    orders[#orders + 1] = { peer = action.peer, kind = action.enabled and "start_align" or "stop_align" }
                end
            end
            local minister = ministerFor(frame, ai, state, tag, api.tagFor(frame.player))
            return bind({
                CCurrentGameState = state,
                CInfluenceAllianceLeader = alignment
            }, function()
                Fill_ForeignMinisterData(minister, false)
                ForeignMinister_Alignment()
                return orders
            end)
        end)
    end

    local function summon(frame)
        if not frame.selectable then return false end
        local ok, posted = attempt("foreign.call_ally", frame.sender, frame.recipient, function()
            local ai, state, faction = api.factionApi(frame)
            local frontier = frame.frontier and frame.frontier[1] or frame
            local actorCountry, allyCountry, enemyCountry = {}, {}, {}
            local actor = api.tagFor(frame.sender, actorCountry)
            local ally = api.tagFor(frame.recipient, allyCountry)
            local enemy = api.tagFor(frame.target, enemyCountry)
            local tags = { [actor.name] = actor, [ally.name] = ally, [enemy.name] = enemy }
            local function lookup(name)
                if not tags[name] then tags[name] = api.tagFor(name) end
                return tags[name]
            end
            enemy.IsValid = function() return enemy.name ~= "" end
            enemyCountry.IsNonExileNeighbour = function(self, other)
                assert(other == ally)
                return frontier.borders_ally == 1
            end
            allyCountry.IsPuppet = function() return #frame.overlords > 0 end
            allyCountry.GetOverlord = function() return frame.overlords[1] and lookup(frame.overlords[1]) end
            allyCountry.GetFaction = function() return faction(frame.recipient_factions[1]) end
            allyCountry.HasFaction = function() return #frame.recipient_factions > 0 end
            allyCountry.GetActingCapitalLocation = function() return capital(frame, {}) end
            allyCountry.IsNonExileNeighbour = function(self, other)
                assert(other.name == "SOV")
                return frontier.borders_sov == 1
            end
            allyCountry.GetRelation = function(self, other)
                assert(other == enemy)
                return { HasWar = function() return frame.fighting == 1 end }
            end
            actorCountry.GetStrategy = function() return frame.targets end
            actorCountry.IsMajor = function() return frame.major end
            actorCountry.IsAtWar = function() return true end
            actorCountry.GetFaction = function() return faction(frame.sender_factions[1]) end
            actorCountry.HasFaction = function() return #frame.sender_factions > 0 end
            actorCountry.CalcDesperation = function() return desperation(frame, true) end
            actorCountry.GetAllies = function()
                local shared = actorCountry:HasFaction() and actorCountry:GetFaction() == allyCountry:GetFaction()
                return api.iterator((shared or frame.allied == 1) and {ally} or {})
            end
            actorCountry.GetVassals = function()
                return api.iterator(allyCountry:GetOverlord() == actor and {ally} or {})
            end
            actorCountry.GetDiplomacy = function()
                return api.iterator({{
                    GetTarget = function() return enemy end,
                    HasWar = function() return true end,
                    GetWar = function() return warStatus(frame, frame) end
                }})
            end
            local selected = false
            local function action(source, peer, target)
                assert(source == actor and peer == ally and target == enemy)
                return {
                    SetValue = function(self, value) self.limited = value end,
                    IsSelectable = function(self) return self.limited and frame.selectable end
                }
            end
            ai.PostAction = function(self, command) selected = command:IsSelectable() end
            state.GetProvince = function(number)
                local occupation = frame.occupation and frame.occupation[1] or frame
                local camps = required(occupation["control_" .. number][1][1], "province.controller", nil, number)
                return { GetController = function()
                    return api.tagFor(camps.tag, { GetFaction = function()
                        expect(camps.known == 1, "faction_known", camps.tag)
                        return faction(camps.factions[1])
                    end })
                end }
            end
            local minister = ministerFor(frame, ai, state, actor, lookup(frame.player))
            return bind({
                CCurrentGameState = state, CCountryDataBase = { GetTag = lookup }, CCallAllyAction = action
            }, function()
                Fill_ForeignMinisterData(minister, false)
                actorCountry.CalcDesperation = function() return desperation(frame, true, true) end
                ForeignMinister_CallAlly()
                return selected
            end)
        end)
        return ok and posted == true
    end

    local goodsByIndex, indexByGood = {}, {}
    for key in pairs(api.goodsKeys) do
        local code = assert(CGoodsPool["_" .. string.upper(key) .. "_"])
        goodsByIndex[code], indexByGood[key] = key, code
    end

    local function inactive(route)
        return route.settled == "inactive_convoy" or route.settled == "insufficient_stock"
    end

    local function tradeFlows(row)
        local incoming, outgoing = {}, {}
        local collected, repaid = 0, 0
        for _, route in ipairs(required(row.routes, "routes", row.tag)) do
            expect(route.active and (route.sender == row.tag or route.recipient == row.tag), "routes.active_pair", row.tag)
            local sender = route.sender == row.tag
            if route.settled == "settled" then
                local delivered = required(route.delivered, "route.delivered", row.tag)
                local received = required(delivered[sender and "trade_to" or "trade_from"], "delivered.received", row.tag)
                local paid = required(delivered[sender and "trade_from" or "trade_to"], "delivered.paid", row.tag)
                for key in pairs(api.goodsKeys) do
                    local field = key == "money" and "money_milli" or key
                    local credit, debit = required(received[field], field, row.tag), required(paid[field], field, row.tag)
                    expect(credit >= 0 and debit >= 0, field, row.tag)
                    incoming[key] = (incoming[key] or 0) + credit
                    outgoing[key] = (outgoing[key] or 0) + debit
                end
            else
                expect(route.settled == "unattempted" or inactive(route), "trade_terms.last_result", row.tag)
            end
        end
        for _, payment in ipairs(required(row.repayments, "repayments", row.tag)) do
            local from = required(payment.from_money, "payment.from_money", row.tag) > 0
            expect(from ~= (required(payment.to_money, "repayments.to_money", row.tag) > 0), "repayments.payer", row.tag)
            local amount = required(payment.amount, "payment.amount", row.tag)
            expect(amount > 0, "repayments.amount", row.tag)
            if (required(payment.sender, "payment.sender", row.tag) == row.tag) == from then
                repaid = repaid + amount
            else
                collected = collected + amount
            end
        end
        return incoming, outgoing, collected, repaid
    end

    local function rememberFloat(book, value)
        local rounded = api.single(value)
        book[value] = rounded
        return rounded
    end

    local function rememberDaily(book, value)
        local rounded = api.single(api.single(api.rounded(value * 1000)) / 1000)
        book[value] = rounded
        return rounded
    end

    local function floatBook()
        local daily = setmetatable({ [0] = 0 }, { __index = rememberDaily })
        return setmetatable({ [0] = 0, daily = daily }, { __index = rememberFloat })
    end

    local function convoyFlows(row)
        local imports, exports = {}, {}
        if required(row.convoy_count, "convoy_count", row.tag) > 0 then
            expect(#required(row.deliveries, "convoys.routes", row.tag) == row.convoy_count and required(row.delivery_day, "convoys.last_day", row.tag) >= 0, "convoys.daily", row.tag)
            for _, delivery in ipairs(row.deliveries) do
                expect(delivery.last_day == row.delivery_day, "convoys.last_day", row.tag)
                if delivery.status == "settled" then
                    local source, destination = delivery.source_pool_kind, delivery.destination_pool_kind
                    expect((source == "nation" or source == "local") and (destination == "nation" or destination == "local"), "convoys.pool_kind", row.tag)
                    local daily = required(delivery.daily, "convoys.daily", row.tag)
                    local posting = daily.posting
                    local inbound, outbound = destination == "nation", source == "nation"
                    if posting ~= nil then
                        expect(type(posting) == "table" and type(posting.inbound) == "boolean"
                            and type(posting.outbound) == "boolean" and type(posting.milli) == "table", "convoys.posting", row.tag)
                        inbound, outbound = posting.inbound, posting.outbound
                    end
                    for key in pairs(api.goodsKeys) do
                        local amount = required(daily[key], key, row.tag)
                        expect(amount >= 0, key, row.tag)
                        if posting then
                            local raw = posting.milli[key]
                            if raw == nil and amount == 0 then raw = 0 end
                            expect(type(raw) == "number" and raw >= 0 and raw == math.floor(raw), key, row.tag)
                            amount = raw / 1000
                        end
                        if outbound then exports[key] = (exports[key] or 0) + amount end
                        if inbound then imports[key] = (imports[key] or 0) + amount end
                    end
                else
                    expect(delivery.status == "same_pool_noop", "convoys.status", row.tag)
                end
            end
        end
        return imports, exports
    end

    local function oilLedger(row)
        row.repayments = {}
        row.convoy_count = row.delivery_day < 0 and 0 or #row.deliveries
        local incoming, outgoing = tradeFlows(row)
        local imports, exports = convoyFlows(row)
        local function toMilli(amount)
            return api.rounded(amount * 1000)
        end
        local function net(good)
            local made = required(row.output[good], "home." .. good, row.tag)
            local received = (imports[good] or 0) + (row.tribute_received[good] or 0)
            local sent = (exports[good] or 0) - (row.tribute_sent[good] or 0)
            return toMilli(made) + toMilli(received) - toMilli(sent) + (incoming[good] or 0) - (outgoing[good] or 0)
        end
        local rate = 100 + toMilli(row.efficiency)
        local oil = toMilli(row.crude_oil)
        local energy = toMilli(row.energy)
        local spare = energy - row.ic * 2000
        local paid, converted = 0, 0
        if rate > 0 and spare > 0 then
            local difference = energy + net("energy") - 2 * (oil + net("crude_oil"))
            if difference > 0 then
                local wanted = math.floor(difference * 1000 / (1000 + rate * 2))
                local capacity = math.max(row.ic * 50, 1000)
                local cost = math.max(math.floor(1000000 / rate), 1000)
                paid = math.min(math.floor(capacity * cost / 1000), wanted, spare)
                converted = math.floor(paid * rate / 1000)
                if converted <= 0 then paid = 0 end
            end
        end
        return {
            ready = true, energy_used = paid / 1000, conversion = converted / 1000,
            home = row.output.crude_oil, convoyed_in = imports.crude_oil or 0,
            traded_for = (incoming.crude_oil or 0) / 1000, vassal_transfer = row.tribute_received.crude_oil or 0
        }
    end

    local function resources(row, rate, floats)
        floats = floats or floatBook()
        local daily = floats.daily
        local readings = {}
        local capacity, output = required(row.capacity, "capacity", row.tag), required(row.output, "output", row.tag)
        local cash = math.modf(required(row.base_ic, "base_ic", row.tag) * api.rounded(required(rate, "rate", row.tag) * 1000) *
            (1000 + api.rounded(required(row.money_modifier, "money_modifier", row.tag) * 1000)) / 1000) / 1000
        if required(row.ic, "ic", row.tag) == 0 then cash = 0 end
        local opening = row.settlement_state == "uninitialized"
        local needs = required(capacity.ordinary, "capacity.ordinary", row.tag)
        local outlay = {
            metal = needs.metal, energy = needs.energy, rare_materials = needs.rare_materials,
            supplies = row.used_supplies, fuel = row.used_fuel, crude_oil = opening and 0 or row.refined
        }
        local modifiers = api.single(required(capacity.tech, "capacity.tech", row.tag)) + api.single(required(capacity.global, "capacity.global", row.tag))
        local industrial = api.single(row.base_ic * modifiers + row.base_ic)
        local credits, debits, collected, repaid = tradeFlows(row)
        local imports, exports = convoyFlows(row)
        local requirements = { metal = industrial, energy = 2 * industrial, rare_materials = industrial / 2 }
        local balances = required(row.pool, "pool", row.tag)
        for key, index in pairs(indexByGood) do
            local home = key == "money" and cash or required(output[key], key, row.tag)
            if opening and (key == "fuel" or key == "supplies") then home = 0 end
            local spent = key == "money" and 0 or required(outlay[key], key, row.tag)
            local stock = required(balances[key], key, row.tag)
            if home < 0 and key ~= "money" then error(api.missing("output." .. key, row.tag), 0) end
            if spent < 0 or stock < 0 then error(api.missing((spent < 0 and "outlay." or "pool.") .. key, row.tag), 0) end
            local extra = key == "money" and row.money_remainder or (row.remainders and row.remainders[key])
            if extra then
                expect(extra >= 0 and extra < 10, "trade_remainders_milli", row.tag)
                stock = stock + extra / 1000
            end
            local incoming, outgoing = (credits[key] or 0) / 1000, (debits[key] or 0) / 1000
            local convoyed = imports[key] or 0
            local income = home + incoming + (row.tribute_received and row.tribute_received[key] or 0)
            spent = spent - (row.tribute_sent and row.tribute_sent[key] or 0)
            if row.conversion then
                if key == "energy" then spent = spent + (row.conversion.energy_used or 0) end
                if key == "crude_oil" then income = income + (row.conversion.conversion or 0) end
            end
            if key == "money" then
                income = income + collected / 1000
                spent = spent - repaid / 1000
            end
            if key ~= "fuel" and key ~= "supplies" then income = income + convoyed end
            spent = spent + outgoing + (exports[key] or 0)
            readings[index] = {
                income = daily[income], home = daily[home],
                balance = daily[income - spent], convoyed = daily[convoyed],
                expense = math.max(daily[spent], requirements[key] or 0),
                pool = daily[stock], imports = floats[incoming], exports = floats[outgoing]
            }
        end
        return readings
    end


    local function resourceValues()
        return {
            GetResourceValues = function(self, country, index)
                local values = country.readings[index]
                self.vDailyExpense = values.expense
                self.vDailyIncome = values.income
                self.vDailyBalance = values.balance
                self.vDailyHome = values.home
                self.vPool = values.pool
                self.vConvoyedIn = values.convoyed
            end
        }
    end

    local function attachLedger(country, name, ledgers, rate)
        local function read()
            if not country.readings then
                country.readings = resources(required(ledgers[name], "ledgers", name), required(rate, "ic_to_money", name))
            end
            return country.readings
        end
        country.GetPool = function()
            return { Get = function(self, index) return api.fixed(read()[index].pool) end }
        end
        country.GetDailyBalance = function(self, index) return api.fixed(read()[index].balance) end
    end

    local function neutralityBounds(row, today)
        local report = row.neutrality_report
        if not report or not today or report.day ~= today or not row.neutrality or row.neutrality < 0
            or report.base ~= math.floor(row.neutrality * 1000) then return end
        local lower, upper = report.minimum, report.maximum
        if lower and upper and lower >= 0 and upper <= math.min(100000, report.base) and lower <= upper then
            return lower, upper
        end
    end

    local function neutralityReader(roster)
        local names, exclusions, blocs, cached = {}, {}, {}, {}
        local function exclude(tag, other)
            if not exclusions[tag] then exclusions[tag] = {} end
            exclusions[tag][other] = true
        end
        for _, row in ipairs(roster) do
            if row.tag ~= "REB" and row.owned > 0 then names[#names + 1] = row.tag end
            exclude(row.tag, row.tag)
            for _, ally in ipairs(row.alliances) do exclude(row.tag, ally) end
            for _, master in ipairs(row.overlords) do
                exclude(row.tag, master)
                exclude(master, row.tag)
            end
            local bloc = row.factions[1]
            if bloc then
                if not blocs[bloc] then blocs[bloc] = {} end
                blocs[bloc][row.tag] = true
            end
        end
        return function(row)
            if cached[row.tag] then return cached[row.tag] end
            local ignored, friends = exclusions[row.tag] or {}, blocs[row.factions[1]]
            local values, greatest = required(row.felt, "felt_milli", row.tag), 0
            for _, name in ipairs(names) do
                if not ignored[name] and not (friends and friends[name]) then
                    local threat = values[name]
                    if not threat or threat < 0 then error(api.missing("felt_milli", row.tag, name), 0) end
                    if threat > greatest then greatest = threat end
                end
            end
            local result = api.effective({ tag = row.tag, neutrality = row.neutrality, threats = {greatest} })
            cached[row.tag] = result
            return result
        end
    end

    local function guaranteeBudget(frame)
        if not frame.influence or frame.influence < defines.diplomacy.GUARANTEE_INFLUENCE_COST
            or not frame.neutrality or frame.neutrality < 0 then return false end
        local limit = api.rounded(defines.diplomacy.GUARANTEE_NEUTRALITY_LIMIT * 1000)
        local lower, upper = neutralityBounds(frame, frame.today)
        if lower then
            if upper <= limit then return true end
            if lower > limit then return false end
            if frame.neutrality_report.selected then
                api.diagnose("foreign.guarantee", api.missing("effective_neutrality.ambiguous", frame.tag), frame.tag)
                return false
            end
        end
        local threshold = math.floor(frame.neutrality * 1000) - limit
        if threshold <= 0 then return true end
        for _, threat in pairs(frame.felt) do
            if threat >= threshold then return true end
        end
        return false
    end

    local function proposalSources(frame)
        local needs = {
            felt = {}, reverse_threat = {}, protection = {},
            candidates = {}, access = {}, alliance = {}, offer_access = {}, revoke_access = {}, revoke_debt = {}, debt = {},
            embargo_on = {}, embargo_off = {}, dissolve_alliance = {}, guarantee = {}, pacts = {},
            lease = {}, invitation = {}, start_influence = {}, stop_influence = {}, can_align = {},
            inward_friendliness = {}, inward_antagonism = {}, outward_friendliness = {}, outward_antagonism = {}
        }
        local neighbours, borders = byName(frame.neighbours), byName(frame.borders)
        local reverse, seats, links = {}, {}, {}
        for _, province in ipairs(frame.approaches[1] or {}) do
            for _, controller in ipairs(province.controllers) do
                for _, owner in ipairs(province.owners) do
                    if controller ~= owner then reverse[controller] = true end
                end
            end
        end
        for _, seat in ipairs(frame.registry) do
            local positions = seats[seat.tag] or script.list()
            positions[#positions + 1] = seat.position
            seats[seat.tag] = positions
        end
        for kind, names in pairs(frame.links) do
            local linked = {}
            for _, name in ipairs(names) do linked[name] = true end
            links[kind] = linked
        end
        local influenced, campNeighbours = byName(frame.influenced), byName(frame.camp_borders)
        local function channels(views)
            local byTag = {}
            for _, view in ipairs(views) do
                local channel = byTag[view.tag]
                if not channel then
                    channel = { statuses = script.list(), distances = script.list() }
                    byTag[view.tag] = channel
                end
                if view.distance and view.distance[1] then channel.distances[#channel.distances + 1] = view.distance[1] end
                if view.relation[1] then
                    channel.statuses[#channel.statuses + 1] = {
                        relation = view.relation[1], distance = view.distance and view.distance[1],
                        friendliness = view.friendliness[1], antagonism = view.antagonism[1],
                        protectionism = view.protectionism
                    }
                end
            end
            return byTag
        end
        local inward, outward = channels(frame.inward), channels(frame.outward)
        local function reading(view, points, ratings)
            if view and #view.statuses > 0 then return view end
            if not points or not points[1] then return view end
            view = view or { statuses = script.list(), distances = script.list() }
            local protection = script.list()
            protection[1] = ratings.protectionism
            view.statuses[1] = {
                relation = points[1] / 1000, friendliness = ratings.friendliness,
                antagonism = ratings.antagonism, protectionism = protection
            }
            return view
        end
        local function requireWeights(direction, name, status)
            if not status then return end
            if status.friendliness == nil then needs[direction .. "_friendliness"][name] = true end
            if status.antagonism == nil then needs[direction .. "_antagonism"][name] = true end
        end
        local home, owned
        if frame.peace then
            for _, row in ipairs(frame.roster) do
                if row.tag == frame.tag then
                    if row.sites and #row.sites == 1 then home = row.sites[1] end
                    owned = row.owned
                    break
                end
            end
        end
        local canGuarantee = frame.peace and guaranteeBudget(frame)
        local rankProtection = false
        local camp = frame.factions[1]
        local leaders, ledgers = {}, {}
        for _, bloc in ipairs(frame.camps) do
            for _, head in ipairs(bloc.heads) do leaders[head.tag] = true end
        end
        local function project(row)
            local name = row.tag
            if name == frame.tag or name == "REB" or row.owned == 0 or not row.active or row.known ~= 1 then return end
            local access = frame.access == 1 and (neighbours[name] or (frame.tag == "GER" and name == "SWE"))
            if not (frame.peace or frame.influencing or access) then return end
            row.registration = seats[name]
            if not row.registration or #row.registration ~= 1 then return end
            needs.candidates[name] = true
            for kind, linked in pairs(links) do row[kind] = linked[name] and 1 or 0 end
            row.camp_neighbour = campNeighbours[name] and 1 or 0
            row.enemy = api.fighting(frame.wars, name) and 1 or 0
            row.peer_neighbour = reverse[name] and 1 or 0
            row.influenced = influenced[name] and 1 or 0
            row.available = row.available == 1
            row.giving, row.receiving = row.giving == 1, row.receiving == 1
            local incoming = reading(inward[name], row.incoming_milli, row.incoming_ratings)
            local outgoing = reading(outward[name], row.outgoing_milli, row.outgoing_ratings)
            row.inward = incoming and incoming.statuses or script.list()
            row.outward = outgoing and outgoing.statuses or script.list()
            row.distances = incoming and incoming.distances or script.list()
            if access then needs.access[name] = true end
            if frame.influencing then
                if influenced[name] then needs.stop_influence[name] = true end
                if not row.exiled and #row.overlords == 0 and row.available and #row.factions == 0 and row.enemy == 0 then
                    needs.can_align[name] = true
                    if not influenced[name] then needs.start_influence[name] = true end
                end
            end
            if not frame.peace then return end
            if home and row.sites and #row.sites == 1 then
                local distance = api.capitalDistance(home, row.sites[1])
                if distance then
                    row.distances[1] = distance
                    for _, status in ipairs(row.inward) do status.distance = distance end
                end
            end
            local first = row.outward[1]
            if row.allied == 1 then
                if incoming and outgoing then needs.dissolve_alliance[name] = true end
                if not camp then requireWeights("outward", name, first) end
            end
            if not row.available then return end
            if frame.major and camp and #row.factions == 0 then needs.invitation[name] = true end
            if frame.major and not camp and row.allied == 0 and first and first.relation >= 1 then
                needs.alliance[name] = true
                if #row.factions == 0 and row.overlords[1] ~= frame.tag and row.distances[1] then
                    requireWeights("inward", name, row.inward[1])
                end
            end
            if borders[name] and not row.exiled and row.passage == 0 and api.atWar(row.wars) then
                needs.offer_access[name] = true
            end
            if row.reverse_passage == 1 and incoming and outgoing then needs.revoke_access[name] = true end
            if row.nap == 0 and row.allied == 0 and camp ~= row.factions[1] then
                for _, status in ipairs(row.inward) do
                    if status.distance and status.distance >= 0 then
                        needs.pacts[name] = true
                        requireWeights("inward", name, status)
                    end
                end
                if needs.pacts[name] then requireWeights("inward", name, row.inward[1]) end
            end
            if canGuarantee and first and row.guaranteeing == 0 and row.guaranteed == 0 and row.enemy == 0
                and not row.exiled and not (camp and row.factions[1]) and row.distances[1] then
                if not first.protectionism[1] and owned then
                    if owned <= 9 or not neighbours[name] or math.floor(row.owned * 1000 / owned) >= 1320 then
                        first.protectionism[1] = 0
                    else
                        rankProtection = true
                    end
                end
                needs.guarantee[name] = true
                requireWeights("outward", name, first)
            end
            if not row.giving and not row.receiving then needs.lease[name] = true end
            if row.own_debt == 0 and row.peer_debt == 0 then
                needs.debt[name] = true
            else
                needs.revoke_debt[name] = true
            end
            if camp and camp == row.factions[1] then
                local requester = row.own_debt == 0 and row.peer_debt == 1 and row or frame
                if api.atWar(requester.wars) then ledgers[frame.tag], ledgers[name] = true, true end
            end
            if row.embargo == 1 then
                needs.embargo_off[name] = true
            elseif incoming and outgoing then
                needs.embargo_on[name] = true
            end
        end
        local opinions = script.list()
        for _, row in ipairs(frame.roster) do
            project(row)
            row.sites = nil
            row.incoming_milli, row.outgoing_milli = nil, nil
            row.incoming_ratings, row.outgoing_ratings = nil, nil
            local name = row.tag
            if needs.pacts[name] or needs.guarantee[name] or needs.inward_friendliness[name] or needs.inward_antagonism[name]
                or needs.outward_friendliness[name] or needs.outward_antagonism[name] then
                opinions[#opinions + 1] = {
                    tag = name, registration = row.registration,
                    ally = row.allied == 1 and not camp,
                    alliance = needs.alliance[name] == true and #row.factions == 0 and row.overlords[1] ~= frame.tag,
                    inward_friendliness = needs.inward_friendliness[name] == true,
                    inward_antagonism = needs.inward_antagonism[name] == true,
                    outward_friendliness = needs.outward_friendliness[name] == true,
                    outward_antagonism = needs.outward_antagonism[name] == true
                }
            end
            if needs.access[name] or needs.can_align[name] or needs.alliance[name] or needs.invitation[name]
                or needs.guarantee[name] or needs.revoke_debt[name] then
                needs.felt[name] = true
            elseif row.inward and row.inward[1] then
                needs.reverse_threat[name] = true
            end
        end
        local protections = 0
        if rankProtection then
            for _, row in ipairs(frame.roster) do
                if neighbours[row.tag] and row.tag ~= frame.tag and math.floor(row.owned * 1000 / owned) < 1320 then
                    needs.protection[row.tag] = true
                    protections = protections + 1
                end
            end
        end
        table.sort(opinions, byPosition)
        return {
            needs = needs, roster = frame.roster, leaders = leaders, camps = frame.camps, protections = protections,
            neutrality_report = frame.neutrality_report,
            neighbours = neighbours, borders = borders, ledgers = ledgers, opinions = opinions,
            invitations = next(needs.invitation) ~= nil
        }
    end

    local function opinionPlan(frame)
        local checks, inward, outward = {}, script.list(), script.list()
        for _, reading in ipairs(frame.readings) do
            local request = reading.request
            reading.request = nil
            checks[request.tag] = reading
            if (request.alliance or reading.pact == 1)
                and ((request.inward_friendliness and reading.inward_friendliness == 0)
                    or (request.inward_antagonism and reading.inward_antagonism == 0)) then
                inward[#inward + 1] = request.tag
            end
            if (request.ally or reading.guarantee == 1)
                and ((request.outward_friendliness and reading.outward_friendliness == 0)
                    or (request.outward_antagonism and reading.outward_antagonism == 0)) then
                outward[#outward + 1] = request.tag
            end
        end
        return { checks = checks, inward = inward, outward = outward }
    end

    local function applyOpinions(roster, opinions)
        for tag, checks in pairs(opinions.checks) do
            local row = roster[tag]
            for field, value in pairs(checks) do row[field] = value end
        end
        local function refresh(direction)
            for _, result in ipairs(opinions[direction]) do
                local statuses = roster[result.tag][direction]
                if #statuses == 1 and #result.readings == 1 then
                    local status, reading = statuses[1], result.readings[1]
                    if status.friendliness == nil then status.friendliness = reading.friendliness[1] end
                    if status.antagonism == nil then status.antagonism = reading.antagonism[1] end
                end
            end
        end
        refresh("inward")
        refresh("outward")
    end

    local function hydrate(frame, row, base)
        for key, value in pairs(base) do row[key] = value end
        local function weights(status, direction)
            local friendliness, antagonism = status.friendliness, status.antagonism
            if friendliness == nil and row[direction .. "_friendliness"] == 1 then friendliness = 0 end
            if antagonism == nil and row[direction .. "_antagonism"] == 1 then antagonism = 0 end
            status.friendliness, status.antagonism = friendliness, antagonism
            if friendliness and antagonism then
                return {{ friendliness = friendliness, antagonism = antagonism, protectionism = status.protectionism }}
            end
            return {}
        end
        if row.threat_reports then row.felt = row.threat_reports[1] end
        local threat = row.felt and row.felt[frame.tag] or (row.reverse_threats and row.reverse_threats[1])
        local pacts = {}
        for _, status in ipairs(row.inward) do
            status.weights = weights(status, "inward")
            status.threat_milli = threat
            if row.pact == 1 and status.distance and status.distance >= 0 and status.weights[1] then
                pacts[#pacts + 1] = status
            end
        end
        row.pacts = pacts
        for _, status in ipairs(row.outward) do
            status.weights = weights(status, "outward")
            status.threat_milli = frame.felt[row.tag]
        end
    end

    local function truncate(value)
        if value < 0 then return math.ceil(value) end
        return math.floor(value)
    end

    local function protectionCap(governments)
        if not governments or #governments ~= 1 or #governments[1] ~= 1 then return end
        local accepted = governments[1][1]
        local quotient = api.single(1 / math.max(1, #accepted))
        local share = math.floor(api.single(api.single(quotient + 0.0005) * 1000))
        local military, capital, diplomacy = 0, 0, 0
        for _, group in ipairs(accepted) do
            local across, above = group.across, group.above
            local weight = share * group.weight
            local force = truncate(above / 2)
            if above > 0 then
                force = force + truncate(across < 0 and 330 * (above - across) / 1000 or (above + across) / 2)
            end
            local wealth = across < 0 and -across or (above < 0 and truncate((across + above) / 2) or 0)
            local policy = (200 - math.abs(truncate(across / 1000))) * 500 - truncate(above / 2)
            military = military + truncate(force * weight / 1000)
            capital = capital + truncate(wealth * weight / 1000)
            diplomacy = diplomacy + truncate(policy * weight / 1000)
        end
        local total = math.max(1000, military + capital + diplomacy)
        return military * 5 < total * 2 and diplomacy * 5 >= total * 2 and 12 or 6
    end

    local function rankProtection(frame, ordered)
        local projection = frame.projection
        if not projection or not projection.protections or projection.protections == 0 then return end
        local regiments = math.max(1, required(projection.army[1], "protection.regiments", frame.tag))
        local unresolved, ranked = projection.protections, {}
        for _, row in ipairs(ordered) do
            local facts = row.protection and row.protection[1]
            if facts then
                local area = math.floor(row.owned * 1000 / frame.owned)
                local army = math.floor(facts.regiments * 1000 / regiments)
                local weight
                if math.floor((area + army) / 2) >= 660 then
                    weight = 0
                    elseif facts.usable == 0 or facts.usable == 1 then
                        weight = 25 * facts.usable + (area <= 200 and 25 or 0)
                        if weight > 0 and row.owned == 1 then weight = weight + 10 end
                end
                if weight then
                    unresolved = unresolved - 1
                    local status = row.outward[1]
                    if weight == 0 then
                        if status and #status.protectionism == 0 then status.protectionism[1] = 0 end
                    else
                        ranked[#ranked + 1] = { row = row, weight = weight }
                    end
                end
            end
        end
        table.sort(ranked, function(left, right)
            if left.weight == right.weight then return byPosition(left.row, right.row) end
            return left.weight > right.weight
        end)
        local cap = protectionCap(projection.governments)
        for rank, record in ipairs(ranked) do
            local status = record.row.outward[1]
            if status and #status.protectionism == 0 then
                if rank + unresolved <= (cap or 6) then
                    status.protectionism[1] = record.weight
                elseif rank > (cap or 12) then
                    status.protectionism[1] = 0
                end
            end
        end
    end

    local function proposalFrame(frame)
        if frame.invite_reports and frame.invite_reports[1] then
            local report = frame.invite_reports[1]
            frame.profiles, frame.dates = report.profiles, report.dates
        end
        local ai, state, faction = api.factionApi(frame)
        local orders, tags, candidates, allies = script.list(), {}, {}, {}
        local ideologies, continents = {}, {}
        local neighbours = frame.projection and frame.projection.neighbours or byName(frame.neighbours)
        local borders = frame.projection and frame.projection.borders or byName(frame.borders)
        local today = math.floor(frame.hour / frame.units_per_day)
        local readNeutrality
        local function effectiveNeutrality(row)
            local lower, upper = neutralityBounds(row, today)
            if lower and lower == upper then return lower end
            local report = row.neutrality_report
            if report and report.day == today then
                if not lower then error(api.missing("effective_neutrality.snapshot", row.tag), 0) end
                local field = report.selected and "effective_neutrality.ambiguous" or "felt_milli.most_threatening"
                error(api.missing(field, row.tag), 0)
            end
            if not readNeutrality then readNeutrality = neutralityReader(frame.roster) end
            return readNeutrality(row)
        end
        local actor, minister, best, highest
        local roster = {}
        for _, record in ipairs(frame.roster) do roster[record.tag] = record end
        if frame.opinions then applyOpinions(roster, frame.opinions) end
        local ledgers = {}
        for _, account in ipairs(frame.ledgers or {}) do ledgers[account.tag] = account end
        local function relation(source, target)
            local outward = source == actor
            local counterpart = (outward and target or source):GetCountry()
            local peer = counterpart and counterpart.row
            if (not outward and target ~= actor) or not peer then
                local own = source == actor and frame or roster[source.name]
                local other = target == actor and frame or roster[target.name]
                return {
                    GetTarget = function() return target end,
                    HasWar = function()
                        if own then return api.fighting(own.wars, target.name) end
                        return api.fighting(required(other, "wars", target.name).wars, source.name)
                    end,
                    HasEmbargo = function()
                        if own and own.embargoes then return api.contains(own.embargoes, target.name) end
                        return api.contains(required(other and other.embargoes, "embargoes", target.name), source.name)
                    end,
                    HasMilitaryAccess = function()
                        return api.contains(required(own and own.passages, "passages", source.name), target.name)
                    end
                }
            end
            local status = (outward and peer.outward or peer.inward)[1]
            return {
                GetTarget = function() return target end,
                GetValue = function() return api.fixed(required(status and status.relation, "standing.value", source.name, target.name)) end,
                GetThreat = function()
                    local felt = peer.felt
                    if outward then felt = frame.felt end
                    local threat = felt and felt[target.name]
                    if threat == nil and status then threat = status.threat_milli end
                    return api.fixed(required(threat, "felt_milli", source.name, target.name) / 1000)
                end,
                HasAlliance = function() return peer.allied == 1 end,
                HasMilitaryAccess = function() return (outward and peer.passage or peer.reverse_passage) == 1 end,
                HasNap = function() return peer.nap == 1 end,
                HasEmbargo = function() return peer.embargo == 1 end,
                IsBeingInfluenced = function() return not outward and peer.influenced == 1 end,
                IsGuaranting = function() return (outward and peer.guaranteeing or peer.guaranteed) == 1 end,
                IsGuaranteed = function() return (outward and peer.guaranteed or peer.guaranteeing) == 1 end,
                HasFriendlyAgreement = function()
                    return peer.allied == 1 or (outward and peer.passage or peer.reverse_passage) == 1 or peer.guaranteed == 1 or peer.guaranteeing == 1
                        or frame.overlords[1] == peer.tag or peer.overlords[1] == frame.tag
                end,
                AllowDebts = function() return (outward and peer.own_debt or peer.peer_debt) == 1 end,
                HasWar = function() return api.fighting(source:GetCountry().row.wars, target.name) end
            }
        end
        local function lookup(name)
            if not tags[name] then
                local tag
                tag = api.tagFor(name, {
                    GetRelation = function(self, other) return relation(tag, other) end,
                    Exists = function() return roster[name] ~= nil and roster[name].owned > 0 end,
                    IsGovernmentInExile = function() return required(roster[name], "country.exiled", name).exiled end
                })
                tags[name] = tag
            end
            return tags[name]
        end
        local function attach(row)
            local country = { row = row }
            local tag = api.tagFor(row.tag, country)
            tags[row.tag] = tag
            tag.IsReal = function() return row.tag ~= "REB" end
            tag.IsValid = function() return row.tag ~= "" end
            local function weight(other, field)
                local side = tag == actor and other:GetCountry().row.outward or row.inward
                local status = required(side[1], "standing", tag.name, other.name)
                local values = status.weights and status.weights[1] or status
                return required(values[field], field, tag.name, other.name)
            end
            local strategy = {
                IsPreparingWarWith = function(self, other)
                    local target = other:GetCountry()
                    return target and target:Exists() and not target:IsGovernmentInExile()
                        and not country:IsEnemy(other) and api.contains(row.targets, other.name) or false
                end,
                GetFriendliness = function(self, other) return weight(other, "friendliness") end,
                GetAntagonism = function(self, other) return weight(other, "antagonism") end,
                GetProtectionism = function(self, other)
                    return required(weight(other, "protectionism")[1], "protectionism", row.tag, other.name)
                end
            }
            if row.positions[1] then country.x, country.y = row.positions[1].x, row.positions[1].y end
            country.GetCountryTag = function() return tag end
            country.Exists = function() return row.owned > 0 end
            country.GetStrategy = function() return strategy end
            country.IsMajor = function() return row.major end
            country.IsGovernmentInExile = function() return row.exiled end
            country.IsAtWar = function() return api.atWar(row.wars) end
            country.CalcDesperation = function() return desperation(row, country:IsAtWar()) end
            country.HasFaction = function() return #row.factions > 0 end
            country.GetFaction = function() return faction(row.factions[1]) end
            country.GetOverlord = function() return row.overlords[1] and lookup(row.overlords[1]) end
            country.IsPuppet = function() return #row.overlords > 0 end
            country.GetActingCapitalLocation = function() return capital(row, continents) end
            country.GetCapitalLocation = country.GetActingCapitalLocation
            country.GetRelation = function(self, other) return relation(tag, other) end
            country.GetMaxIC = function() return required(row.industry[1], "daily.base_ic", row.tag) end
            attachLedger(country, row.tag, ledgers, frame.rates and frame.rates[1])
            country.GetRulingIdeology = function()
                local group = rulingGroup(row)
                if not ideologies[group] then ideologies[group] = api.ideology(group) end
                return ideologies[group]
            end
            country.GetEffectiveNeutrality = function() return api.fixed(effectiveNeutrality(row) / 1000) end
            country.IsNonExileNeighbour = function(self, other)
                if tag == actor then return borders[other.name] and not other:GetCountry():IsGovernmentInExile() or false end
                assert(other == actor)
                return row.peer_neighbour == 1
            end
            country.IsNeighbour = function(self, other) return neighbours[other.name] == true end
            country.HasNeighborInFaction = function(self, camp)
                assert(camp == actor:GetCountry():GetFaction())
                return row.camp_neighbour == 1
            end
            country.GetDiplomaticDistance = function() return api.fixed(required(row.distances[1], "diplomatic_distance", row.tag, frame.tag)) end
            country.GetCurrentAtWarWith = function()
                local enemies = {}
                for _, side in ipairs({row.wars.attackers, row.wars.defenders}) do
                    for _, name in ipairs(side) do enemies[#enemies + 1] = lookup(name) end
                end
                return api.iterator(enemies)
            end
            country.IsEnemy = function(self, other)
                return other ~= tag and (other.name == "REB" or api.fighting(row.wars, other.name))
            end
            country.IsFriend = function(self, other, withAccess)
                assert(not withAccess)
                local own, target = required(roster[row.tag], "roster", row.tag), required(roster[other.name], "roster", other.name)
                return tag == other or target.overlords[1] == row.tag or own.overlords[1] == other.name
                    or (own.overlords[1] ~= nil and own.overlords[1] == target.overlords[1])
                    or (own.factions[1] ~= nil and own.factions[1] == target.factions[1])
                    or api.contains(own.alliances, other.name)
                    or (not country:IsEnemy(other) and (api.contains(own.co_attackers, other.name)
                        or api.contains(own.co_defenders, other.name)))
            end
            country.GetNeighbours = function()
                local adjacent = {}
                if tag == actor then
                    for _, candidate in ipairs(candidates) do
                        if neighbours[candidate.row.tag] then adjacent[#adjacent + 1] = candidate:GetCountryTag() end
                    end
                else
                    for _, crossing in ipairs(row.access) do
                        for _, border in ipairs(crossing.borders) do
                            for _, enemy in ipairs(border) do
                                local major = enemy.major
                                adjacent[#adjacent + 1] = tags[enemy.tag] or api.tagFor(enemy.tag, {
                                    IsMajor = function() return major end
                                })
                            end
                        end
                    end
                end
                return api.iterator(adjacent)
            end
            return country
        end
        local country = attach(frame)
        actor = country:GetCountryTag()
        local ordered, alignments = {}, {}
        for _, names in ipairs(frame.alignments or {}) do
            for _, name in ipairs(names) do alignments[name] = (alignments[name] or 0) + 1 end
        end
        for _, row in ipairs(frame.candidates) do
            if frame.projection then hydrate(frame, row, roster[row.tag]) end
            if frame.alignments then row.can_align = alignments[row.tag] or 0 end
            if #row.registration == 1 then ordered[#ordered + 1] = row end
        end
        table.sort(ordered, byPosition)
        rankProtection(frame, ordered)
        for _, row in ipairs(ordered) do
            local candidate = attach(row)
            candidates[#candidates + 1] = candidate
            if row.allied == 1 then allies[#allies + 1] = candidate:GetCountryTag() end
        end
        if country:HasFaction() then
            for _, candidate in ipairs(candidates) do
                if candidate.row.allied ~= 1 and country:GetFaction() == candidate:GetFaction() then
                    allies[#allies + 1] = candidate:GetCountryTag()
                end
            end
        end
        for _, camp in ipairs(frame.camps) do
            if #camp.heads == 1 and tags[camp.heads[1].tag] then
                faction(camp.faction).leader = tags[camp.heads[1].tag]
            end
        end
        minister = ministerFor(frame, ai, state, actor, lookup(frame.player))
        country.HasDiplomatEnroute = function(self, other) return not other:GetCountry().row.available end
        country.HasActiveLendLeaseFrom = function(self, other) return other:GetCountry().row.receiving end
        country.IsGivingLendLeaseToTarget = function(self, other) return other:GetCountry().row.giving end
        country.GetDiplomacy = function()
            local statuses = {}
            for _, candidate in ipairs(candidates) do
                statuses[#statuses + 1] = relation(actor, candidate:GetCountryTag())
            end
            return api.iterator(statuses)
        end
        country.CalculateNumberOfActiveInfluences = function() return frame.active end
        country.GetDiplomaticInfluence = function() return api.fixed(frame.influence) end
        country.GetTotalLeadership = function()
            expect(frame.net_milli and frame.net_milli > 0, "leadership.net_milli", frame.tag)
            return api.fixed(frame.net_milli / 1000)
        end
        country.GetOfficerRatio = function() return api.fixed(required(frame.officers[1], "officer_ratio", frame.tag)) end
        state.GetCountries = function() return api.iterator(candidates) end
        state.GetProvince = function(number)
            if number == 812 then
                local access = frame.access_map and frame.access_map[1] or frame
                local holder = required(access.control_812[1][1], "province.controller", nil, 812)
                return { GetController = function()
                    return api.tagFor(holder.tag, { GetFaction = function()
                        expect(holder.known == 1, "faction_known", holder.tag)
                        return faction(holder.factions[1])
                    end })
                end }
            end
            local influence = frame.influence_map and frame.influence_map[1] or frame
            return { GetOwner = function() return lookup(required(influence["owner_" .. number][1][1], "province.owner", nil, number)) end }
        end
        ai.GetRelation = function(self, source, target) return relation(source, target) end
        ai.GetNumberOfOwnedProvinces = function(self, tag) return tag:GetCountry().row.owned end
        local function action(enabled, disabled)
            return function(source, target)
                local peer = source == actor and target or source
                local targetCountry = peer:GetCountry()
                local row = targetCountry and targetCountry.row
                return {
                    kind = enabled, peer = peer.name,
                    SetValue = function(self, value) self.kind = value and enabled or disabled end,
                    IsSelectable = function(self)
                        if not self.kind or not row then return false end
                        if self.kind == "revoke_access" then return target == actor and row.revoke_access == 1 end
                        if self.kind == "request_access" then return source == actor and #row.access == 1 and #row.inward == 1 end
                        if self.kind == "guarantee" then
                            local outward = row.outward[1]
                            local weights = outward and outward.weights[1]
                            return row.guarantee == 1 and weights and weights.protectionism and #weights.protectionism == 1
                        end
                        if self.kind == "invite_faction" then return #row.invitation == 1 end
                        if self.kind == "non_aggression" then return #row.pacts == 1 end
                        if self.kind == "request_lend_lease" then return #row.lease == 1 end
                        if self.kind == "align" then
                            return target == country:GetFaction():GetFactionLeader() and row.can_align == 1
                        end
                        return row[self.kind] == 1
                    end
                }
            end
        end
        local function post(command)
            if command:IsSelectable() then orders[#orders + 1] = { peer = command.peer, kind = command.kind } end
        end
        ai.PostAction = function(self, command) post(command) end
        minister.Propose = function(self, command, points)
            points = api.single(points)
            if command:IsSelectable() and (not best or points > highest) then best, highest = command, points end
        end
        local function invite(self, source, target)
            local peer = target:GetCountry().row
            local terms = peer.invitation[1]
            return api.evaluate("invite_faction", {
                sender = frame.tag, recipient = peer.tag, observer = frame.tag,
                faction = frame.factions[1], sender_group = terms.sender_group,
                recipient_group = terms.recipient_group, profiles = frame.profiles,
                leader = frame.wars, joiner = peer.wars, dates = frame.dates,
                ic = terms.ic, neutrality = terms.neutrality, effective_milli = effectiveNeutrality(peer)
            })
        end
        local function lease(self, source, target)
            local peer = target:GetCountry().row
            return api.evaluate("request_lend_lease", {
                sender = frame.tag, recipient = peer.tag, player = frame.player == frame.tag and 1 or 0,
                sender_ic = peer.lease[1].sender_ic, recipient_ic = peer.lease[1].recipient_ic,
                sender_factions = frame.factions, recipient_factions = peer.factions,
                recipient_positions = peer.lease[1].positions, camps = frame.camps,
                attackers = frame.attackers, defenders = frame.defenders, enemy = peer.enemy
            })
        end
        return bind({
            CCurrentGameState = state, CCountryDataBase = { GetTag = lookup },
            CInfluenceAllianceLeader = action("align"), CInfluenceNation = action("start_influence", "stop_influence"),
            CMilitaryAccessAction = action("request_access", "revoke_access"), COfferMilitaryAccessAction = action("offer_access"),
            CFactionAction = action("invite_faction", "invite_faction"), CAllianceAction = action("alliance", "dissolve_alliance"),
            CGuaranteeAction = action("guarantee"), CNapAction = action("non_aggression"),
            CRequestLendLeaseAction = action("request_lend_lease"), CDebtAction = action("debt", "revoke_debt"),
            CEmbargoAction = action("embargo_on", "embargo_off"),
            CResourceValues = resourceValues,
            DiploScore_InviteToFaction = invite, DiploScore_RequestLendLease = lease
        }, function()
            Fill_ForeignMinisterData(minister, false)
            if frame.access == 1 then attempt("foreign.access", frame.tag, nil, ForeignMinister_MilitaryAccess) end
            if frame.peace then
                country.GetAllies = function() return api.iterator({}) end
                for _, candidate in ipairs(candidates) do
                    state.GetCountries = function() return api.iterator({candidate}) end
                    attempt("foreign.peace." .. candidate.row.tag, frame.tag, candidate.row.tag, ForeignMinister_HandlePeace)
                end
                state.GetCountries = function() return api.iterator({}) end
                for _, ally in ipairs(allies) do
                    country.GetAllies = function() return api.iterator({ally}) end
                    attempt("foreign.ally." .. ally.name, frame.tag, ally.name, ForeignMinister_HandlePeace)
                end
            elseif frame.influencing and frame.net_milli and frame.net_milli > 0
                and frame.influence >= 0 and frame.officers[1] and frame.officers[1] >= 0 then
                attempt("foreign.influence", frame.tag, nil, ForeignMinister_Influence)
            end
            if best and highest > 50 then post(best) end
            return orders
        end)
    end

    local function propose(frame)
        return safely("foreign.proposal", frame.tag, nil, function() return proposalFrame(frame) end)
    end

    local function tradeCountry(facts, rate, faction, floats)
        local row = required(facts.account, "facts.account")
        local readings
        if not facts.ordinary then readings = resources(row, rate, floats) end
        local country = { facts = facts, readings = readings }
        local values = facts.ordinary
        if values then
            country.ordinary = {
                MONEY = values.MONEY, METAL = values.METAL, ENERGY = values.ENERGY,
                RARE_MATERIALS = values.RARE_MATERIALS, CRUDE_OIL = values.CRUDE_OIL,
                SUPPLIES = values.SUPPLIES, FUEL = values.FUEL
            }
        end
        country.tag = api.tagFor(row.tag, country)
        country.tag.IsReal = function() return row.tag ~= "REB" end
        country.tag.IsValid = function() return row.tag ~= "" end
        country.GetCountryTag = function() return country.tag end
        country.GetMaxIC = function() return row.base_ic end
        country.GetTotalIC = function() return row.ic end
        country.GetTechnologyStatus = function()
            return { GetIcModifier = function() return api.fixed(row.capacity.tech) end }
        end
        country.GetGlobalModifier = function()
            return { GetValue = function() return api.fixed(row.capacity.global) end }
        end
        country.GetTradedAwaySansAlliedSupply = function()
            return { GetFloat = function(self, index) return readings[index].exports end }
        end
        country.GetTradedForSansAlliedSupply = function()
            return { GetFloat = function(self, index) return readings[index].imports end }
        end
        country.GetFaction = function() return faction(required(row.factions, "factions", row.tag)[1]) end
        country.HasFaction = function() return #required(row.factions, "factions", row.tag) > 0 end
        country.GetRulingIdeology = function() return api.ideology(required(row.group, "group", row.tag)) end
        country.GetActingCapitalLocation = function() return { GetContinent = function() return required(row.continents and row.continents[1], "capital.continent", row.tag) end } end
        country.Exists = function() return row.owned > 0 end
        country.IsPuppet = function() return #row.overlords > 0 end
        country.IsAtWar = function() return row.war == 1 end
        country.HasDiplomatEnroute = function(self, other) return not other:GetCountry().facts.selectable end
        country.GetTransports = function() return required(row.transports, "transports", row.tag) end
        country.NeedConvoyToTradeWith = function(self, other)
            local pair = facts.land ~= nil and facts or other:GetCountry().facts
            return not required(pair.land, "pair.land", row.tag)
        end
        country.IsNonExileNeighbour = function(self, other)
            if facts.land ~= nil then return required(facts.peer_neighbour, "facts.peer_neighbour", row.tag) == 1 end
            return required(other:GetCountry().facts.own_neighbour, "own_neighbour", row.tag) == 1
        end
        country.GetStrategy = function() return required(country.strategy, "trade.strategy", row.tag) end
        if row.positions and row.positions[1] then country.x, country.y = row.positions[1].x, row.positions[1].y end
        return country
    end

    local function emptyGoods()
        return { vMetal = 0, vEnergy = 0, vRareMaterials = 0, vCrudeOil = 0, vSupplies = 0, vFuel = 0, vMoney = 0 }
    end

    local function fixedMilli(value)
        local raised = api.single(api.single(value) + api.single(0.0005))
        return math.floor(api.single(raised * 1000))
    end

    local function amountMilli(record, side, key)
        local exact = record[side .. "_milli"]
        if exact and exact[key] ~= nil then return exact[key] end
        local terms = required(record[side], side)
        if key == "money" and terms.money_milli ~= nil then return terms.money_milli end
        local quantity = required(terms[key], key)
        expect(quantity >= 0, key)
        return api.rounded(quantity * 1000)
    end

    local function disabledGoods(account)
        local blocked = {}
        for _, record in ipairs(account.routes) do
            if inactive(record) then
                local other = record.sender == account.tag and record.recipient or record.sender
                local bans = blocked[other] or { from = {}, to = {} }
                blocked[other] = bans
                for key in pairs(api.goodsKeys) do
                    if key ~= "money" then
                        if amountMilli(record, "from", key) > 1 then bans.from[key] = true end
                        if amountMilli(record, "to", key) > 1 then bans.to[key] = true end
                    end
                end
            end
        end
        return blocked
    end

    local function tradeScore(ai, actor, other, command, from, to)
        return DiploScore_OfferTrade(ai, actor, other, other, command, from, to)
    end

    local function offer(ai, actor, other, rates, floats)
        local facts = other:GetCountry().facts
        local route = {
            GetFrom = function() return actor end,
            GetTo = function() return other end
        }
        local command = { enabled = true, peer = other.name }
        function command:SetTrading(quantity, index)
            self.key = assert(goodsByIndex[index])
            self.amount = math.abs(quantity)
            self.buy = quantity > 0
            self.cost = facts.free and 0 or math.floor(math.floor(rates[self.key] * self.amount / 1000) * facts.factor / 1000)
            self.valid = self.amount > 0 and self.amount <= 50000 and (self.cost > 0 or facts.free)
            self.selectable = self.valid and facts.selectable and (facts.land or
                ((self.buy or facts.free) and facts.sea) or (not self.buy and not facts.free and facts.reverse_sea))
            route.side, route.good, route.amount = self.buy and "to" or "from", self.key, self.amount
        end
        function command:GetRoute() return route end
        function command:IsValid() return self.valid end
        function command:IsSelectable() return self.selectable end
        function command:GetTrading(index, tag)
            assert(index == CGoodsPool._MONEY_ and tag == (self.buy and actor or other))
            return api.fixed(self.cost / 1000)
        end
        function command:GetAIAcceptance()
            if not self.selectable or (facts.bans and ai:AlreadyTradingDisabledResource(route)) then return 0 end
            local from, to = emptyGoods(), emptyGoods()
            local goods = self.buy and to or from
            local money = self.buy and from or to
            goods[api.goodsKeys[self.key]] = floats[self.amount / 1000]
            money.vMoney = floats[self.cost / 1000]
            if not self.buy then actor:GetCountry().strategy = facts.sellStrategy end
            local ok, points = attempt("trade.score." .. other.name, actor.name, other.name, tradeScore, ai, actor, other, self, from, to)
            if ok and type(points) == "number" then return api.rounded(points) end
            if ok then api.diagnose("trade.score." .. other.name, "non_numeric_score", actor.name, other.name) end
            return 0
        end
        return command
    end

    local function evaluateTrades(ai, owner, orders, hour)
        local routes = {}
        for index, row in ipairs(owner.facts.account.routes) do
            local from = row.sender == owner.tag.name and owner.tag or api.tagFor(row.sender)
            local to = row.recipient == owner.tag.name and owner.tag or api.tagFor(row.recipient)
            local record = row
            local function traded(side, code)
                return api.fixed(amountMilli(record, side, assert(goodsByIndex[code])) / 1000)
            end
            routes[index] = {
                index = index, record = record,
                IsInactive = function() return inactive(record) end,
                GetFrom = function() return from end,
                GetTo = function() return to end,
                GetTradedFromOf = function(self, code) return traded("from", code) end,
                GetTradedToOf = function(self, code) return traded("to", code) end
            }
        end
        owner.AIGetTradeRoutes = function() return api.iterator(routes) end
        ai.HasTradeGoneStale = function(self, route)
            local since = route.record.last_inactive
            return route:IsInactive() and since ~= nil and since >= 0 and since + 336 < required(hour, "hour")
        end
        local function cancel(actor, target)
            return {
                peer = target.name,
                SetRoute = function(self, route) self.route = route end,
                SetValue = function(self, value) self.enabled = value end,
                IsSelectable = function(self)
                    local row = self.route.record
                    return self.enabled == false and row.active and #row.created == 1
                        and ((row.sender == actor.name and row.recipient == target.name)
                        or (row.recipient == actor.name and row.sender == target.name))
                end
            }
        end
        local selected = {}
        ai.PostAction = function(self, command)
            if command:IsSelectable() then selected[command.route.index] = command.peer end
        end
        bind({ CTradeAction = cancel }, function() EvalutateExistingTrades(ai, owner.tag) end)
        for index, route in ipairs(routes) do
            if selected[index] then
                local record = route.record
                orders[#orders + 1] = {
                    peer = selected[index], sender = record.sender, created = record.created[1]
                }
            end
        end
    end

    local function proposeTrades(ai, state, faction, frame, owner, orders)
        local candidates = {}
        local peers, rates, floats = {}, {}, floatBook()
        for key in pairs(api.goodsKeys) do
            if key ~= "money" then rates[key] = api.rounded(defines.goods_cost[string.upper(key)] * 1000) end
        end
        local blocked = disabledGoods(owner.facts.account)
        local function add(facts)
            expect(#facts.registration == 1 and #facts.inward == 1 and #facts.outward == 1, "trade.channels")
            if not facts.selectable or not (facts.land or facts.sea or facts.reverse_sea) then return end
            local country = tradeCountry(facts, frame.rate, faction, floats)
            local inward, outward = facts.inward[1], facts.outward[1]
            facts.factor = 1000 - math.floor((api.rounded(inward.relation * 1000) + 200000) / 800)
            facts.bans = blocked[country.tag.name]
            facts.incoming, facts.outgoing = api.relation(inward), api.relation(outward)
            facts.incoming.AllowDebts = function() return facts.peer_debt == 1 end
            facts.outgoing.AllowDebts = function() return facts.own_debt == 1 end
            country.strategy = inward.weights[1] and api.strategy(inward.weights[1])
            facts.sellStrategy = outward.weights[1] and api.strategy(outward.weights[1])
            local spam = 0
            local timing = facts.outward[1].until_units
            if facts.account.tag == frame.player and timing[1] then
                spam = 10 * math.max(0, math.floor(timing[1] / 24) - math.floor(frame.hour / 24) + 24)
            end
            country.penalty = spam
            candidates[#candidates + 1] = country
            peers[country.tag.name] = facts
        end
        for _, peer in ipairs(frame.candidates) do
            attempt("trade.candidate." .. peer.account.tag, owner.tag.name, peer.account.tag, add, peer)
        end
        if #candidates == 0 then return end
        table.sort(candidates, function(left, right) return byPosition(left.facts, right.facts) end)
        state.GetCountries = function() return api.iterator(candidates) end
        ai.GetSpamPenalty = function(self, other) return other:GetCountry().penalty end
        ai.GetRelation = function(self, source, target)
            if source == owner.tag then return peers[target.name].outgoing end
            return peers[source.name].incoming
        end
        ai.CanTradeFreeResources = function(self, source, target)
            return (peers[source.name] or peers[target.name]).free
        end
        ai.AlreadyTradingDisabledResource = function(self, route)
            local bans = blocked[route:GetTo().name]
            return bans ~= nil and route.amount > 1 and bans[route.side][route.good] == true
        end
        ai.PostAction = function(self, action)
            if action:IsSelectable() and not ai:AlreadyTradingDisabledResource(action:GetRoute()) then
                local steps = math.max(1, math.floor((action.amount + 50) / 100))
                orders[#orders + 1] = {
                    peer = action.peer, good = action.key, place = 500 + (action.buy and steps or -steps),
                    amount_milli = action.amount, side = action:GetRoute().side .. "_milli"
                }
            end
        end
        local support, conversions = Support_Trade, {}
        local function resourcesFor(tag, country, selling)
            local key = selling and "selling" or "ordinary"
            if not country[key] then country[key] = support.Trade_GetResources(tag, country, selling) end
            return country[key]
        end
        bind({
            Support_Trade = setmetatable({ Trade_GetResources = resourcesFor }, { __index = support }),
            CCurrentGameState = state,
            CTradeAction = function(actor, other) return offer(ai, actor, other, rates, floats) end,
            CFixedPoint = function(value)
                local cached = conversions[value]
                if not cached then
                    cached = fixedMilli(value)
                    conversions[value] = cached
                end
                return cached
            end
        }, function() ProposeTrades(ai, owner.tag) end)
    end

    local function prepareTradeCandidates(frame)
        local prepared, floats = script.list(), floatBook()
        local _, state, faction = api.factionApi(frame)
        local neighbours, held, adjacent = {}, {}, {}
        for _, tag in ipairs(frame.borders) do neighbours[tag] = true end
        for _, tag in ipairs(frame.held_neighbours) do held[tag] = true end
        for _, districts in ipairs(frame.adjacent_areas) do
            for _, areas in ipairs(districts) do
                for _, area in ipairs(areas) do adjacent[area] = true end
            end
        end
        local function prepare(facts)
            local country = tradeCountry(facts, frame.rate, faction, floats)
            local values = Support_Trade.Trade_GetResources(country.tag, country)
            local ordinary = {}
            for key, reading in pairs(values) do
                ordinary[key] = {
                    Buy = reading.Buy, Sell = reading.Sell, CGoodsPool = reading.CGoodsPool,
                    ByPass = reading.ByPass, TradeOBJ = reading.TradeOBJ, TradeAway = reading.TradeAway,
                    ScoreFactor = reading.ScoreFactor, ShortPercentage = reading.ShortPercentage,
                    DailyIncome = reading.DailyIncome, CanSpend = reading.CanSpend
                }
            end
            local row = facts.account
            facts.account = {
                tag = row.tag, owned = row.owned, war = row.war, overlords = row.overlords,
                group = row.group, continents = row.continents, factions = row.factions,
                transports = row.transports, positions = row.positions
            }
            facts.ordinary = ordinary
            prepared[#prepared + 1] = facts
        end
        return bind({
            CCurrentGameState = state, CResourceValues = resourceValues,
            CModifier = { _MODIFIER_GLOBAL_IC_ = "global_ic" }
        }, function()
            local eligible = {}
            for _, facts in ipairs(frame.candidates) do
                local tag = facts.account.tag
                facts.land = facts.same_continent or neighbours[tag] == true
                for _, area in ipairs(facts.capital_areas) do
                    if adjacent[area] then facts.land = true break end
                end
                facts.own_neighbour = held[tag] and 1 or 0
                facts.capital_areas, facts.same_continent = nil, nil
                if #facts.registration == 1 and #facts.inward == 1 and #facts.outward == 1 then
                    if facts.selectable and (facts.land or facts.sea or facts.reverse_sea) then
                        eligible[#eligible + 1] = facts
                    end
                else
                    api.diagnose("trade.candidate." .. facts.account.tag, api.missing(#facts.registration ~= 1 and "registry.position" or #facts.inward ~= 1 and "inward" or "outward"), frame.tag, facts.account.tag)
                end
            end
            table.sort(eligible, byPosition)
            for _, facts in ipairs(eligible) do
                attempt("trade.balance." .. facts.account.tag, frame.tag, facts.account.tag, prepare, facts)
            end
            return prepared
        end)
    end

    local function runTrade(frame, check)
        local ai, state, faction = api.factionApi(frame)
        local owner = tradeCountry(frame.owner, frame.rate, faction)
        return bind({
            CResourceValues = resourceValues,
            CModifier = { _MODIFIER_GLOBAL_IC_ = "global_ic" }
        }, function()
            if check then
                local goods = Support_Trade.Trade_GetResources(owner.tag, owner)
                for _, reading in pairs(goods) do
                    if reading.Buy > 0 or reading.Sell > 0 then return true end
                end
                return false
            end
            local orders = script.list()
            if frame.propose then
                proposeTrades(ai, state, faction, frame, owner, orders)
            else
                evaluateTrades(ai, owner, orders, frame.hour)
            end
            return orders
        end)
    end

    local function incomingTrade(frame)
        local ai, state, faction = api.factionApi(frame)
        local accounts = {}
        for _, row in ipairs(required(frame.accounts, "accounts")) do accounts[row.tag] = row end
        local sender = tradeCountry({ account = required(accounts[frame.sender], "trade.accounts", frame.sender) }, frame.rate, faction)
        local recipient = tradeCountry({
            account = required(accounts[frame.recipient], "trade.accounts", frame.recipient), land = required(frame.land, "land"),
            own_neighbour = frame.own_neighbour, peer_neighbour = frame.peer_neighbour
        }, frame.rate, faction)
        expect(sender.tag.name == frame.sender and recipient.tag.name == frame.recipient, "trade.accounts.tags")
        local route = {
            GetFrom = function() return sender.tag end,
            GetTo = function() return recipient.tag end,
            from = required(frame.trade_from, "trade_from"), to = required(frame.trade_to, "trade_to"),
            from_milli = frame.from_milli, to_milli = frame.to_milli
        }
        local bans = disabledGoods(sender.facts.account)[frame.recipient]
        local from, to = {}, {}
        for key, field in pairs(api.goodsKeys) do
            local given, received = amountMilli(route, "from", key), amountMilli(route, "to", key)
            if bans and ((given > 1 and bans.from[key]) or (received > 1 and bans.to[key])) then return 0 end
            from[field], to[field] = api.single(given / 1000), api.single(received / 1000)
        end
        local seller = to.vMoney > 0 and sender or recipient
        seller.GetStrategy = function()
            local opinions = required(frame.opinions and frame.opinions[1], "trade.opinions", seller.tag.name)
            local function opinion(values, absent, field)
                if values[1] ~= nil then return values[1] end
                if absent then return 0 end
                error(api.missing(field, seller.tag.name), 0)
            end
            return api.strategy({
                friendliness = opinion(opinions.friendliness, opinions.friendliness_absent, "standing.friendliness"),
                antagonism = opinion(opinions.antagonism, opinions.antagonism_absent, "standing.antagonism")
            })
        end
        local command = { GetRoute = function() return route end }
        ai.CanTradeFreeResources = function() return required(frame.free_gifts, "free_gifts") end
        return bind({
            CCurrentGameState = state, CResourceValues = resourceValues,
            CModifier = { _MODIFIER_GLOBAL_IC_ = "global_ic" }
        }, function() return tradeScore(ai, sender.tag, recipient.tag, command, from, to) end)
    end

    local function incomingDebt(frame)
        local ai, state, faction = api.factionApi(frame)
        local ledgers = {}
        for _, row in ipairs(frame.ledgers or {}) do ledgers[row.tag] = row end
        local sender = {
            IsAtWar = function() return required(frame.sender_at_war, "sender_at_war") == 1 end,
            HasFaction = function() return #required(frame.sender_factions, "sender_factions") > 0 end,
            GetFaction = function() return faction(required(frame.sender_factions, "sender_factions")[1]) end,
            GetEffectiveNeutrality = function()
                local exposure = required(frame.exposure and frame.exposure[1], "exposure", frame.sender)
                return api.fixed(api.effective(exposure) / 1000)
            end
        }
        local position = frame.positions and frame.positions[1]
        if position then sender.x, sender.y = position.x, position.y end
        local recipient = {
            GetFaction = function() return faction(required(frame.recipient_factions, "recipient_factions")[1]) end,
            IsAtWar = function() return api.atWar(frame) end,
            GetRelation = function(self, other)
                return { HasWar = function() return api.fighting(frame, other.name) end }
            end
        }
        attachLedger(sender, frame.sender, ledgers, frame.rate)
        attachLedger(recipient, frame.recipient, ledgers, frame.rate)
        local actor, peer = api.tagFor(frame.sender, sender), api.tagFor(frame.recipient, recipient)
        return bind({
            CCurrentGameState = state, CResourceValues = resourceValues,
            CCountryDataBase = { GetTag = function(name) return api.tagFor(name) end }
        }, function() return DiploScore_Debt(ai, actor, peer, peer) end)
    end

    api.scorers.trade = incomingTrade
    api.scorers.debt = incomingDebt

    return {
        foreign_minister_turn = ministerTurn,
        foreign_war_sources = warSources,
        foreign_pressure_front = pressureFront,
        foreign_desperation = function(frame)
            local ok, value = attempt("foreign.desperation", frame.tag, nil, pressureValue, frame)
            return ok and value or -1
        end,
        foreign_alignment = align,
        foreign_proposal_sources = proposalSources,
        foreign_opinion_plan = opinionPlan,
        foreign_call_ally = summon,
        foreign_proposal = propose,
        economy_oil_ledger = function(frame)
            local ok, ledger = attempt("economy.oil", frame.tag, nil, oilLedger, frame)
            return ok and ledger or { ready = false }
        end,
        foreign_trade_balances = prepareTradeCandidates,
        foreign_trade_needed = function(frame)
            local ok, needed = attempt("trade.needed", frame.owner and frame.owner.account and frame.owner.account.tag, nil, runTrade, frame, true)
            return ok and needed == true
        end,
        foreign_trade_orders = function(frame)
            return safely("trade.orders", frame.owner and frame.owner.account and frame.owner.account.tag, nil, function() return runTrade(frame, false) end)
        end
    }
end

return register
