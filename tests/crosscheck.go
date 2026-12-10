// Cross-validate fjson's rendered text against Go's standard library.
// Reads bits<TAB>text lines (from crossgen), parses the text with strconv, and
// checks that it round-trips to the exact original bits.  Layout differences
// (Go's [-5,21] vs the task's [-6,20]) are allowed: only the numeric value
// must match, which exact bit equality enforces.
package main

import (
	"bufio"
	"fmt"
	"math"
	"os"
	"strconv"
	"strings"
)

func main() {
	if len(os.Args) < 2 {
		fmt.Fprintln(os.Stderr, "usage: crosscheck d64|f32 < lines")
		os.Exit(2)
	}
	is64 := os.Args[1] == "d64"
	sc := bufio.NewScanner(os.Stdin)
	sc.Buffer(make([]byte, 1024*1024), 1024*1024)
	var checked, bad int
	for sc.Scan() {
		line := sc.Text()
		idx := strings.IndexByte(line, '\t')
		if idx < 0 {
			continue
		}
		bitsStr, text := line[:idx], line[idx+1:]
		checked++
		if is64 {
			var want uint64
			fmt.Sscanf(bitsStr, "%016x", &want)
			f, err := strconv.ParseFloat(text, 64)
			if err != nil || math.Float64bits(f) != want {
				bad++
				if bad <= 10 {
					fmt.Printf("D64 MISMATCH bits=%s text=%s parsed=%016x\n",
						bitsStr, text, math.Float64bits(f))
				}
			}
		} else {
			var want uint32
			fmt.Sscanf(bitsStr, "%08x", &want)
			f, err := strconv.ParseFloat(text, 32)
			if err != nil || math.Float32bits(float32(f)) != want {
				bad++
				if bad <= 10 {
					fmt.Printf("F32 MISMATCH bits=%s text=%s parsed=%08x\n",
						bitsStr, text, math.Float32bits(float32(f)))
				}
			}
		}
	}
	if err := sc.Err(); err != nil {
		fmt.Fprintln(os.Stderr, err)
		os.Exit(1)
	}
	fmt.Printf("%s: checked=%d mismatches=%d\n", os.Args[1], checked, bad)
	if bad != 0 {
		os.Exit(1)
	}
}
