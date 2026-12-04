local floor = math.floor
local cases = {}

local function next_state(value)
    return (value * 25173 + 13849) % 65536
end

function cases.integer(n, seed)
    local value = seed
    for i = 0, n - 1 do value = (value * 33 + i * 3 + seed) % 1000003 end
    return value
end

function cases.floating(n, seed)
    local value = seed + 0.0
    for i = 0, n - 1 do value = value * 0.5 + (i % 129) * 0.25 end
    return floor(value * 1024)
end

function cases.mixed(n, seed)
    local total = 0.0
    for i = 0, n - 1 do
        local value = (i + seed) % 257
        total = total + (value + 0.5) / (i % 7 + 1) + value % 11
    end
    return floor(total * 64)
end

function cases.mathematics(n, seed)
    local total = 0.0
    for i = 0, n - 1 do
        local x = (i + seed) % 503 + 1
        total = total + (math.sqrt(x) + math.sin(x * 0.125))
    end
    return floor(total * 64)
end

local function grid_for(n)
    local grid = {}
    for i = 0, n - 1 do grid[i + 1] = i % 251 end
    return grid
end

local function update(grid, index, step)
    grid[index + 1] = (grid[index + 1] + step) % 251
end

local function score(grid)
    local total = 0
    for i, value in ipairs(grid) do total = total + ((i - 1) % 7 + 1) * value end
    return total
end

function cases.small_for(n, seed)
    local grid = grid_for(16)
    for i = 0, n - 1 do
        for slot = 0, 3 do update(grid, (i + slot * 3) % 16, seed + slot) end
    end
    return score(grid)
end

function cases.large_for(n, seed)
    local grid = grid_for(16)
    for i = 0, n * 4 - 1 do
        update(grid, (i * 3 + floor(i / 16) % 16) % 16, seed + i % 4)
    end
    return score(grid)
end

function cases.nested_for(n, seed)
    local grid = grid_for(64)
    for row = 0, n - 1 do
        for col = 0, 7 do
            local index = (row * 8 + col) % 64 + 1
            grid[index] = (grid[index] + row + col + seed) % 251
        end
    end
    return score(grid)
end

function cases.while_loop(n, seed)
    local grid = grid_for(16)
    local index = 0
    while index < n do
        local position = (index * 3) % 16 + 1
        grid[position] = (grid[position] + index + seed) % 251
        index = index + 1
    end
    return score(grid)
end

function cases.nested_while(n, seed)
    local grid = grid_for(64)
    local row = 0
    while row < n do
        local col = 0
        while col < 8 do
            local index = (row * 8 + col) % 64 + 1
            grid[index] = (grid[index] + row + col + seed) % 251
            col = col + 1
        end
        row = row + 1
    end
    return score(grid)
end

function cases.range_iter(n, seed)
    local grid = grid_for(16)
    local index = 0
    for value = -seed, n - seed - 1 do
        local position = index % 16 + 1
        grid[position] = (grid[position] + value + seed) % 251
        index = index + 1
    end
    return score(grid)
end

function cases.array_iter(n, seed)
    local grid = grid_for(n)
    for i, value in ipairs(grid) do grid[i] = (value + seed) % 251 end
    return score(grid)
end

function cases.dict_iter(n, seed)
    local grid = {}
    for i = 0, n - 1 do grid[-i] = i % 251 end
    local total = 0
    for key, value in pairs(grid) do
        grid[key] = (value + seed) % 251
        total = total + ((-key) % 7 + 1) * grid[key]
    end
    return total
end

local function classify(value)
    if value < 5 then return 2
    elseif value < 10 then return 3
    else return 7 end
end

function cases.predictable(n, seed)
    local grid = grid_for(16)
    for i = 0, n - 1 do
        local position = i % 16 + 1
        grid[position] = grid[position] + classify((floor(i / 2048) + seed) % 15)
    end
    return score(grid)
end

function cases.unpredictable(n, seed)
    local grid = grid_for(16)
    local state = seed
    for i = 0, n - 1 do
        state = next_state(state)
        local position = i % 16 + 1
        grid[position] = grid[position] + classify(state % 15)
    end
    return score(grid)
