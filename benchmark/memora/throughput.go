// Shared-heap atomic publication benchmark with the same checks as throughput.cc.
package main

import (
	"fmt"
	"os"
	"runtime"
	"strconv"
	"sync"
	"sync/atomic"
	"time"
)

type node struct {
	value uint64
	links [2]atomic.Pointer[node]
}

func publish(count, retained int, shared *node) uint64 {
	anchors := make([]*node, retained)
	for i := range anchors {
		anchors[i] = &node{value: uint64(i)}
	}
	if shared != nil {
		anchors = []*node{shared}
		retained = 1
	}
	var sum uint64
	for i := 1; i <= count; i++ {
		anchor := anchors[i&(retained-1)]
		v := uint64(i)
		if shared != nil {
			v = 1
		}
		item := &node{value: v}
		anchor.links[0].Store(item)
		sum += anchor.links[0].Load().value
	}
	runtime.KeepAlive(anchors)
	return sum
}

func main() {
	workers, _ := strconv.Atoi(os.Args[1])
	count, _ := strconv.Atoi(os.Args[2])
	retained, _ := strconv.Atoi(os.Args[3])
	if workers < 1 || count < 1 || retained < 0 || retained&(retained-1) != 0 {
		panic("bad arguments")
	}
	results := make([]uint64, workers)
	var jobs sync.WaitGroup
	var shared *node
	if retained == 0 {
		shared = &node{}
	}
	start := time.Now()
	for i := range results {
		jobs.Add(1)
		go func(index int) { defer jobs.Done(); results[index] = publish(count, retained, shared) }(i)
	}
	jobs.Wait()
	shared = nil
	runtime.GC()
	elapsed := time.Since(start)
	want := uint64(count) * uint64(count+1) / 2
	if retained == 0 {
		want = uint64(count)
	}
	for _, sum := range results {
		if sum != want {
			panic("checksum")
		}
	}
	var stats runtime.MemStats
	runtime.ReadMemStats(&stats)
	var pause uint64
	for _, v := range stats.PauseNs {
		if v > pause {
			pause = v
		}
	}
	fmt.Printf("%.6f %d %d %d\n", elapsed.Seconds(), stats.NumGC, stats.HeapSys, pause)
}
