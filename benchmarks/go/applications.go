package main

import (
	"crypto/sha256"
	"encoding/base64"
	"encoding/hex"
	"encoding/json"
	"fmt"
	"math"
	"slices"
	"strconv"
	"strings"
	"sync"
)

func packedInteger[T int8 | int32 | int64](size, seed int) int {
	values := make([]T, size)
	for i := range values {
		values[i] = T((i + seed) % 101)
	}
	for i := range size {
		index := (i*13 + seed) % size
		values[index] = (values[index] + 1) % 101
	}
	total := 0
	for _, value := range values {
		total += int(value)
	}
	return total
}

func packedFloat[T float32 | float64](size, seed int) int {
	values := make([]T, size)
	for i := range values {
		values[i] = T((i+seed)%101) * 0.25
	}
	total := 0.0
	for i := range size {
		index := (i*13 + seed) % size
		values[index] += 0.5
		total += float64(values[index])
	}
	for _, value := range values {
		total += float64(value)
	}
	return int(total * 4)
}

func packedRecords(size, seed int) int {
	type vector struct{ x, y float64 }
	type particle struct{ position, velocity vector }
	particles := make([]particle, size)
	for i := range particles {
		particles[i] = particle{vector{float64((i + seed) % 127), float64(i % 23)}, vector{0.5, 1.25}}
	}
	for range 8 {
		for i := range particles {
			item := &particles[i]
			item.position.x += item.velocity.x
			item.position.y += item.velocity.y
		}
	}
	view := particles[:size]
	duplicate := slices.Clone(view)
	total := 0.0
	for _, item := range duplicate {
		total += item.position.x + item.position.y
	}
	return int(total * 4)
}

func packedBulk(size, seed int) int {
	data := make([]byte, size)
	for i := range data {
		data[i] = byte((i + seed) % 251)
	}
	decoded, err := hex.DecodeString(hex.EncodeToString(data))
	if err != nil {
		panic(err)
	}
	total := len(decoded)
	for _, value := range decoded {
		total += int(value)
	}
	return total
}

func packedAllocations(size, seed int) int {
	var ring [16]*[64]uint16
	total := 0
	for i := range size {
		block := new([64]uint16)
		block[i%64] = uint16((i + seed) % 16384)
		ring[i%16] = block
		total += int(block[i%64])
	}
	for _, block := range ring {
		total += int(block[0])
	}
	return total
}

func ascii(size, seed int) int {
	messages := []string{"tile:tile:coin", "coin:tile:door", "door:tile:door", "wall:coin:tile"}
	total := 0
	for i := range size {
		replaced := strings.ReplaceAll(messages[(i+seed)%4], "tile", "wall")
		total += len(replaced) + int(replaced[0])
	}
	return total
}

func unicode(size, seed int) int {
	labels := []string{"café", "日本語", "☕ café", "λambda"}
	total := 0
	for i := range size {
		for _, character := range labels[(i+seed)%4] {
			total += int(character)
		}
	}
	return total
}

func textPipeline(size, seed int) int {
	total := 0
	for i := range size {
		line := "user-" + fmt.Sprintf("id:%d:ready", (i+seed)%127)
		fields := strings.Split(line, ":")
		joined := strings.Join(fields, "/")
		if joined[:7] == "user-id" {
			total += strings.IndexByte(joined, 'y') + len(joined)
		}
	}
	return total
}

func stringKeys(size, seed int) int {
	labels := map[string]int{}
	for i := range 128 {
		labels["user-"+strconv.Itoa(i)] = i + seed
	}
	total := 0
	for i := range size {
		total += labels["user-"+strconv.Itoa((i*13+seed)%128)]
	}
	return total
}

func binaryProcessing(size, seed int) int {
	data := make([]byte, size)
	for i := range data {
		data[i] = byte((i + seed) % 256)
	}
	decoded, err := base64.StdEncoding.DecodeString(base64.StdEncoding.EncodeToString(data))
	if err != nil {
		panic(err)
	}
	total := 0
	for _, value := range decoded {
		total += int(value)
	}
	return total
}

func digest(size, seed int) int {
	payload := []byte("entity:" + strconv.Itoa(seed) + ":status:active")
	total := 0
	for i := range size {
		payload[0] = byte(i % 256)
		checksum := sha256.Sum256(payload)
		total += int(checksum[0]) + int(checksum[31])
	}
	return total
}

func decode(data []byte) map[string]any {
	var parsed map[string]any
	if err := json.Unmarshal(data, &parsed); err != nil {
		panic(err)
	}
	return parsed
}

func payload(seed int) []byte {
	return fmt.Appendf(nil, `{"zone": %d, "items":[{"id":7,"price":19},{"id":8,"price":31}], "active":true}`, seed)
}

func itemAt(document map[string]any, index int) map[string]any {
	return document["items"].([]any)[index].(map[string]any)
}

func jsonParse(size, seed int) int {
	data := payload(seed)
	total := 0
	for i := range size {
		config := decode(data)
		item := itemAt(config, i%2)
		total += int(config["zone"].(float64) + item["id"].(float64)*item["price"].(float64))
	}
	return total
}

func jsonRoundtrip(size, seed int) int {
	data := payload(seed)
	total := 0
	for i := range size {
		config := decode(data)
		item := itemAt(config, i%2)
		item["price"] = item["price"].(float64) + float64(i%11)
		updated, err := json.Marshal(config)
		if err != nil {
			panic(err)
		}
		config = decode(updated)
		total += int(config["zone"].(float64) + itemAt(config, i%2)["price"].(float64))
	}
	return total
}

