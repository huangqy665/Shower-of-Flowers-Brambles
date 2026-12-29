local randomSource = require("dillen_random").source

local function choose(aims, number, draw)
    table.sort(aims, function(left, right) return left.source_order < right.source_order end)
    local chosen, missing = {}, number
    for index, aim in ipairs(aims) do
        if missing == 0 then break end
        if aim.primary then
            chosen[index] = true
            missing = missing - 1
        end
    end
    for remaining = 1, missing do
        local unchosen = 0
        for index = 1, #aims do
            if not chosen[index] then unchosen = unchosen + 1 end
        end
        if unchosen == 0 then break end
        local word = draw()
        local pick = word < 2147483648 and word % unchosen or -((4294967296 - word) % unchosen)
        if pick < 0 then
            chosen[#aims] = true
        else
            for index = #aims, 1, -1 do
                if not chosen[index] then
                    if pick == 0 then chosen[index] = true break end
                    pick = pick - 1
                end
            end
        end
    end
    return chosen
end

local function matches(faction, rule)
    if faction == nil then return false end
    if rule.faction then return faction == rule.faction end
    local group = assert(rule["not"] or rule["or"], "missing victory faction rule")
    for _, target in ipairs(group.faction) do
        if faction == target then return rule["or"] ~= nil end
    end
    return rule["not"] ~= nil
end

local function holds(aim, world, details, parent)
    local function clause(passed, scope, operator, target, controller)
        if not details then return end
        details[#details + 1] = {
            id = #details + 1, parent = parent, mark = passed and "[+]" or "[-]",
            scope_key = scope, operator = operator, target_key = target, controller = controller
        }
    end
    local function scoped(key, test, inverted)
        local rule = test.controller or test
        local province = tonumber(key)
        local controller = test.controller ~= nil
        local scope = province and "PROV" .. key or key
        local faction
        if not controller then
            faction = world.countries[key]
        elseif province then
            faction = world.controllers[province]
        else
            local members = assert(world.areas[key], "unresolved victory area: " .. key)
            for _, member in ipairs(members) do
                faction = world.controllers[member]
                if matches(faction, rule) then break end
            end
        end
        local passed = matches(faction, rule)
        if rule.faction then
            clause(passed ~= inverted, scope, inverted and "!=" or "=", rule.faction, controller)
        else
            local negative = rule["not"] ~= nil
            for _, target in ipairs((rule["not"] or rule["or"]).faction) do
                local satisfied = faction ~= nil and ((faction == target) ~= negative)
                clause(satisfied ~= inverted, scope, negative ~= inverted and "!=" or "=", target, controller)
            end
        end
        return passed
    end

    local met = true
    if aim.victory_scopes then
        for _, entry in ipairs(aim.victory_scopes) do
            if not scoped(entry.scope, entry.rule, false) then met = false end
        end
    else
        for _, key in ipairs(aim.victory_order) do
            local rule = assert(aim.victory_rules[key:lower()], "missing victory rule: " .. key)
            if key == "year" then
                local reached = world.year >= rule
                clause(reached, "YEARS", ">=", tostring(rule), false)
                if not reached then met = false end
            elseif key == "NOT" then
                local children = {}
                for child in pairs(rule) do children[#children + 1] = child end
                table.sort(children)
                for _, child in ipairs(children) do
                    if scoped(child, rule[child], true) then met = false end
                end
            elseif not scoped(key, rule, false) then
                met = false
            end
        end
    end
    return met
end

local function victoryWorld(frame)
    local world = { year = frame.year, countries = {}, controllers = {}, areas = {} }
    for _, country in ipairs(frame.countries) do
        local faction = country.factions[1] or ""
        world.countries[country.tag] = faction
        for _, province in ipairs(country.controlled) do world.controllers[province] = faction end
    end
    for _, controlled in ipairs(frame.rebel_control) do
        for _, province in ipairs(controlled) do world.controllers[province] = "" end
    end
    return world
end

local function victoryWindow(frame)
    local ledger = assert(frame.ledger, "missing victory ledger")
    local factions = { "axis", "allies", "comintern" }
    local totals = ledger.totals or {}
    local toWin = ledger.to_win or math.floor(defines.country.VICTORY_CONDITIONS_TO_WIN)
    assert(toWin > 0, "missing victory threshold")
    if frame.alert_only then
        local threat, count = "", 0
        for _, faction in ipairs(factions) do
            local met = totals[faction] or 0
            if faction ~= frame.factions[1] and met * 100 >= toWin * 75 then
                threat, count = faction, met
            end
        end
        return { danger = threat ~= "", faction = threat, met = count, frame = 15 }
    end
    local number = ledger.number or math.floor(defines.country.NUMBER_OF_VICTORY_CONDITIONS)
    assert(number > 0, "missing victory condition count")
    local world = victoryWorld(frame)
    local groups = {}
    for _, aim in ipairs(frame.aims) do
        local group = groups[aim.faction] or {}
        group[#group + 1] = aim
        groups[aim.faction] = group
        for _, area in ipairs(aim.area_members) do world.areas[area.key] = area.members end
    end
    local months = { "January", "February", "March", "April", "May", "June",
        "July", "August", "September", "October", "November", "December" }
    local calendar = frame.calendar
    local yearDays = 0
    if calendar then
        for _, length in ipairs(calendar.month_lengths) do yearDays = yearDays + length end
        assert(yearDays > 0 and calendar.units_per_day > 0 and #calendar.month_lengths == #months, "invalid victory calendar")
    end
    local result = {
        faction = world.countries[frame.player] or "", number = number, year = world.year, to_win = toWin,
        day = ledger.day, finished = ledger.finished == true,
        rows = script.list(), details = script.list(), conditions = script.list()
    }
    local draw = randomSource(frame.seed or 1)
    for _, faction in ipairs(factions) do
        local aims = assert(groups[faction], "missing victory conditions: " .. faction)
        local preset = ledger.chosen and ledger.chosen[faction]
        local chosen
        if preset and next(preset) then
            table.sort(aims, function(left, right) return left.source_order < right.source_order end)
            chosen = {}
            for index, aim in ipairs(aims) do chosen[index] = preset[aim.source_key] == true end
        else
            chosen = choose(aims, number, draw)
        end
        local recorded = ledger.held and ledger.held[faction] or {}
        local dates = ledger.dates and ledger.dates[faction] or {}
        local met = totals[faction] or 0
        for index, aim in ipairs(aims) do
            local shown = faction == result.faction and (frame.lobby == true or chosen[index])
            local row = #result.rows + 1
            local live = holds(aim, world, shown and result.details, row)
            local held = chosen[index] == true and recorded[aim.source_key] == true
            result.conditions[#result.conditions + 1] = {
                faction = faction, key = aim.source_key, chosen = chosen[index] == true, held = held, live = live
            }
            if shown then
                local entry = { id = row, key = aim.source_key, frame = held and 2 or 1 }
                local hours = dates[aim.source_key]
                if held then entry.date_hours = hours end
                if entry.date_hours and calendar then
                    local days = math.floor(entry.date_hours / calendar.units_per_day)
                    local offset = days % yearDays
                    entry.date_year = math.floor(days / yearDays)
                    for month, length in ipairs(calendar.month_lengths) do
                        if offset < length then
                            entry.date_month_key, entry.date_day = months[month], offset + 1
                            break
                        end
                        offset = offset - length
                    end
                end
                result.rows[row] = entry
            end
        end
        result[faction .. "_met"] = met
        result[faction .. "_count"] = met .. " / " .. number
        result[faction .. "_progress"] = math.floor(met * 100 / number) / 100
    end
    return result
end

local function selectedFactions(aims)
    local factions = {}
    local order = {}
    for _, aim in ipairs(aims) do
        if not factions[aim.faction] then
            factions[aim.faction] = {}
            order[#order + 1] = aim.faction
        end
        local group = factions[aim.faction]
        group[#group + 1] = aim
    end
    for _, group in pairs(factions) do
        table.sort(group, function(left, right) return left.source_order < right.source_order end)
    end
    table.sort(order, function(left, right)
        return factions[left][1].source_order < factions[right][1].source_order
    end)
    return factions, order
end

local function opening(frame)
    local number = math.floor(defines.country.NUMBER_OF_VICTORY_CONDITIONS)
    local toWin = math.floor(defines.country.VICTORY_CONDITIONS_TO_WIN)
    assert(number > 0 and toWin > 0, "missing victory rules")
    local state = {
        chosen = {}, dates = {}, held = {}, totals = {}, number = number, to_win = toWin,
        day = frame.day, finished = false
    }
    local groups, order = selectedFactions(frame.aims)
    local draw = randomSource(frame.seed)
    for _, faction in ipairs(order) do
        local names = {}
        local selected = choose(groups[faction], number, draw)
        for index, aim in ipairs(groups[faction]) do
            if selected[index] then names[aim.source_key] = true end
        end
        state.chosen[faction] = names
        state.dates[faction] = {}
        state.held[faction] = {}
        state.totals[faction] = 0
    end
    return state
end

local function victorySelectionValid(frame)
    local choices = frame.choices
    if type(choices.faction) ~= "string" or type(choices.keys) ~= "table"
        or not frame.ledger.chosen[choices.faction] then return false end
    local allowed, seen = {}, {}
    for _, aim in ipairs(frame.aims) do
        if aim.faction == choices.faction then allowed[aim.source_key] = true end
    end
    local count = 0
    for index, key in pairs(choices.keys) do
        if type(index) ~= "number" or index < 1 or index > #choices.keys
            or not allowed[key] or seen[key] then return false end
        seen[key] = true
        count = count + 1
    end
    return count == #choices.keys
end

local function selectVictory(frame)
    assert(victorySelectionValid(frame), "invalid victory choices")
    local ledger, choices = frame.ledger, frame.choices
    local picked, candidates = {}, {}
    local ticked = {}
    for _, key in ipairs(choices.keys) do ticked[key] = true end
    table.sort(frame.aims, function(left, right) return left.source_order < right.source_order end)
    for _, aim in ipairs(frame.aims) do
        if aim.faction == choices.faction then
            local dest = ticked[aim.source_key] and picked or candidates
            dest[#dest + 1] = aim.source_key
        end
    end
    local draw = randomSource(frame.seed)
    while #picked > ledger.number do table.remove(picked, draw(#picked) + 1) end
    while #picked < ledger.number and #candidates > 0 do
        picked[#picked + 1] = table.remove(candidates, draw(#candidates) + 1)
    end
    local chosen = {}
    for _, name in ipairs(picked) do chosen[name] = true end
    ledger.chosen[choices.faction] = chosen
    ledger.finished = false
    return ledger
end

local function dailyVictory(frame)
    local ledger = frame.ledger
    if frame.day <= ledger.day then return ledger end
    local world = victoryWorld(frame)
    for faction in pairs(ledger.chosen) do ledger.totals[faction] = 0 end
    for _, aim in ipairs(frame.aims) do
        local faction, key = aim.faction, aim.source_key
        if ledger.chosen[faction][key] then
            for _, area in ipairs(aim.area_members) do world.areas[area.key] = area.members end
            local held = holds(aim, world)
            if held then
                ledger.totals[faction] = ledger.totals[faction] + 1
                if not ledger.held[faction][key] then ledger.dates[faction][key] = frame.units end
            end
            ledger.held[faction][key] = held
        end
    end
    for _, total in pairs(ledger.totals) do
        if total >= ledger.to_win then ledger.finished = true end
    end
    ledger.day = frame.day
    return ledger
end

return {
    map_victory_window = victoryWindow, victory_opening = opening,
    victory_selection_valid = victorySelectionValid, victory_select = selectVictory, victory_daily = dailyVictory
}
