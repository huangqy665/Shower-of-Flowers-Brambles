SpyMission = {
    SPYMISSION_COUNTER_ESPIONAGE = 0, SPYMISSION_MILITARY = 1, SPYMISSION_TECH = 2,
    SPYMISSION_BOOST_RULING_PARTY = 3, SPYMISSION_BOOST_OUR_PARTY = 4,
    SPYMISSION_LOWER_NATIONAL_UNITY = 5, SPYMISSION_INCREASE_THREAT = 6,
    SPYMISSION_RAISE_NATIONAL_UNITY = 7, SPYMISSION_COVERT_OPS = 8, SPYMISSION_MAX = 9
}
CDiplomaticAction = { PROPOSE = 0, DECLINE = 1, ACCEPT = 2 }
CRule = { _RULE_NONE_ = 0, _RULE_LIMITED_WAR_ = 1, _RULE_ALLIANCE_GUARANTEE_ = 2, _RULE_FREE_RESOURCE_GIFTS_ = 3 }
CGoodsPool = {
    _SUPPLIES_ = 0, _FUEL_ = 1, _MONEY_ = 2, _CRUDE_OIL_ = 3, _METAL_ = 4,
    _ENERGY_ = 5, _RARE_MATERIALS_ = 6, _GC_NUMOF_ = 7
}

local mounted = require
local absent = script.list()
local function installed(name)
    return mounted(string.lower(name))
end
require = function(name)
    if (name == "ai_country" or name:match("^%u%u%u$")) and not script.available(string.lower(name)) then
        absent[#absent + 1] = name
        return nil
    end
    return installed(name)
end
require("autoexec")
require = installed
for _, module in ipairs(script.modules) do
    if module:match("^scripts/country/[^/]+$") then require(module) end
end

local jev = require("jev")
local exports = {
    jev_evaluate = jev.evaluate,
    jev_select = jev.select,
    lua_missing_modules = function() return absent end
}

local function publish(name, evaluate)
    assert(not exports[name], "duplicate policy: " .. name)
    jev.register(name, 1, evaluate)
    exports[name] = evaluate
end

for _, name in ipairs({ "dillen_decisions", "dillen_diplomacy", "dillen_research", "dillen_production",
    "dillen_government", "dillen_strategy", "dillen_strategy_atlas", "dillen_strategy_setup",
    "dillen_strategy_rank", "dillen_event_policy", "dillen_tactics", "dillen_agents",
    "dillen_plan_armies", "dillen_plan_territory", "dillen_plan_powers", "dillen_plan_aircraft", "dillen_ai_paradrops",
    "dillen_ai_commander_pass", "dillen_ai_plan_stance", "dillen_plan_fleets",
    "dillen_ai_sealift", "dillen_ai_sealift_board", "dillen_ai_sealift_gather",
    "dillen_ai_invasion_units", "dillen_ai_invasion",
    "dillen_theatre_sort", "dillen_ai_theatre_balance",
    "dillen_delegated_area",
    "dillen_airsea", "dillen_air_agents", "dillen_sea_agents", "dillen_weather", "dillen_automated_trades",
    "dillen_tribute", "dillen_strategic_resources", "dillen_resistance", "dillen_rebels", "dillen_convoy_income",
    "dillen_start_technology", "dillen_province_intel",
    "dillen_monthly_relations", "dillen_garrisons", "dillen_seats" }) do
    for entry, evaluate in pairs(require(name)) do
        publish(entry, evaluate)
    end
end
jev.seal()
return exports
