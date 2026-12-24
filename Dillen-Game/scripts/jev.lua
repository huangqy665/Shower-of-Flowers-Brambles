local models = {}
local sealed = false
local api = {}

function api.register(name, version, evaluate)
    assert(not sealed and type(name) == "string" and name ~= "" and type(evaluate) == "function")
    assert(type(version) == "number" and version >= 1 and version < math.huge and version == math.floor(version))
    local versions = models[name] or {}
    assert(not versions[version], "duplicate model: " .. name)
    versions[version] = evaluate
    models[name] = versions
end

function api.seal()
    sealed = true
end

local function lookup(request)
    local versions = assert(models[request.model], "unregistered model")
    return assert(versions[request.version], "unregistered model version")
end

function api.evaluate(request)
    return lookup(request)(request.features)
end

function api.select(request)
    local winner, best
    local evaluate = lookup(request)
    for index, features in ipairs(request.candidates) do
        local score = evaluate(features)
        assert(type(score) == "number" and score > -math.huge and score < math.huge, "finite score required")
        if not best or score > best then
            winner, best = index, score
        end
    end
    if not winner then return {} end
    return { index = winner, score = best }
end

return api
