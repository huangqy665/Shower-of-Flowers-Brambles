#!lua binary64
local xor, mask, multiply = script.xor32, script.and32, script.mul32
local floor = math.floor
local modulus, sign = 4294967296, 2147483648

local function shift(word, divisor)
    return floor((word >= sign and word - modulus or word) / divisor) % modulus
end

local function extend(words, last)
    for index = #words + 1, last do
        local previous = words[index - 1]
        local value = xor(previous, shift(previous, 1073741824))
        words[index] = (multiply(value, 1812433253) + index - 1) % modulus
    end
end

local function twist(words, index)
    local joined = words[index] - words[index] % sign + words[index % 624 + 1] % sign
    local word = xor(words[(index + 396) % 624 + 1], shift(joined, 2))
    if joined < sign and joined % 2 == 1 then word = xor(word, 0x9908B0DF) end
    words[index] = word
    return word
end

local function temper(word)
    word = xor(word, shift(word, 2048))
    word = xor(word, mask(word, 0xFF3A58AD) * 128 % modulus)
    word = xor(word, mask(word, 0xFFFFDF8C) * 32768 % modulus)
    return xor(word, shift(word, 262144))
end

local function generator(seed)
    local words = { seed % modulus }
    extend(words, 624)
    return { words = words, index = 0, draws = 0 }
end

local function draw(random, sides)
    if sides <= 0 then return 0 end
    local words = random.words
    if random.index == 0 then
        for index = 1, 624 do twist(words, index) end
    end
    local word = temper(words[random.index + 1])
    random.index = (random.index + 1) % 624
    random.draws = random.draws + 1
    return word % sides
end

local function source(seed)
    local words = { seed % modulus }
    local index = 0
    return function(sides)
        if sides and sides <= 0 then return 0 end
        index = index % 624 + 1
        if #words < 624 then extend(words, math.min(624, index + 397)) end
        local word = temper(twist(words, index))
        return sides and word % sides or word
    end
end

return { generator = generator, draw = draw, source = source }
