local cases, library_path = ...
local ffi = require("ffi")
local bit = require("bit")

function cases.bitwise(n, seed)
    local value = seed
    for i = 0, n - 1 do
        value = bit.band(bit.bor(bit.bxor(bit.lshift(value, 5), bit.rshift(value, 2)), bit.band(i, 7)), 65535)
    end
    return value
end

local function integer_array(kind, n, seed)
    local values = ffi.new(kind, n)
    for i = 0, n - 1 do values[i] = (i + seed) % 101 end
    for i = 0, n - 1 do
        local index = (i * 13 + seed) % n
        values[index] = (tonumber(values[index]) + 1) % 101
    end
    local total = 0
    for i = 0, n - 1 do total = total + tonumber(values[i]) end
    return total
end

local function float_array(kind, n, seed)
    local values = ffi.new(kind, n)
    for i = 0, n - 1 do values[i] = ((i + seed) % 101) * 0.25 end
    local total = 0
    for i = 0, n - 1 do
        local index = (i * 13 + seed) % n
        values[index] = values[index] + 0.5
        total = total + values[index]
    end
    for i = 0, n - 1 do total = total + values[i] end
    return total * 4
end

function cases.packed_i8(n, seed) return integer_array("int8_t[?]", n, seed) end
function cases.packed_i32(n, seed) return integer_array("int32_t[?]", n, seed) end
function cases.packed_i64(n, seed) return integer_array("int64_t[?]", n, seed) end
function cases.packed_f32(n, seed) return float_array("float[?]", n, seed) end
function cases.packed_f64(n, seed) return float_array("double[?]", n, seed) end

ffi.cdef[[
typedef struct { double x, y; } Vector;
typedef struct { Vector position, velocity; } Particle;
typedef struct { int32_t x, y; } Pair;
int64_t bench_step(int64_t value);
int64_t bench_weighted(int64_t a, int64_t b, int64_t c, int64_t d);
Pair bench_shift(Pair value, int32_t delta);
int64_t bench_fill(int32_t *out, int64_t count, int64_t start);
int64_t bench_invoke(int64_t (*callback)(int64_t), int64_t value);
]]

function cases.packed_records(n, seed)
    local particles = ffi.new("Particle[?]", n)
    for i = 0, n - 1 do
        local particle = particles[i]
        particle.position.x, particle.position.y = (i + seed) % 127, i % 23
        particle.velocity.x, particle.velocity.y = 0.5, 1.25
    end
    for _ = 1, 8 do
        for i = 0, n - 1 do
            local particle = particles[i]
            particle.position.x = particle.position.x + particle.velocity.x
            particle.position.y = particle.position.y + particle.velocity.y
        end
    end
    local view = ffi.cast("Particle *", particles)
    local duplicate = ffi.new("Particle[?]", n)
    ffi.copy(duplicate, view, ffi.sizeof(particles))
    local total = 0
    for i = 0, n - 1 do total = total + duplicate[i].position.x + duplicate[i].position.y end
    return total * 4
end

function cases.ffi_scalar(n, seed)
    local library = ffi.load(library_path)
    local step = library.bench_step
    local value = seed
    for _ = 1, n do value = step(value) end
    return tonumber(value)
end

function cases.ffi_arguments(n, seed)
    local library = ffi.load(library_path)
    local weighted = library.bench_weighted
    local total = 0
    for i = 0, n - 1 do total = total + tonumber(weighted(i, seed, i % 7, 3)) end
    return total
end

function cases.ffi_record(n, seed)
    local library = ffi.load(library_path)
    local shift = library.bench_shift
    local point = ffi.new("Pair", seed, seed + 1)
    local total = 0
    for i = 0, n - 1 do
        local value = shift(point, i % 127)
        total = total + value.x + value.y
    end
    return total
end

function cases.ffi_pointer(n, seed)
    local library = ffi.load(library_path)
    local fill = library.bench_fill
    local storage = ffi.new("int32_t[16]")
    local address = ffi.cast("int32_t *", storage)
    local total = 0
    for i = 0, n - 1 do total = total + tonumber(fill(address, 16, (i + seed) % 127)) + storage[i % 16] end
    return total
end

function cases.ffi_callback(n, seed)
    local library = ffi.load(library_path)
    local invoke = library.bench_invoke
    jit.off(cases.ffi_callback)
    local callback = ffi.cast("int64_t(*)(int64_t)", function(value) return value * 3 + 1 end)
    local total = 0
    for i = 0, n - 1 do total = total + tonumber(invoke(callback, i + seed)) end
    callback:free()
    return total
end