end

local function scan(values, start, target)
    for offset = 0, #values - 1 do
        local index = (start + offset) % #values
        if values[index + 1] == target then return index end
    end
    return -1
end

function cases.exits(n, seed)
    local values = grid_for(64)
    local total = 0
    for i = 0, n - 1 do
        if (i + seed) % 5 ~= 0 then
            for candidate = 0, 63 do
                if candidate == (i + seed) % 13 then
                    total = total + scan(values, candidate, (i + seed) % 64)
                    break
                end
            end
        end
    end
    return total
end

function cases.mixed_types(n, seed)
    local values = {seed, "coin", false, {score = seed + 1}, {seed + 2}}
    local total = 0
    for i = 0, n - 1 do
        local value = values[i % 5 + 1]
        local kind = type(value)
        if kind == "number" then total = total + value
        elseif kind == "string" then total = total + #value
        elseif kind == "boolean" then total = total + 1
        elseif value.score then total = total + value.score
        else total = total + value[1] end
    end
    return total
end

local function zero() return 3 end
local function one(value) return value * 3 + 1 end
local function other(value) return value * 5 + 2 end
local function many(a, b, c) return a + b * c end

function cases.direct(n, seed)
    local total = 0
    for i = 0, n - 1 do total = total + many(zero(), one((i + seed) % 251), i % 7) end
    return total
end

function cases.indirect(n, seed)
    local total = 0
    local calls = {one, other}
    for i = 0, n - 1 do total = total + calls[(i + seed) % 2 + 1]((i + seed) % 251) end
    return total
end

local function with_default(value, step)
    if step == nil then step = 7 end
    return value + step
end

local function variadic(value, ...)
    local items = {...}
    for _, item in ipairs(items) do value = value + item end
    return value
end

function cases.arguments(n, seed)
    local total = 0
    for i = 0, n - 1 do
        total = total + variadic(with_default((i + seed) % 251), i % 5, seed, 3)
    end
    return total
end

local function recursive_value(depth, seed)
    if depth == 0 then return seed end
    return recursive_value(depth - 1, seed) + depth
end

function cases.recursion(n, seed)
    local total = 0
    for i = 0, n - 1 do total = total + recursive_value((i + seed) % 13, seed) end
    return total
end

local function make_counter(value)
    return function(delta)
        value = value + delta
        return value
    end
end

function cases.closure_create(n, seed)
    local counters = {}
    for i = 0, n - 1 do counters[i + 1] = make_counter(i + seed) end
    return counters[1](1) + counters[n](2) + #counters
end

function cases.closure_invoke(n, seed)
    local counters = {}
    for i = 0, 15 do counters[i + 1] = make_counter(i + seed) end
    local total = 0
    for i = 0, n - 1 do total = total + counters[i % 16 + 1](i % 5 + 1) end
    return total
end

local function advance(self, weight)
    self.score = self.score + weight
    return self.score
end

function cases.methods(n, seed)
    local entity = {score = seed, advance = advance}
    local total = 0
    for i = 0, n - 1 do total = total + entity:advance(i % 5 + 1) end
    return total
end

local function make_pair(value)
    return {value, value + 1}
end

function cases.return_collection(n, seed)
    local total = 0
    for i = 0, n - 1 do
        local pair = make_pair(i + seed)
        total = total + pair[1] + pair[2]
    end
    return total
end

function cases.array_create(n, seed)
    local total = 0
    for i = 0, n - 1 do
        local values = {i, seed, i + seed, i - seed}
        total = total + values[3] + #values
    end
    return total
end

function cases.array_index(n, seed)
    local values = {}
    for i = 0, n - 1 do values[i + 1] = (i + seed) % 251 end
    local state, total = seed, 0
    for i = 0, n - 1 do
        state = next_state(state)
        local index = state % n + 1
        values[index] = (values[index] + values[i + 1]) % 251
        total = total + values[index]
    end
    return total
end

