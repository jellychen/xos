// Time explicit collections of the same retained cyclic graph as mark.cc.
package main

import (
	"fmt"
	"os"
	"runtime"
	"strconv"
	"time"
)

type node struct {
	value      uint64
	next, back *node
}

func main() {
	count, _ := strconv.Atoi(os.Args[1])
	depth, _ := strconv.Atoi(os.Args[2])
	rounds, _ := strconv.Atoi(os.Args[3])
	roots := make([]*node, count)
	for i := range roots {
		roots[i] = &node{value: uint64(i)}
	}
	for i, root := range roots {
		tail := root
		for j := 1; j < depth; j++ {
			tail.next = &node{value: uint64(i + j), back: root}
			tail = tail.next
		}
	}
	runtime.GC()
	runtime.GC()
	var before, after runtime.MemStats
	runtime.ReadMemStats(&before)
	start := time.Now()
	for i := 0; i < rounds; i++ {
		runtime.GC()
	}
	elapsed := time.Since(start)
	runtime.ReadMemStats(&after)
	for i, root := range roots {
		tail := root
		for j := 1; j < depth; j++ {
			tail = tail.next
			if tail.value != uint64(i+j) || tail.back != root {
				panic("corrupted graph")
			}
		}
		if tail.next != nil {
			panic("extra edge")
		}
	}
	runtime.KeepAlive(roots)
	fmt.Printf("%.9f %d 0 0\n", elapsed.Seconds(), after.NumGC-before.NumGC)
}
