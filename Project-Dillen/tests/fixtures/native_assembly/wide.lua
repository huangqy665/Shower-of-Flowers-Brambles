#!lua binary64
local folded = 16777216 + 1
return function(value)
    local function step(number)
        return number + 1
    end
    return folded == 16777217 and step(value) == folded and step(tostring(value)) == folded
        and (value * 128 + 37) % 16 == 5
        and script.mul32(4294967295, 4294967295) == 1
        and script.and32(4294967295, 16777217) == 16777217
        and script.xor32(4294967295, 1) == 4294967294
        and not pcall(script.and32, -1, 0)
        and not pcall(script.xor32, 1.5, 0)
        and not pcall(script.mul32, 1, 4294967296)
end
