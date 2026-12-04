package main

import (
	"fmt"
	"os"
	"runtime"
	"strconv"
	"time"
)

type workload func(size, seed int) int

func main() {
	name := os.Args[1]
	if name == "start" {
		fmt.Println("0 0 0 0")
		return
	}
	number := func(index int) int {
		value, err := strconv.Atoi(os.Args[index])
		if err != nil {
			panic(err)
		}
		return value
	}
	size, seed, warmups, repetitions := number(2), number(3), number(4), number(5)
	run := cases[name]
	if run == nil {
		panic("unknown workload: " + name)
	}
	for range warmups {
		run(size, seed)
	}
	var before, after runtime.MemStats
	runtime.ReadMemStats(&before)
	start := time.Now()
	var checksum int64
	for range repetitions {
		checksum += int64(run(size, seed))
	}
	elapsed := time.Since(start)
	runtime.ReadMemStats(&after)
	fmt.Printf("%d %.12f %d %d\n", checksum, elapsed.Seconds(),
		after.TotalAlloc-before.TotalAlloc, after.NumGC-before.NumGC)
}

var cases = map[string]workload{
	"integer": integer, "floating": floating, "mixed": mixed, "bitwise": bitwise,
	"conversions": conversions, "mathematics": mathematics,
	"small_for": smallFor, "large_for": largeFor, "nested_for": nestedFor, "while_loop": whileLoop,
	"nested_while": nestedWhile, "range_iter": rangeIter, "array_iter": arrayIter, "dict_iter": dictIter,
	"predictable": predictable, "unpredictable": unpredictable, "exits": exits, "mixed_types": mixedTypes,
	"direct": direct, "indirect": indirect, "recursion": recursion, "closure_create": closureCreate,
	"closure_invoke": closureInvoke, "methods": methods, "return_collection": returnCollection,
	"array_create": arrayCreate, "array_index": arrayIndex, "array_edit": arrayEdit, "dictionary_small": dictionarySmall,
	"dictionary_lookup": dictionaryLookup, "dictionary_edit": dictionaryEdit, "dictionary_nested": dictionaryNested,
	"hybrid": hybrid, "algorithms": algorithms, "short_lived": shortLived, "graph": graph, "cycles": cycles,
	"packed_i8": packedInteger[int8], "packed_i32": packedInteger[int32], "packed_i64": packedInteger[int64],
	"packed_f32": packedFloat[float32], "packed_f64": packedFloat[float64],
	"packed_records": packedRecords, "packed_bulk": packedBulk, "packed_allocations": packedAllocations,
	"ascii": ascii, "unicode": unicode, "text_pipeline": textPipeline, "string_keys": stringKeys,
	"binary_processing": binaryProcessing, "digest": digest, "json_parse": jsonParse, "json_roundtrip": jsonRoundtrip,
	"entities": entities, "inventory": inventory, "tiles": tiles, "pathfinding": pathfinding, "events": events,
	"channel": channel, "parallel": parallel,
}