function cases.array_edit(n, seed)
    local values = {}
    for i = 0, n - 1 do values[i + 1] = i + seed end
    local total = 0
    for i = 0, n - 1 do
        local index = (i + seed) % 32 + 1
        table.insert(values, index, seed + i)
        total = total + table.remove(values, index + 1)
    end
    return total + #values + values[1]
end

function cases.dictionary_small(n, seed)
    local total = 0
    for i = 0, n - 1 do
        local item = {name = i + seed, stock = i % 7}
        item.stock = item.stock + seed
        total = total + item.name + item.stock
    end
    return total
end

function cases.dictionary_lookup(n, seed)
    local items, keys = {}, {}
    for i = 0, n - 1 do
        local key = "item-" .. i
        items[key] = i + seed
        keys[i + 1] = key
    end
    local total = 0
    for i = 0, n * 4 - 1 do
        local key = keys[(i * 13 + seed) % n + 1]
        items[key] = items[key] + 1
        total = total + items[key]
    end
    return total
end

function cases.dictionary_edit(n, seed)
    local items = {}
    for i = 0, n - 1 do items[-i] = i + seed end
    local total = 0
    for i = 0, n - 1 do
        total = total + items[-i]
        items[-i] = nil
        items[-(n + i)] = i % 251
    end
    local length = 0
    for _ in pairs(items) do length = length + 1 end
    return total + length + items[-(n + n - 1)]
end

function cases.dictionary_nested(n, seed)
    local root = {items = {}}
    for i = 0, n - 1 do root.items[-i] = {stock = i, price = (seed + i) % 31} end
    local total = 0
    for i = 0, n - 1 do
        local item = root.items[-((i * 13 + seed) % n)]
        total = total + item.stock * item.price
    end
    return total
end

