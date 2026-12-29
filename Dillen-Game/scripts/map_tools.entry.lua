local function gotoSearch(frame)
    local text = frame.typed:lower()
    local number = tonumber(text:match("^%s*([+-]?%d+)")) or 0
    local first = text:byte(1) or 0
    local singleUnitBytes = first < 128 and 1 or first < 224 and 2 or 3
    local longEnough = #text > singleUnitBytes
    local names, target, mayGo = {}, 0, false
    local rows = script.list()
    for _, rename in ipairs(frame.renames) do
        if rename.name ~= "" and not names[rename.id] then names[rename.id] = rename.name end
    end
    for _, place in ipairs(frame.places) do
        local source = place.id
        if source > 0 then
            local name = names[source] or place.name
            if name == "" then name = "PROV" .. source end
            if number == source then
                target = source
                if longEnough then
                    table.insert(rows, 1, { id = source * 2, source_id = source, name = name })
                    mayGo = true
                end
            end
            local normalized = name:lower()
            if normalized:sub(1, #text) == text then
                if number == 0 and target == 0 then target = source end
                if longEnough and (#name < 5 or name:sub(1, 4) ~= "PROV") then
                    rows[#rows + 1] = { id = source * 2 + 1, source_id = source, name = name }
                    mayGo = mayGo or normalized == text
                end
            end
        end
    end
    return { rows = rows, target = target, may_go = mayGo }
end

local modifierKinds = {
    { "global_revolt_risk", "GLOBAL_REVOLT_RISK", false, false },
    { "global_manpower_modifier", "GLOBAL_MANPOWER", true, true },
    { "global_ic", "MODIFIER_GLOBAL_IC", true, true },
    { "global_crude_oil", "MODIFIER_GLOBAL_CRUDE_OIL", true, true },
    { "global_energy", "MODIFIER_GLOBAL_ENERGY", true, true },
    { "global_metal", "MODIFIER_GLOBAL_METAL", true, true },
    { "local_supplies", "MODIFIER_LOCAL_SUPPLIES", true, true },
    { "global_supplies", "MODIFIER_GLOBAL_SUPPLIES", true, true },
    { "global_money", "MODIFIER_GLOBAL_MONEY", true, true },
    { "global_leadership", "MODIFIER_GLOBAL_LEADERSHIP", false, true },
    { "global_leadership_modifier", "MODIFIER_GLOBAL_LEADERSHIP_MODIFIER", true, true },
    { "suseptibility", "MODIFIER_SUSEPTIBILITY", true, true },
    { "territorial_pride", "MODIFIER_TERRITORIAL_PRIDE", true, true },
    { "war_consumer_goods_demand", "MODIFIER_WAR_CONSUMER_GOODS_DEMAND", true, false },
    { "peace_consumer_goods_demand", "MODIFIER_PEACE_CONSUMER_GOODS_DEMAND", true, false },
    { "espionage_bonus", "MODIFIER_ESPIONAGE_BONUS", true, true },
    { "dissent", "MODIFIER_DISSENT", true, false },
    { "naval_capacity", "MODIFIER_NAVAL_CAPACITY", false, true },
    { "supply_consumption", "MODIFIER_SUPPLY_CONSUMPTION", true, false },
    { "unit_recruitment_time", "MODIFIER_UNIT_RECRUITMENT_TIME", true, false },
    { "unit_start_experience", "MODIFIER_UNIT_START_EXPERIENCE", false, true },
    { "unit_repair", "MODIFIER_UNIT_REPAIR", true, true },
    { "counter_espionage", "MODIFIER_COUNTER_ESPIONAGE", true, true },
    { "combat_movement_speed", "MODIFIER_COMBAT_MOVEMENT_SPEED", true, true },
    { "org_regain", "MODIFIER_ORG_REGAIN", true, true },
    { "national_unity_effect", "MODIFIER_NATIONAL_UNITY_EFFECT", true, false },
    { "ruling_party_support", "MODIFIER_RULING_PARTY_SUPPORT", true, true },
    { "land_organisation", "MODIFIER_LAND_ORGANISATION", true, true },
    { "air_organisation", "MODIFIER_AIR_ORGANISATION", true, true },
    { "naval_organisation", "MODIFIER_NAVAL_ORGANISATION", true, true },
    { "research_efficiency", "MODIFIER_RESEARCH_EFFICIENCY", true, true },
    { "industrial_efficiency", "MODIFIER_INDUSTRIAL_EFFICIENCY", true, true },
    { "reserves_penalty_size", "MODIFIER_RESERVES_PENALTY_SIZE", true, false },
    { "partisan_efficiency", "MODIFIER_PARTISAN_EFFICENCY", false, false },
    { "naval_base_efficiency", "MODIFIER_NAVAL_BASE_EFFICIENCY", true, true },
    { "supply_throughput", "MODIFIER_SUPPLY_THROUGHPUT", true, true },
    { "global_resources", "MODIFIER_GLOBAL_RESOURCES", true, true },
    { "reinforcement_bonus", "MODIFIER_REINFORCEMENT_BONUS", true, true },
    { "air_build_speed", "MODIFIER_AIR_BUILD_SPEED", true, false },
    { "land_build_speed", "MODIFIER_LAND_BUILD_SPEED", true, false },
    { "rocket_build_speed", "MODIFIER_ROCKET_BUILD_SPEED", true, false },
    { "tank_build_speed", "MODIFIER_TANK_BUILD_SPEED", true, false },
    { "naval_build_speed", "MODIFIER_NAVAL_BUILD_SPEED", true, false },
    { "casualty_trickleback", "MODIFIER_TRICKLEBACK", true, true },
    { "hard_attack", "MODIFIER_HARD_ATTACK", true, true },
    { "soft_attack", "MODIFIER_SOFT_ATTACK", true, true },
    { "amm_movement_speed", "MODIFIER_AMM_MOVEMENT_SPEED", true, true },
    { "leader_defence", "MODIFIER_LEADER_DEFENCE", true, true },
    { "port_strike", "port_strike_eff", true, true },
    { "naval_strike", "naval_strike_eff", true, true },
    { "defence_modifier", "defence_modifier", true, true },
    { "offence_modifier", "offence_modifier", true, true },
}

local function appendValues(values, parent, definition)
    for _, kind in ipairs(modifierKinds) do
        local field, key, percent, more = kind[1], kind[2], kind[3], kind[4]
        local value = definition[field]
        if value and value ~= 0 then
            local magnitude = math.floor(math.abs(value) * 1000 + 0.0000001)
            local figure = percent and string.format("%.1f%%", magnitude / 10)
                or string.format("%.2f", math.floor(magnitude / 10) / 100)
            local colour = (value > 0) == more and "§G" or "§R"
            local sign = value > 0 and "+" or (percent or magnitude >= 10) and "-" or ""
            values[#values + 1] = {
                id = #values + 1, parent = parent, key = key, field = field,
                amount = value, figure = colour .. sign .. figure .. "§W"
            }
        end
    end
end

local months = {
    "January", "February", "March", "April", "May", "June",
    "July", "August", "September", "October", "November", "December"
}

local words = {
    tag = { "IS", "IS_NOT" },
    exists = { "EXISTS", "DOSNT_EXISTS", "before" },
    war_with = { "IS_AT_WAR_WITH", "IS_AT_PEACE_WITH" },
    alliance_with = { "HAVE_ALLIANCE_WITH", "HAVE_N0T_ALLIANCE_WITH" },
    controls = { "HAVE_CONTROL_OVER", "HAVENT_CONTROL_OVER" },
    controlled_by = { "CONTROLLED_BY", "NOT_CONTROLLED_BY" },
    faction = { "IS_MEMBER_OF_FACTION_TRIGGER", "IS_NOT_MEMBER_OF_FACTION_TRIGGER", "token" },
    year = { "THE_YEAR_IS_AFTER", "THE_YEAR_IS_BEFORE" },
    month = { "THE_MONTH_IS_AFTER", "THE_MONTH_IS_BEFORE" },
    government_in_exile = { "IS_IN_EXILE", "IS_NOT_IN_EXILE", "before" },
    has_country_flag = { "HAVE_COUNTRY_FLAG", "HAVE_NOT_COUNTRY_FLAG" },
    has_global_flag = { "HAVE_GLOBAL_FLAG", "HAVE_NOT_GLOBAL_FLAG" },
    total_amount_of_brigades = { "AMOUNT_OF_BRIGADES_IS_ATLEAST_TRIGGER", "AMOUNT_OF_BRIGADES_IS_NOT_TRIGGER", "token" },
    total_amount_of_ships = { "TOTAL_NUM_OF_SHIPS_MORE", "TOTAL_NUM_OF_SHIPS_LESS" },
    total_amount_of_planes = { "TOTAL_NUM_OF_PLANES_MORE", "TOTAL_NUM_OF_PLANES_LESS" },
    land_battles_fought = { "LAND_BATTLES_FOUGHT_MORE", "LAND_BATTLES_FOUGHT_LESS" },
    naval_battles_fought = { "NAVAL_BATTLES_FOUGHT_MORE", "NAVAL_BATTLES_FOUGHT_LESS" },
    air_battles_fought = { "AIR_BATTLES_FOUGHT_MORE", "AIR_BATTLES_FOUGHT_LESS" },
    strat_convoy_impact = { "TOTAL_CONVOY_IMPACT_MORE", "TOTAL_CONVOY_IMPACT_LESS" },
    lost_national = { "LOST_NATIONAL_PROVINCES_ATLEAST_TRIGGER", "LOST_NATIONAL_PROVINCES_NOT_TRIGGER", "token" }
}

local headers = {
    ["and"] = "AND_TRIGGER_STARTS", ["or"] = "OR_TRIGGER_STARTS", controller = "TRIGGER_CONTROLLER",
    any_owned_province = "ANY_PROVINCE_STARTS", any_neighbor_province = "NEIGHBOR_PROVINCE_STARTS",
    any_neighbor_country = "NEIGHBOR_COUNTRY_STARTS", any_core = "ANY_CORE_STARTS", enemy = "AND_TRIGGER_STARTS"
}

local function conditions(details, parent, parts, frame)
    local states = {
        [0] = { all = true, any = false, met = 0, counted = 0, childDepth = 0, negate = false, country = frame.tag }
    }
    for index, part in ipairs(parts) do
        local ancestor = assert(states[part.parent], "invalid strategic trigger parent")
        local kind = part.kind
        local probe = kind == "scope" or kind == "atom" or kind == "inherited"
        assert(probe or kind == "all" or kind == "any" or kind == "not", "invalid strategic trigger kind")
        assert(#part.outcomes == (probe and 1 or 0) and (not probe or type(part.outcomes[1]) == "boolean"),
            "missing or extraneous strategic condition result")
        local depth = ancestor.childDepth
        local hidden = kind == "not" or (depth == 0 and (kind == "all" or part.operator == "enemy"))
        states[index] = {
            all = true, any = false, met = 0, counted = 0, held = part.outcomes[1],
            hidden = hidden, depth = depth, childDepth = hidden and depth or depth + 1,
            inverted = ancestor.negate, negate = ancestor.negate ~= (kind == "not"),
            country = part.operator == "country_by_key" and part.key:upper() or ancestor.country
        }
    end
    for index = #parts, 1, -1 do
        local part = parts[index]
        local state = states[index]
        if part.kind == "atom" or part.kind == "any" then
            if part.kind == "any" then state.held = state.any end
            state.met, state.counted = state.held and 1 or 0, 1
        elseif part.kind == "not" then
            state.held = not state.any
            state.met = state.counted - state.met
        elseif part.kind == "all" then
            state.held = state.all
        elseif part.kind == "scope" then
            state.held = state.held and state.all
        end
        local ancestor = states[part.parent]
        ancestor.all = ancestor.all and state.held
        ancestor.any = ancestor.any or state.held
        ancestor.met = ancestor.met + state.met
        ancestor.counted = ancestor.counted + state.counted
    end
    for index, part in ipairs(parts) do
        local state = states[index]
        if not state.hidden then
            local key = part.key:lower()
            local value = part.value
            local country, inverted = state.country, state.inverted
            local pair = words[key]
            local flipped = inverted
            if key == "government_in_exile" then
                flipped = inverted ~= (value:lower() == "no")
                value = country
            elseif key == "controls" then value = "PROV" .. value
            elseif key == "controlled_by" and value:lower() == "owner" then value = "ITS_OWNER"
            elseif key == "month" then value = assert(months[tonumber(value) + 1])
            elseif key == "lost_national" then value = string.format("%.1f", tonumber(value) * 100)
            elseif value:lower() == "this" then
                value = key == "faction" and (frame.factions[1] or "NO_FACTION") or frame.tag
            end
            local header = headers[key] or (tonumber(key) and "PROV" .. key or part.operator == "country_by_key" and country or part.key)
            details[#details + 1] = {
                id = #details + 1, parent = parent, country = country,
                icon = string.rep("   ", state.depth) .. (state.held ~= inverted and "(§G*§W)" or "(§R*§W)"),
                key = pair and pair[flipped and 2 or 1] or header,
                target = value, mode = pair and (pair[3] or "after") or "header"
            }
        end
    end
    return states[0].met, states[0].counted
end

local function strategicEffects(frame)
    local result = { rows = script.list(), values = script.list(), details = script.list(), tag = frame.tag }
    local entries = {}
    for _, entry in ipairs(frame.entries) do
        local key = entry.definition.source_key
        assert(not entries[key], "duplicate strategic effect: " .. key)
        entries[key] = entry
    end
    for ordinal, key in ipairs(frame.order) do
        local entry = entries[key]
        if entry then
            entries[key] = nil
            local met, counted = conditions(result.details, ordinal, entry.parts, frame)
            local row = {
                id = ordinal, key = key, held = entry.held, frame = (entry.definition.icon or 0) + 1,
                has_details = true, count = met .. " / " .. counted,
                progress = counted > 0 and math.floor(met * 100 / counted) / 100 or 0
            }
            appendValues(result.values, ordinal, entry.definition)
            result.rows[#result.rows + 1] = row
        end
    end
    assert(#result.rows == #frame.entries, "strategic effect missing from source order")
    return result
end

return { map_goto_search = gotoSearch, map_strategic_effects = strategicEffects }
