// Per-tier PDF sweep benchmark for gocorepdfengine (Go counterpart of
// blood/bench_pdf.py). Same CLI and output line shape as the Blood binary:
//
//	benchpdf bench <tier> <iters> <cache|nocache> <comply|nocomply>
//	benchpdf pdf <tier> <out.pdf> [nocomply]
//
// Seeds mirror bench.go: cached active 43 / HFT 44, nocache 42+iteration.
package main

import (
	"fmt"
	"os"
	"strconv"
	"time"

	"github.com/chinmay/gocorepdfengine/engine/font"
	"github.com/chinmay/gocorepdfengine/engine/model"
	"github.com/chinmay/gocorepdfengine/engine/render"
)

func tierFile(tier string) string {
	switch tier {
	case "active":
		return "active_trader.json"
	case "hft":
		return "hft_algo.json"
	default:
		return "retail_investor.json"
	}
}

func tradeCount(tier string) int {
	switch tier {
	case "active":
		return 40
	case "hft":
		return 2000
	default:
		return 0
	}
}

func cachedSeed(tier string) int64 {
	switch tier {
	case "active":
		return 43
	case "hft":
		return 44
	default:
		return 42
	}
}

func resolvePath(file string) string {
	for _, cand := range []string{
		file,
		"../sampledata/zerodha/" + file,
		"sampledata/zerodha/" + file,
		"../../sampledata/zerodha/" + file,
	} {
		if _, err := os.Stat(cand); err == nil {
			return cand
		}
	}
	return file
}

func loadBase(tier string) (*model.ContractNote, error) {
	return model.LoadJSON(resolvePath(tierFile(tier)))
}

func prepare(base *model.ContractNote, tier string, seed int64) *model.ContractNote {
	n := base.Clone()
	if c := tradeCount(tier); c > 0 {
		n.ExpandTrades(c, seed)
	}
	return n
}

func checksumBytes(pdf []byte) uint64 {
	acc := uint64(len(pdf))
	for i := 0; i < len(pdf); i += 997 {
		acc += uint64(pdf[i])
	}
	return acc
}

func benchCmd(args []string) int {
	if len(args) < 5 {
		fmt.Fprintln(os.Stderr, "usage: benchpdf bench <tier> <iters> <cache|nocache> <comply|nocomply>")
		return 2
	}
	tier := args[1]
	iters64, err := strconv.Atoi(args[2])
	if err != nil || iters64 <= 0 {
		fmt.Fprintln(os.Stderr, "error: malformed input")
		return 1
	}
	cacheMode := args[3]
	mode := args[4]
	compliant := mode == "comply"
	reg := font.NewRegistry()
	opts := render.Options{Compliant: compliant, Registry: reg}

	start := time.Now()
	base, err := loadBase(tier)
	if err != nil {
		fmt.Fprintln(os.Stderr, "error:", err)
		return 1
	}
	var checksum uint64
	if cacheMode == "cache" {
		prepared := prepare(base, tier, cachedSeed(tier))
		for i := 0; i < iters64; i++ {
			pdf, err := render.PDF(prepared, opts)
			if err != nil {
				fmt.Fprintln(os.Stderr, "error:", err)
				return 1
			}
			checksum += checksumBytes(pdf)
		}
	} else {
		seed := int64(42)
		for i := 0; i < iters64; i++ {
			note := prepare(base, tier, seed)
			pdf, err := render.PDF(note, opts)
			if err != nil {
				fmt.Fprintln(os.Stderr, "error:", err)
				return 1
			}
			checksum += checksumBytes(pdf)
			seed++
		}
	}
	elapsed := time.Since(start)
	totalMs := float64(elapsed.Nanoseconds()) / 1e6
	ops := float64(iters64) / elapsed.Seconds()
	fmt.Printf("bench tier=%s iters=%d total_ms=%f ops_per_sec=%f checksum=%d %s %s\n",
		tier, iters64, totalMs, ops, checksum, cacheMode, mode)
	return 0
}

func pdfCmd(args []string) int {
	if len(args) < 3 {
		fmt.Fprintln(os.Stderr, "usage: benchpdf pdf <tier> <out.pdf> [nocomply]")
		return 2
	}
	tier := args[1]
	out := args[2]
	compliant := true
	if len(args) >= 4 && args[3] == "nocomply" {
		compliant = false
	}
	base, err := loadBase(tier)
	if err != nil {
		fmt.Fprintln(os.Stderr, "error:", err)
		return 1
	}
	note := prepare(base, tier, cachedSeed(tier))
	reg := font.NewRegistry()
	pdf, err := render.PDF(note, render.Options{Compliant: compliant, Registry: reg})
	if err != nil {
		fmt.Fprintln(os.Stderr, "error:", err)
		return 1
	}
	if err := os.WriteFile(out, pdf, 0o644); err != nil {
		fmt.Fprintln(os.Stderr, "error:", err)
		return 1
	}
	fmt.Printf("saved %s (%d bytes)\n", out, len(pdf))
	return 0
}

func main() {
	if len(os.Args) < 2 {
		fmt.Fprintln(os.Stderr, "usage: benchpdf <bench|pdf> ...")
		os.Exit(2)
	}
	switch os.Args[1] {
	case "bench":
		os.Exit(benchCmd(os.Args[1:]))
	case "pdf":
		os.Exit(pdfCmd(os.Args[1:]))
	default:
		fmt.Fprintln(os.Stderr, "usage: benchpdf <bench|pdf> ...")
		os.Exit(2)
	}
}
