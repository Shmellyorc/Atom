package main

import "math"

func integer(size, seed int) int {
	result := seed
	for i := range size {
		result = (result*33 + i*3 + seed) % 1000003
	}
	return result
}

func floating(size, seed int) int {
	result := float64(seed)
	for i := range size {
		result = result*0.5 + float64(i%129)*0.25
	}
	return int(math.Floor(result * 1024))
}

func mixed(size, seed int) int {
	result := 0.0
	for i := range size {
		value := (i + seed) % 257
		result += (float64(value)+0.5)/float64(i%7+1) + float64(value%11)
	}
	return int(math.Floor(result * 64))
}

func bitwise(size, seed int) int {
	result := seed
	for i := range size {
		result = ((result<<5 ^ result>>2) | (i & 7)) & 65535
	}
	return result
}

func conversions(size, seed int) int {
	total := 0
	for i := range size {
		narrow := int16((seed + i) % 20000)
		total += int(float64(narrow) * 2.0)
	}
	return total
}

func mathematics(size, seed int) int {
	result := 0.0
	for i := range size {
		x := float64((i+seed)%503 + 1)
		result += math.Sqrt(x) + math.Sin(x*0.125)
	}
	return int(math.Floor(result * 64))
}

func nextState(state int) int {
	return (state*25173 + 13849) % 65536
}

func gridFor(size int) []int {
	var grid []int
	for i := range size {
		grid = append(grid, i%251)
	}
	return grid
}

func update(grid []int, index, step int) {
	grid[index] = (grid[index] + step) % 251
}

func score(grid []int) int {
	total := 0
	for index, value := range grid {
		total += (index%7 + 1) * value
	}
	return total
}

func smallFor(size, seed int) int {
	grid := gridFor(16)
	for tick := range size {
		for slot := range 4 {
			update(grid, (tick+slot*3)%16, seed+slot)
		}
	}
	return score(grid)
}

func largeFor(size, seed int) int {
	grid := gridFor(16)
	for tick := range size * 4 {
		update(grid, (tick*3+(tick>>4)%16)%16, seed+tick%4)
	}
	return score(grid)
}

func nestedFor(size, seed int) int {
	grid := gridFor(64)
	for row := range size {
		for col := range 8 {
			index := (row*8 + col) % 64
			grid[index] = (grid[index] + row + col + seed) % 251
		}
	}
	return score(grid)
}

func whileLoop(size, seed int) int {
	grid := gridFor(16)
	index := 0
	for index < size {
		position := index * 3 % 16
		grid[position] = (grid[position] + index + seed) % 251
		index++
	}
	return score(grid)
}

func nestedWhile(size, seed int) int {
	grid := gridFor(64)
	row := 0
	for row < size {
		col := 0
		for col < 8 {
			index := (row*8 + col) % 64
			grid[index] = (grid[index] + row + col + seed) % 251
			col++
		}
		row++
	}
	return score(grid)
}

func rangeIter(size, seed int) int {
	grid := gridFor(16)
	index := 0
	for value := -seed; value < size-seed; value++ {
		position := index % 16
		grid[position] = (grid[position] + value + seed) % 251
		index++
	}
	return score(grid)
}

func arrayIter(size, seed int) int {
	grid := gridFor(size)
	for index, value := range grid {
		grid[index] = (value + seed) % 251
	}
	return score(grid)
}

func dictIter(size, seed int) int {
	grid := map[int]int{}
	for i := range size {
		grid[-i] = i % 251
	}
	total := 0
	for index, value := range grid {
		grid[index] = (value + seed) % 251
		total += ((-index)%7 + 1) * grid[index]
	}
	return total
}

func classify(value int) int {
	if value < 5 {
		return 2
	} else if value < 10 {
		return 3
	}
	return 7
}

func predictable(size, seed int) int {
	grid := gridFor(16)
	for i := range size {
		grid[i%16] += classify(((i >> 11) + seed) % 15)
	}
	return score(grid)
}

func unpredictable(size, seed int) int {
	grid := gridFor(16)
	state := seed
	for i := range size {
		state = nextState(state)
		grid[i%16] += classify(state % 15)
	}
	return score(grid)
}

func scan(values []int, start, target int) int {
	for offset := range len(values) {
		index := (start + offset) % len(values)
		if values[index] == target {
			return index
		}
	}
	return -1
}

func exits(size, seed int) int {
	values := gridFor(64)
	total := 0
	for i := range size {
		if (i+seed)%5 == 0 {
			continue
		}
		for candidate := range 64 {
			if candidate == (i+seed)%13 {
				total += scan(values, candidate, (i+seed)%64)
				break
			}
		}
	}
	return total
}

func mixedTypes(size, seed int) int {
	values := []any{seed, "coin", false, map[string]int{"score": seed + 1}, []int{seed + 2}}
	total := 0
	for i := range size {
		switch value := values[i%5].(type) {
		case int:
			total += value
		case string:
			total += len(value)
		case bool:
			total++
		case map[string]int:
			total += value["score"]
		case []int:
			total += value[0]
		}
	}
	return total
}