function cases.hybrid(n, seed)
    local values = {seed, count = seed, unit = 3}
    for i = 0, n - 1 do
        values[#values + 1] = i + seed
        values.count = values.count + i % values.unit
    end
    local result, length = {}, 0
    for key, value in pairs(values) do
        result[key] = value
        length = length + 1
    end
    return result.count + result[n + 1] + length
end

local function doubled(value) return value * 2 end
local function selected(value) return value % 3 == 0 end
local function plus(total, value) return total + value end

function cases.algorithms(n, seed)
    local values, sorted, mapped, filtered = {}, {}, {}, {}
    for i = 0, n - 1 do values[i + 1] = ((n - i) * 13 + seed) % 251 end
    for i, value in ipairs(values) do sorted[i] = value end
    table.sort(sorted)
    for i, value in ipairs(sorted) do mapped[i] = doubled(value) end
    for _, value in ipairs(mapped) do
        if selected(value) then filtered[#filtered + 1] = value end
    end
    local total = 0
    for _, value in ipairs(filtered) do total = plus(total, value) end
    return total + sorted[1] + sorted[n]
end

function cases.ascii(n, seed)
    local messages = {"tile:tile:coin", "coin:tile:door", "door:tile:door", "wall:coin:tile"}
    local total = 0
    for i = 0, n - 1 do
        local replaced = messages[(i + seed) % 4 + 1]:gsub("tile", "wall")
        total = total + #replaced + replaced:byte(1)
    end
    return total
end

function cases.unicode(n, seed)
    local labels = {"café", "日本語", "☕ café", "λambda"}
    local total = 0
    for i = 0, n - 1 do
        for _, codepoint in utf8.codes(labels[(i + seed) % 4 + 1]) do
            total = total + codepoint
        end
    end
    return total
end

function cases.text_pipeline(n, seed)
    local total = 0
    for i = 0, n - 1 do
        local line = "user-" .. ("id:%d:ready"):format((i + seed) % 127)
        local fields = {}
        for field in line:gmatch("[^:]+") do fields[#fields + 1] = field end
        local joined = table.concat(fields, "/")
        if joined:sub(1, 7) == "user-id" then
            total = total + joined:find("y", 1, true) - 1 + #joined
        end
    end
    return total
end

function cases.string_keys(n, seed)
    local keys = {}
    for i = 0, 127 do keys["user-" .. i] = i + seed end
    local total = 0
    for i = 0, n - 1 do total = total + keys["user-" .. ((i * 13 + seed) % 128)] end
    return total
end

function cases.short_lived(n, seed)
    local total = 0
    for i = 0, n - 1 do
        local row = {i, seed, i + seed}
        total = total + row[3]
    end
    return total
end

local function tree(value, levels)
    if levels == 0 then return {value = value} end
    return {left = tree(value * 2, levels - 1), right = tree(value * 2 + 1, levels - 1)}
end

local function tree_sum(node, levels)
    if levels == 0 then return node.value end
    return tree_sum(node.left, levels - 1) + tree_sum(node.right, levels - 1)
end

function cases.graph(n, seed)
    local roots = {}
    for i = 0, n - 1 do roots[i + 1] = tree(i + seed, 4) end
    local total = 0
    for _, root in ipairs(roots) do total = total + tree_sum(root, 4) end
    return total
end

function cases.cycles(n, seed)
    local ring, total = {}, 0
    for i = 0, n - 1 do
        local node = {value = i + seed}
        node.next = node
        ring[i % 64 + 1] = node
        total = total + node.next.value
    end
    for _, node in ipairs(ring) do total = total + node.value end
    return total
end

local function sequence(n, seed)
    for i = 0, n - 1 do coroutine.yield((i + seed) % 251) end
    return seed
end

local function resume(routine, ...)
    local ok, value = coroutine.resume(routine, ...)
    assert(ok, value)
    return value
end

function cases.coroutine_create(n, seed)
    local routines = {}
    for i = 0, n - 1 do
        routines[i + 1] = {coroutine.create(sequence), 1, i + seed}
    end
    local routine = routines[n]
    return #routines + resume(routine[1], routine[2], routine[3])
end

function cases.coroutine_resume(n, seed)
    local source = coroutine.create(sequence)
    local total = resume(source, n, seed)
    for _ = 2, n do total = total + resume(source) end
    return total + resume(source)
end

function cases.coroutine_switch(n, seed)
    local first, second = coroutine.create(sequence), coroutine.create(sequence)
    local total = resume(first, n, seed) + resume(second, n, seed + 1)
    for _ = 2, n do
        total = total + resume(first) + resume(second)
    end
    return total + resume(first) + resume(second)
end

local function body(i, seed) return (i + seed) % 251 end

function cases.try_body(n, seed)
    local total = 0
    for i = 0, n - 1 do
        local ok, value = pcall(body, i, seed)
        assert(ok, value)
        total = total + value
    end
    return total
end

local function raise(i, seed) error((i + seed) % 251, 0) end

function cases.throw_catch(n, seed)
    local total = 0
    for i = 0, n - 1 do
        local ok, value = pcall(raise, i, seed)
        assert(not ok)
        total = total + value
    end
    return total
end

function cases.entities(n, seed)
    local world = {}
    for id = 0, n - 1 do
        world[id + 1] = {id = id, x = (id + seed) % 64, y = id % 32, health = 50 + id % 17, kind = id % 3}
    end
    for tick = 0, 7 do
        for _, unit in ipairs(world) do
            if unit.kind == 0 then unit.x = (unit.x + tick + 1) % 64
            elseif unit.kind == 1 then unit.y = (unit.y + 3) % 32
            else unit.health = unit.health - 1 end
        end
    end
    local total = 0
    for _, unit in ipairs(world) do total = total + unit.id + unit.health + unit.x + unit.y * 64 end
    return total
end

function cases.inventory(n, seed)
    local keys, stock, prices = {}, {}, {}
    for i = 0, 127 do
        local sku = "sku-" .. i
        keys[i + 1], stock[sku], prices[sku] = sku, 10 + i % 7, 1 + i % 31
    end
    local revenue, state = 0, seed
    for _ = 1, n * 8 do
        state = next_state(state)
        local sku = keys[floor(state / 256) % 128 + 1]
        local quantity = stock[sku]
        if quantity > 0 and state % 7 < 5 then
            stock[sku] = quantity - 1
            revenue = revenue + prices[sku]
        else
            stock[sku] = quantity + 3
        end
    end
    for sku, quantity in pairs(stock) do revenue = revenue + quantity * prices[sku] end
    return revenue
end

function cases.tiles(n, seed)
    local walls, units = {}, {}
    for i = 0, 4095 do walls[i + 1] = (i * 17 + seed) % 23 == 0 end
    for i = 0, n - 1 do units[i + 1] = {i % 64, (i + seed) % 64} end
    local total = 0
    for frame = 0, 11 do
        for i, unit in ipairs(units) do
            local x = (unit[1] + (i - 1) % 5 + 1) % 64
            local y = (unit[2] + frame % 3 + 1) % 64
            if walls[y * 64 + x + 1] then
                total = total + 1
                unit[1] = (unit[1] + 63) % 64
            else
                unit[1], unit[2] = x, y
            end
        end
    end
    for _, unit in ipairs(units) do total = total + unit[1] + unit[2] * 64 end
    return total
end

local function visit(queue, seen, grid, position, steps)
    if not grid[position + 1] and not seen[position + 1] then
        seen[position + 1] = true
        queue[#queue + 1] = {position, steps}
    end
end

local function distance(grid, start, goal)
    local seen, queue = {}, {{start, 0}}
    for i = 1, 256 do seen[i] = false end
    seen[start + 1] = true
    local head = 1
    while head <= #queue do
        local cell = queue[head]
        head = head + 1
        local position, step = cell[1], cell[2] + 1
        if position == goal then return cell[2] end
        if position % 16 > 0 then visit(queue, seen, grid, position - 1, step) end
        if position % 16 < 15 then visit(queue, seen, grid, position + 1, step) end
        if position >= 16 then visit(queue, seen, grid, position - 16, step) end
        if position < 240 then visit(queue, seen, grid, position + 16, step) end
    end
    return -1
end

function cases.pathfinding(n, seed)
    local grid = {}
    for i = 0, 255 do grid[i + 1] = (i * 17 + seed) % 13 == 0 end
    local total = 0
    for i = 0, floor(n / 8) - 1 do
        local start, goal = (i * 17 + seed) % 256, (i * 37 + seed + 89) % 256
        grid[start + 1], grid[goal + 1] = false, false
        total = total + distance(grid, start, goal)
    end
    return total
end

local function add_score(state, value) state.score = state.score + value end
local function add_bonus(state, value) state.score = state.score + value * 2 end
local function update_energy(state, value) state.energy = (state.energy + value * 0.25) * 0.5 end

function cases.events(n, seed)
    local state = {score = seed, energy = 0.0}
    local handlers = {score = {add_score, add_bonus}, energy = {update_energy, add_score}}
    local names = {"score", "energy"}
    for i = 0, n * 8 - 1 do
        local message = {kind = names[(i + seed) % 2 + 1], value = (i * 7 + seed) % 127}
        for _, handler in ipairs(handlers[message.kind]) do handler(state, message.value) end
    end
    return state.score + floor(state.energy * 1024)
end

if not jit then
    cases.bitwise = assert(load([[
        return function(n, seed)
            local value = seed
            for i = 0, n - 1 do
                value = (((value << 5) ~ (value >> 2)) | (i & 7)) & 65535
            end
            return value
        end
    ]]))()
end

local name = assert(arg[1])
if name == "start" then
    print("0 0 0 0")
    return
end
if not cases[name] and jit then
    assert(loadfile(arg[9]))(cases, arg[6])
end
local size, seed, warmups, repetitions = tonumber(arg[2]), tonumber(arg[3]), tonumber(arg[4]), tonumber(arg[5])
local operation = assert(cases[name], "unknown workload: " .. name)
local clock = assert(package.loadlib(arg[8], "luaopen_benchclock"))()
for _ = 1, warmups do operation(size, seed) end
local checksum = 0
local before = collectgarbage("count")
local started = clock()
for _ = 1, repetitions do checksum = checksum + operation(size, seed) end
local seconds = clock() - started
io.write(("%.0f %.12f %.0f 0\n"):format(checksum, seconds, (collectgarbage("count") - before) * 1024))
