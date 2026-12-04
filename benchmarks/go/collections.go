package main

import (
	"slices"
	"strconv"
)

func zero() int            { return 3 }
func one(value int) int    { return value*3 + 1 }
func other(value int) int  { return value*5 + 2 }
func many(a, b, c int) int { return a + b*c }

func direct(size, seed int) int {
	total := 0
	for i := range size {
		total += many(zero(), one((i+seed)%251), i%7)
	}
	return total
}

func indirect(size, seed int) int {
	calls := []func(int) int{one, other}
	total := 0
	for i := range size {
		total += calls[(i+seed)%2]((i + seed) % 251)
	}
	return total
}

func recursiveValue(depth, seed int) int {
	if depth == 0 {
		return seed
	}
	return recursiveValue(depth-1, seed) + depth
}

func recursion(size, seed int) int {
	total := 0
	for i := range size {
		total += recursiveValue((i+seed)%13, seed)
	}
	return total
}

func makeCounter(value int) func(int) int {
	return func(delta int) int {
		value += delta
		return value
	}
}

func closureCreate(size, seed int) int {
	var counters []func(int) int
	for i := range size {
		counters = append(counters, makeCounter(i+seed))
	}
	return counters[0](1) + counters[size-1](2) + len(counters)
}

func closureInvoke(size, seed int) int {
	var counters []func(int) int
	for i := range 16 {
		counters = append(counters, makeCounter(i+seed))
	}
	total := 0
	for i := range size {
		total += counters[i%16](i%5 + 1)
	}
	return total
}

func advance(self map[string]any, weight int) int {
	score := self["score"].(int) + weight
	self["score"] = score
	return score
}

func methods(size, seed int) int {
	entity := map[string]any{"score": seed, "advance": advance}
	total := 0
	for i := range size {
		total += entity["advance"].(func(map[string]any, int) int)(entity, i%5+1)
	}
	return total
}

func makePair(value int) []int {
	return []int{value, value + 1}
}

func returnCollection(size, seed int) int {
	total := 0
	for i := range size {
		pair := makePair(i + seed)
		total += pair[0] + pair[1]
	}
	return total
}

func arrayCreate(size, seed int) int {
	total := 0
	for i := range size {
		values := []int{i, seed, i + seed, i - seed}
		total += values[2] + len(values)
	}
	return total
}

func arrayIndex(size, seed int) int {
	var values []int
	for i := range size {
		values = append(values, (i+seed)%251)
	}
	state, total := seed, 0
	for i := range size {
		state = nextState(state)
		index := state % size
		values[index] = (values[index] + values[i]) % 251
		total += values[index]
	}
	return total
}

func arrayEdit(size, seed int) int {
	var values []int
	for i := range size {
		values = append(values, i+seed)
	}
	total := 0
	for i := range size {
		index := (i + seed) % 32
		values = slices.Insert(values, index, seed+i)
		total += values[index+1]
		values = slices.Delete(values, index+1, index+2)
	}
	return total + len(values) + values[0]
}

func dictionarySmall(size, seed int) int {
	total := 0
	for i := range size {
		item := map[string]int{"name": i + seed, "stock": i % 7}
		item["stock"] += seed
		total += item["name"] + item["stock"]
	}
	return total
}

func dictionaryLookup(size, seed int) int {
	items := map[string]int{}
	var keys []string
	for i := range size {
		key := "item-" + strconv.Itoa(i)
		items[key] = i + seed
		keys = append(keys, key)
	}
	total := 0
	for i := range size * 4 {
		key := keys[(i*13+seed)%size]
		items[key]++
		total += items[key]
	}
	return total
}

func dictionaryEdit(size, seed int) int {
	items := map[int]int{}
	for i := range size {
		items[-i] = i + seed
	}
	total := 0
	for i := range size {
		total += items[-i]
		delete(items, -i)
		items[-(size + i)] = i % 251
	}
	return total + len(items) + items[-(size+size-1)]
}

func dictionaryNested(size, seed int) int {
	root := map[string]map[int]map[string]int{"items": {}}
	for i := range size {
		root["items"][-i] = map[string]int{"stock": i, "price": (seed + i) % 31}
	}
	total := 0
	for i := range size {
		item := root["items"][-((i*13 + seed) % size)]
		total += item["stock"] * item["price"]
	}
	return total
}

func hybrid(size, seed int) int {
	values := map[any]int{0: seed, "count": seed, "unit": 3}
	for i := range size {
		values[i+1] = i + seed
		values["count"] += i % values["unit"]
	}
	result := map[any]int{}
	for key, value := range values {
		result[key] = value
	}
	return result["count"] + result[size] + len(result)
}

func algorithms(size, seed int) int {
	var values []int
	for i := range size {
		values = append(values, ((size-i)*13+seed)%251)
	}
	sorted := slices.Clone(values)
	slices.Sort(sorted)
	var mapped, filtered []int
	for _, value := range sorted {
		mapped = append(mapped, value*2)
	}
	for _, value := range mapped {
		if value%3 == 0 {
			filtered = append(filtered, value)
		}
	}
	total := 0
	for _, value := range filtered {
		total += value
	}
	return total + sorted[0] + sorted[size-1]
}

var lastRow []int

func shortLived(size, seed int) int {
	total := 0
	for i := range size {
		row := []int{i, seed, i + seed}
		lastRow = row
		total += row[2]
	}
	lastRow = nil
	return total
}

type node struct {
	value             int
	left, right, next *node
}

func tree(value, levels int) *node {
	if levels == 0 {
		return &node{value: value}
	}
	return &node{left: tree(value*2, levels-1), right: tree(value*2+1, levels-1)}
}

func treeSum(branch *node, levels int) int {
	if levels == 0 {
		return branch.value
	}
	return treeSum(branch.left, levels-1) + treeSum(branch.right, levels-1)
}

func graph(size, seed int) int {
	var roots []*node
	for i := range size {
		roots = append(roots, tree(i+seed, 4))
	}
	total := 0
	for _, root := range roots {
		total += treeSum(root, 4)
	}
	return total
}

func cycles(size, seed int) int {
	var ring [64]*node
	total := 0
	for i := range size {
		row := &node{value: i + seed}
		row.next = row
		ring[i%64] = row
		total += row.next.value
	}
	for _, row := range ring {
		if row != nil {
			total += row.value
		}
	}
	return total
}
