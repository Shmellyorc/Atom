package main

import (
	"fmt"
	"os"
	"strconv"
	"strings"
)

func numeric() int64 {
	integer, real := int64(0), 0.0
	for n := int64(0); n < 400000; n++ {
		integer = (integer*33 + n) % 1000003
		real += 0.25
	}
	return integer + int64(real)
}

func structures() int64 {
	values := []int64{2, 3, 5, 7, 11}
	lookup := map[string]int64{"left": 4, "right": 6}
	total := int64(0)
	add := func(n int64) { total += n }
	for n := range 250000 {
		key := "left"
		if n%2 != 0 {
			key = "right"
		}
		add(values[n%5] + lookup[key])
	}
	return total
}

func packed() int64 {
	data := make([]float64, 100000)
	for i := range data {
		data[i] = float64(i%512) * 0.25
	}
	sum := 0.0
	for range 5 {
		for _, value := range data {
			sum += value
		}
	}
	return int64(sum)
}

func particles() int64 {
	type particle struct{ x, y, dx, dy float64 }
	data := make([]particle, 2000)
	for i := range data {
		data[i] = particle{float64(i), float64(i % 100), 0.5, 1.5}
	}
	for range 50 {
		for i := range data {
			data[i].x += data[i].dx
			data[i].y += data[i].dy
		}
	}
	sum := 0.0
	for _, p := range data {
		sum += p.x + p.y
	}
	return int64(sum)
}

type node struct {
	value int64
	next  *node
}

func garbage() int64 {
	const batch = 64
	var recent [batch]*node
	sum := int64(0)
	for i := range 75000 {
		item := &node{value: int64(i)}
		item.next = item
		recent[i%batch] = item
		sum += recent[i%batch].next.value
	}
	return sum
}

func streaming() int64 {
	items := make(chan int64)
	go func() {
		defer close(items)
		for i := int64(0); i < 50000; i++ {
			items <- i
		}
	}()
	sum := int64(0)
	for value := range items {
		sum += value
	}
	return sum
}

func dictionary() int64 {
	keys := make([]string, 256)
	items := make(map[string]int64)
	for i := range keys {
		keys[i] = "tile-" + strconv.Itoa(i)
		items[keys[i]] = int64(i)
	}
	total := int64(0)
	for i := range 100000 {
		key := keys[(i*13)%256]
		items[key]++
		total += items[key]
	}
	return total
}

func arrays() int64 {
	values := []int64{}
	for i := range 40000 {
		values = append(values, int64(i%251))
	}
	total := int64(0)
	for i := range 40000 {
		index := (i * 17) % 40000
		values[index] += 2
		total += values[index]
	}
	return total
}

func callLeft(value int) int64  { return int64(value*3 + 1) }
func callRight(value int) int64 { return int64(value*5 + 2) }

func calls() int64 {
	operations := [2]func(int) int64{callLeft, callRight}
	total := int64(0)
	for i := range 100000 {
		total += operations[i%2](i % 1000)
	}
	return total
}

func counter(value int64) func(int64) int64 {
	return func(step int64) int64 { value += step; return value }
}

func closures() int64 {
	counters := make([]func(int64) int64, 2000)
	for i := range counters {
		counters[i] = counter(int64(i))
	}
	total := int64(0)
	for i := range 100000 {
		total += counters[i%2000](int64(i%5 + 1))
	}
	return total
}

func textProcessing() int64 {
	messages := [...]string{"tile:tile:coin", "coin:tile:door", "door:tile:door", "wall:coin:tile"}
	total := int64(0)
	for i := range 20000 {
		line := strings.ToUpper(strings.ReplaceAll(messages[i%4], "tile", "wall"))
		total += int64(len(line) + int(line[0]))
	}
	return total
}

func gameGrid() int64 {
	var walls [4096]bool
	var xs, ys [240]int
	for i := range walls {
		walls[i] = (i*17+11)%23 == 0
	}
	for i := range xs {
		xs[i], ys[i] = i%64, i%32
	}
	collisions := int64(0)
	for range 50 {
		for i := range xs {
			x, y := (xs[i]+i%5+1)%64, (ys[i]+i%3+1)%64
			if walls[y*64+x] {
				collisions++
				xs[i] = (xs[i] + 63) % 64
			} else {
				xs[i], ys[i] = x, y
			}
		}
	}
	for i := range xs {
		collisions += int64(xs[i] + ys[i]*64)
	}
	return collisions
}

func main() {
	if len(os.Args) == 1 || os.Args[1] == "start" {
		fmt.Println(0)
		return
	}
	workloads := map[string]func() int64{
		"numeric": numeric, "structures": structures, "packed": packed,
		"particles": particles, "garbage": garbage, "streaming": streaming,
		"dictionary": dictionary, "arrays": arrays, "calls": calls, "closures": closures,
		"strings": textProcessing, "game_grid": gameGrid,
	}
	repetitions := 1
	if len(os.Args) > 2 {
		var err error
		repetitions, err = strconv.Atoi(os.Args[2])
		if err != nil || repetitions < 1 {
			panic("expected positive repetitions")
		}
	}
	workload := workloads[os.Args[1]]
	checksum := int64(0)
	for range repetitions {
		checksum += workload()
	}
	fmt.Println(checksum)
}
