local ffi, particle_array
if jit then
    ffi = require("ffi")
    particle_array = ffi.typeof("struct { double x, y, dx, dy; }[?]")
end

local function numeric()
    local integer, real = 0, 0.0
    for n = 0, 399999 do
        integer = (integer * 33 + n) % 1000003
        real = real + 0.25
    end
    return integer + real
end

local function structures()
    local values = {2, 3, 5, 7, 11}
    local map = {left = 4, right = 6}
    local total = 0
    local function add(n) total = total + n end
    for n = 0, 249999 do
        local key = n % 2 == 0 and "left" or "right"
        add(values[n % 5 + 1] + map[key])
    end
    return total
end

local function packed()
    local sum = 0.0
    if ffi then
        local data = ffi.new("double[?]", 100000)
        for i = 0, 99999 do data[i] = (i % 512) * 0.25 end
        for _ = 1, 5 do
            for i = 0, 99999 do sum = sum + data[i] end
        end
    else
        local encode, decode = string.pack, string.unpack
        local data = {}
        for i = 0, 99999 do data[i + 1] = encode("d", (i % 512) * 0.25) end
        local bytes = table.concat(data)
        for _ = 1, 5 do
            for i = 0, 99999 do sum = sum + decode("d", bytes, i * 8 + 1) end
        end
    end
    return math.floor(sum)
end

local function particles()
    local sum = 0
    if ffi then
        local data = particle_array(2000)
        for i = 0, 1999 do
            local p = data[i]
            p.x, p.y, p.dx, p.dy = i, i % 100, 0.5, 1.5
        end
        for _ = 1, 50 do
            for i = 0, 1999 do
                local p = data[i]
                p.x = p.x + p.dx
                p.y = p.y + p.dy
            end
        end
        for i = 0, 1999 do sum = sum + data[i].x + data[i].y end
    else
        local encode, decode = string.pack, string.unpack
        local data = {}
        for i = 0, 1999 do data[i + 1] = encode("dddd", i, i % 100, 0.5, 1.5) end
        local bytes = table.concat(data)
        for _ = 1, 50 do
            for i = 0, 1999 do
                local x, y, dx, dy = decode("dddd", bytes, i * 32 + 1)
                data[i + 1] = encode("dddd", x + dx, y + dy, dx, dy)
            end
            bytes = table.concat(data)
        end
        for i = 0, 1999 do
            local x, y = decode("dd", bytes, i * 32 + 1)
            sum = sum + x + y
        end
    end
    return sum
end

local function garbage()
    local sum = 0
    for i = 0, 74999 do
        local node = {value = i}
        node.next = node
        sum = sum + node.next.value
    end
    return sum
end

local function streaming()
    local items = coroutine.wrap(function()
        for i = 0, 49999 do coroutine.yield(i) end
    end)
    local sum = 0
    for _ = 0, 49999 do sum = sum + items() end
    return sum
end

local function dictionary()
    local keys, items = {}, {}
    for i = 0, 255 do
        local key = "tile-" .. i
        keys[i + 1], items[key] = key, i
    end
    local total = 0
    for i = 0, 99999 do
        local key = keys[(i * 13) % 256 + 1]
        items[key] = items[key] + 1
        total = total + items[key]
    end
    return total
end

local function arrays()
    local values, total = {}, 0
    for i = 0, 39999 do values[#values + 1] = i % 251 end
    for i = 0, 39999 do
        local index = (i * 17) % 40000 + 1
        values[index] = values[index] + 2
        total = total + values[index]
    end
    return total
end

local function call_left(value) return value * 3 + 1 end
local function call_right(value) return value * 5 + 2 end

local function calls()
    local operations, total = {call_left, call_right}, 0
    for i = 0, 99999 do total = total + operations[i % 2 + 1](i % 1000) end
    return total
end

local function counter(value)
    return function(step)
        value = value + step
        return value
    end
end

local function closures()
    local counters, total = {}, 0
    for i = 0, 1999 do counters[i + 1] = counter(i) end
    for i = 0, 99999 do total = total + counters[i % 2000 + 1](i % 5 + 1) end
    return total
end

local function strings()
    local messages = {"tile:tile:coin", "coin:tile:door", "door:tile:door", "wall:coin:tile"}
    local total = 0
    for i = 0, 19999 do
        local line = string.upper((string.gsub(messages[i % 4 + 1], "tile", "wall")))
        total = total + #line + string.byte(line, 1)
    end
    return total
end

local function game_grid()
    local walls, xs, ys = {}, {}, {}
    for i = 0, 4095 do walls[i + 1] = (i * 17 + 11) % 23 == 0 end
    for i = 0, 239 do xs[i + 1], ys[i + 1] = i % 64, i % 32 end
    local collisions = 0
    for _ = 1, 50 do
        for i = 0, 239 do
            local x = (xs[i + 1] + i % 5 + 1) % 64
            local y = (ys[i + 1] + i % 3 + 1) % 64
            if walls[y * 64 + x + 1] then
                collisions = collisions + 1
                xs[i + 1] = (xs[i + 1] + 63) % 64
            else
                xs[i + 1], ys[i + 1] = x, y
            end
        end
    end
    for i = 1, 240 do collisions = collisions + xs[i] + ys[i] * 64 end
    return collisions
end

local workloads = {
    numeric = numeric, structures = structures, packed = packed,
    particles = particles, garbage = garbage, streaming = streaming,
    dictionary = dictionary, arrays = arrays, calls = calls, closures = closures,
    strings = strings, game_grid = game_grid,
}
local name = arg[1] or "start"
local checksum = 0
if name ~= "start" then
    local workload = workloads[name]
    for _ = 1, tonumber(arg[2] or "1") do checksum = checksum + workload() end
end
print(checksum)
