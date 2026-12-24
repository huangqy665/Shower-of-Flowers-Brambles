local revisions = 0
local policies = {}
local wide = require("wide")

function policies.precision(value)
    return value + 1 == value and 16777216 + 1 == 16777216
        and wide(value) and value + 1 == value
end

function policies.valid(value)
    revisions = revisions + 1
    return value and revisions == 1
end

function policies.observe(frame)
    assert(not io and not os and not debug and not loadstring and not loadfile and not string.dump)
    revisions = revisions + 1
    frame.revisions = revisions
    frame.draw = math.random(1000)
    frame.none = script.list()
    return frame
end

function policies.unbounded()
    while true do revisions = revisions + 1 end
end

function policies.report(value)
    dillen_diagnostic("fixture", value)
    dillen_diagnostic("duplicate", value)
    return true
end

function policies.cyclic()
    local result = {}
    result.previous = result
    return result
end

function policies.sparse()
    return { [2] = true }
end

return policies
