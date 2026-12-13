// Measure separate heap allocations with the same live width and checks as allocation.cc.
package main

import (
	"fmt"
	"os"
	"runtime"
	"strconv"
	"sync"
	"time"
)

type value [4]uint64

func run(width, rounds int, reuse bool) time.Duration {
	values := make([]*value, width)
	var elapsed time.Duration
	for r := 0; r < rounds; r++ {
		start := time.Now()
		for i := range values {
			v := uint64(r + i + 1)
			if reuse && r > 0 {
				*values[i] = value{v, v + 1, v + 2, v + 3}
			} else {
				values[i] = &value{v, v + 1, v + 2, v + 3}
			}
		}
		elapsed += time.Since(start)
		for i, v := range values {
			for k := range v {
				if v[k] != uint64(r+i+1+k) {
					panic("value mismatch")
				}
			}
		}
		if !reuse || r+1 == rounds {
			clear(values)
		}
	}
	return elapsed
}

func main() {
	workers, _ := strconv.Atoi(os.Args[1])
	width, _ := strconv.Atoi(os.Args[2])
	rounds, _ := strconv.Atoi(os.Args[3])
	samples := make([]time.Duration, workers)
	var jobs sync.WaitGroup
	start := time.Now()
	for i := range samples {
		jobs.Add(1)
		go func(index int) {
			defer jobs.Done()
			samples[index] = run(width, rounds, len(os.Args) > 4 && os.Args[4] == "reuse")
		}(i)
	}
	jobs.Wait()
	runtime.GC()
	elapsed := time.Since(start)
	var allocation time.Duration
	for _, sample := range samples {
		allocation += sample
	}
	var stats runtime.MemStats
	runtime.ReadMemStats(&stats)
	fmt.Printf("%.9f %.9f %d\n", elapsed.Seconds(), allocation.Seconds(), stats.NumGC)
}