func entities(size, seed int) int {
	var world []map[string]int
	for id := range size {
		world = append(world, map[string]int{"id": id, "x": (id + seed) % 64, "y": id % 32, "health": 50 + id%17, "kind": id % 3})
	}
	for tick := range 8 {
		for _, unit := range world {
			switch unit["kind"] {
			case 0:
				unit["x"] = (unit["x"] + tick + 1) % 64
			case 1:
				unit["y"] = (unit["y"] + 3) % 32
			default:
				unit["health"]--
			}
		}
	}
	total := 0
	for _, unit := range world {
		total += unit["id"] + unit["health"] + unit["x"] + unit["y"]*64
	}
	return total
}

func inventory(size, seed int) int {
	stock, prices := map[string]int{}, map[string]int{}
	var keys []string
	for i := range 128 {
		sku := "sku-" + strconv.Itoa(i)
		keys = append(keys, sku)
		stock[sku], prices[sku] = 10+i%7, 1+i%31
	}
	revenue, state := 0, seed
	for range size * 8 {
		state = nextState(state)
		sku := keys[(state>>8)%128]
		quantity := stock[sku]
		if quantity > 0 && state%7 < 5 {
			stock[sku] = quantity - 1
			revenue += prices[sku]
		} else {
			stock[sku] = quantity + 3
		}
	}
	for sku, quantity := range stock {
		revenue += quantity * prices[sku]
	}
	return revenue
}

func tiles(size, seed int) int {
	var walls []bool
	for i := range 4096 {
		walls = append(walls, (i*17+seed)%23 == 0)
	}
	var units [][]int
	for i := range size {
		units = append(units, []int{i % 64, (i + seed) % 64})
	}
	total := 0
	for frame := range 12 {
		for i, unit := range units {
			x, y := (unit[0]+i%5+1)%64, (unit[1]+frame%3+1)%64
			if walls[y*64+x] {
				total++
				unit[0] = (unit[0] + 63) % 64
			} else {
				unit[0], unit[1] = x, y
			}
		}
	}
	for _, unit := range units {
		total += unit[0] + unit[1]*64
	}
	return total
}

type cell struct{ position, distance int }

func distance(grid []bool, start, goal int) int {
	seen := make([]bool, 256)
	queue := []cell{{start, 0}}
	seen[start] = true
	visit := func(position, steps int) {
		if !grid[position] && !seen[position] {
			seen[position] = true
			queue = append(queue, cell{position, steps})
		}
	}
	for head := 0; head < len(queue); head++ {
		current := queue[head]
		position, steps := current.position, current.distance+1
		if position == goal {
			return current.distance
		}
		if position%16 > 0 {
			visit(position-1, steps)
		}
		if position%16 < 15 {
			visit(position+1, steps)
		}
		if position >= 16 {
			visit(position-16, steps)
		}
		if position < 240 {
			visit(position+16, steps)
		}
	}
	return -1
}

func pathfinding(size, seed int) int {
	var grid []bool
	for i := range 256 {
		grid = append(grid, (i*17+seed)%13 == 0)
	}
	total := 0
	for i := range size >> 3 {
		start, goal := (i*17+seed)%256, (i*37+seed+89)%256
		grid[start], grid[goal] = false, false
		total += distance(grid, start, goal)
	}
	return total
}

type appState map[string]any
type handler func(appState, int)

func addScore(state appState, value int) { state["score"] = state["score"].(int) + value }
func addBonus(state appState, value int) { state["score"] = state["score"].(int) + value*2 }
func updateEnergy(state appState, value int) {
	state["energy"] = (state["energy"].(float64) + float64(value)*0.25) * 0.5
}

func events(size, seed int) int {
	state := appState{"score": seed, "energy": 0.0}
	handlers := map[string][]handler{"score": {addScore, addBonus}, "energy": {updateEnergy, addScore}}
	names := []string{"score", "energy"}
	for i := range size * 8 {
		message := map[string]any{"kind": names[(i+seed)%2], "value": (i*7 + seed) % 127}
		for _, handler := range handlers[message["kind"].(string)] {
			handler(state, message["value"].(int))
		}
	}
	return state["score"].(int) + int(math.Floor(state["energy"].(float64)*1024))
}

func channel(size, seed int) int {
	type message struct{ id, score int }
	queue := make(chan message, 32)
	worker := make(chan int)
	go func() {
		for i := range size {
			queue <- message{i, (i + seed) % 251}
		}
		close(queue)
		worker <- size
	}()
	total := 0
	for i := range size {
		value, open := <-queue
		if !open || value.id != i {
			panic("invalid message")
		}
		total += value.score
	}
	if _, open := <-queue; open {
		panic("channel was not drained")
	}
	return total + <-worker
}

func parallel(size, seed int) int {
	var chunks [][]int
	for i := range 4 {
		var chunk []int
		for j := range size {
			chunk = append(chunk, (i*size+j+seed)%251)
		}
		chunks = append(chunks, chunk)
	}
	var workers sync.WaitGroup
	var results [4]int
	for i, chunk := range chunks {
		isolated := append([]int(nil), chunk...)
		workers.Go(func() {
			total := 0
			for _, value := range isolated {
				total += value * value
			}
			results[i] = total
		})
	}
	workers.Wait()
	total := 0
	for _, result := range results {
		total += result
	}
	return total
}
