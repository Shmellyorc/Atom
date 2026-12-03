"""Reference workloads for the local language benchmarks."""
from array import array
import sys


def numeric():
    integer, real = 0, 0.0
    for n in range(400000):
        integer = (integer * 33 + n) % 1000003
        real += 0.25
    return integer + int(real)


def structures():
    values = [2, 3, 5, 7, 11]
    lookup = {"left": 4, "right": 6}
    total = 0

    def add(n):
        nonlocal total
        total += n

    for n in range(250000):
        key = "right" if n % 2 else "left"
        add(values[n % 5] + lookup[key])
    return total


def packed():
    data = array("d", ((i % 512) * 0.25 for i in range(100000)))
    result = 0.0
    for _ in range(5):
        for value in data:
            result += value
    return int(result)


def particles():
    data = array("d")
    for i in range(2000):
        data.extend((i, i % 100, 0.5, 1.5))
    for _ in range(50):
        for i in range(0, len(data), 4):
            data[i] += data[i + 2]
            data[i + 1] += data[i + 3]
    return int(sum(data[i] + data[i + 1] for i in range(0, len(data), 4)))


def garbage():
    total = 0
    for i in range(75000):
        node = {"value": i}
        node["next"] = node
        total += node["next"]["value"]
    return total


def streaming():
    def values():
        for i in range(50000):
            yield i

    total = 0
    for value in values():
        total += value
    return total


def dictionary():
    keys = [f"tile-{i}" for i in range(256)]
    items = {key: i for i, key in enumerate(keys)}
    total = 0
    for i in range(100000):
        key = keys[(i * 13) % 256]
        items[key] += 1
        total += items[key]
    return total


def arrays():
    values = []
    for i in range(40000):
        values.append(i % 251)
    total = 0
    for i in range(40000):
        index = (i * 17) % 40000
        values[index] += 2
        total += values[index]
    return total


def call_left(value):
    return value * 3 + 1


def call_right(value):
    return value * 5 + 2


def calls():
    operations = [call_left, call_right]
    total = 0
    for i in range(100000):
        total += operations[i % 2](i % 1000)
    return total


def counter(value):
    def update(step):
        nonlocal value
        value += step
        return value
    return update


def closures():
    counters = [counter(i) for i in range(2000)]
    total = 0
    for i in range(100000):
        total += counters[i % 2000](i % 5 + 1)
    return total


def strings():
    messages = ["tile:tile:coin", "coin:tile:door", "door:tile:door", "wall:coin:tile"]
    total = 0
    for i in range(20000):
        line = messages[i % 4].replace("tile", "wall").upper()
        total += len(line) + ord(line[0])
    return total


def game_grid():
    walls = [(i * 17 + 11) % 23 == 0 for i in range(4096)]
    xs = [i % 64 for i in range(240)]
    ys = [i % 32 for i in range(240)]
    collisions = 0
    for _ in range(50):
        for i in range(240):
            x = (xs[i] + i % 5 + 1) % 64
            y = (ys[i] + i % 3 + 1) % 64
            if walls[y * 64 + x]:
                collisions += 1
                xs[i] = (xs[i] + 63) % 64
            else:
                xs[i], ys[i] = x, y
    for i in range(240):
        collisions += xs[i] + ys[i] * 64
    return collisions


workloads = {
    "numeric": numeric, "structures": structures, "packed": packed,
    "particles": particles, "garbage": garbage, "streaming": streaming,
    "dictionary": dictionary, "arrays": arrays, "calls": calls, "closures": closures,
    "strings": strings, "game_grid": game_grid,
}
name = sys.argv[1] if len(sys.argv) > 1 else "start"
checksum = 0
if name != "start":
    workload = workloads[name]
    for _ in range(int(sys.argv[2]) if len(sys.argv) > 2 else 1):
        checksum += workload()
print(checksum)
