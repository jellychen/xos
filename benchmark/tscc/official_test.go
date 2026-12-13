// Package comparison runs inside the official typescript-go module so it can
// use the release's own test splitter, parser, source positions and traversal.
package comparison

import (
	"bufio"
	"bytes"
	"context"
	"encoding/csv"
	"fmt"
	"io/fs"
	"os"
	"os/exec"
	"path/filepath"
	"strconv"
	"strings"
	"sync"
	"testing"
	"time"

	"github.com/microsoft/typescript-go/internal/ast"
	"github.com/microsoft/typescript-go/internal/binder"
	"github.com/microsoft/typescript-go/internal/core"
	"github.com/microsoft/typescript-go/internal/parser"
	"github.com/microsoft/typescript-go/internal/repo"
	"github.com/microsoft/typescript-go/internal/scanner"
	"github.com/microsoft/typescript-go/internal/testrunner"
	"github.com/microsoft/typescript-go/internal/testutil/fixtures"
	"github.com/microsoft/typescript-go/internal/tspath"
)

type unit struct{ suite, path, name, source string }

// compare walks the official tree in preorder. Ordered child counts make
// this encoding unambiguous, including missing nodes and empty children.
func compare(u unit) (row []string) {
	row = []string{u.suite, u.path, u.name, "error", "", "", "", "", "", ""}
	defer func() {
		if failure := recover(); failure != nil {
			row[3] = "error"
			row[6] = fmt.Sprint(failure)
		}
	}()
	kind := core.GetScriptKindFromFileName(u.name)
	if kind == core.ScriptKindUnknown || kind == core.ScriptKindJSON {
		row[3] = "auxiliary"
		return
	}
	name := "/" + filepath.Base(strings.ReplaceAll(u.name, "\\", "/"))
	file := parser.ParseSourceFile(ast.SourceFileParseOptions{FileName: name, Path: tspath.Path(name)}, u.source, kind)
	row[9] = strconv.Itoa(len(file.Diagnostics()))

	ctx, cancel := context.WithTimeout(context.Background(), 15*time.Second)
	defer cancel()
	cmd := exec.CommandContext(ctx, os.Getenv("TSCC_PROBE"), name, "--ast")
	cmd.Stdin = strings.NewReader(u.source)
	output, err := cmd.Output()
	if err != nil {
		row[3] = "probe-error"
		row[6] = err.Error()
		if ctx.Err() != nil {
			row[6] = ctx.Err().Error()
		} else if exit, ok := err.(*exec.ExitError); ok {
			row[6] += " " + string(exit.Stderr)
		}
		return
	}
	// The sync API exposes a bound tree. Preserve both strict comparisons
	// so flags added by the binder remain visible in the report.
	unbound, bound, found := bytes.Cut(output, []byte("BOUND\n"))
	if !found {
		panic("missing pre-bind syntax records")
	}
	// Syntax diagnostics are shared by both snapshots. Keep every diagnostic.
	if start := bytes.Index(bound, []byte("\nD ")); start >= 0 {
		unbound = append(bytes.Clone(unbound), bound[start+1:]...)
	}
	raw := make([]string, 7)
	compareTree(file, unbound, raw)
	row[7], row[8] = raw[3], raw[6]
	binder.BindSourceFile(file)
	compareTree(file, bound, row)
	return
}

func compareTree(file *ast.SourceFile, output []byte, row []string) {
	pos := file.GetPositionMap().UTF8ToUTF16
	input := bufio.NewScanner(bytes.NewReader(output))
	count, mismatch := 0, 0
	check := func(expected string) {
		actual := "<missing>"
		if input.Scan() {
			actual = input.Text()
		}
		if actual != expected {
			mismatch++
			if mismatch == 1 {
				row[6] = fmt.Sprintf("record %d expected %s got %s", count, expected, actual)
			}
		}
	}
	var visit func(*ast.Node) bool
	visit = func(n *ast.Node) bool {
		children := 0
		n.ForEachChild(func(*ast.Node) bool { children++; return false })
		start := scanner.GetTokenPosOfNode(n, file, false)
		check(fmt.Sprintf("A %d %d %d %d %d %d", n.Kind, pos(n.Pos()), pos(start), pos(n.End()), n.Flags, children))
		count++
		n.ForEachChild(visit)
		return false
	}
	visit(file.AsNode())
	row[4] = strconv.Itoa(count)
	row[3] = "match"
	if mismatch > 0 {
		row[3] = "ast-diff"
	}
	for _, d := range file.Diagnostics() {
		check(fmt.Sprintf("D %d %d %d", d.Code(), pos(d.Pos()), pos(d.End())))
	}
	for input.Scan() {
		if strings.HasPrefix(input.Text(), "A ") {
			row[3] = "ast-diff"
		}
		mismatch++
		if row[6] == "" {
			row[6] = "extra record " + input.Text()
		}
	}
	if input.Err() != nil {
		panic(input.Err())
	}
	if mismatch > 0 && row[3] == "match" {
		row[3] = "diagnostic-diff"
	}
	row[5] = strconv.Itoa(mismatch)
	return
}

// TestOfficial compares every source unit, continuing after differences so
// the final CSV also accounts for failures, timeouts and non-source fixtures.
func TestOfficial(t *testing.T) {
	out, err := os.Create(os.Getenv("TSCC_REPORT"))
	if err != nil {
		t.Fatal(err)
	}
	defer out.Close()
	writer := csv.NewWriter(out)
	writer.Write([]string{"suite", "fixture", "unit", "result", "nodes", "differences", "first_difference", "unbound_result", "unbound_first_difference", "expected_diagnostics"})
	jobs := make(chan unit, 32)
	var mu sync.Mutex
	var workers sync.WaitGroup
	failed, total := 0, 0
	for range 4 {
		workers.Go(func() {
			for u := range jobs {
				row := compare(u)
				mu.Lock()
				total++
				if row[3] != "auxiliary" && (row[3] != "match" || row[7] != "match") {
					failed++
				}
				writer.Write(row)
				if total%100 == 0 {
					writer.Flush()
				}
				mu.Unlock()
			}
		})
	}
	for _, f := range fixtures.BenchFixtures {
		jobs <- unit{"BenchmarkParse", f.Name(), f.Name(), f.ReadFile(t)}
	}
	for _, root := range []string{repo.TestDataPath(), repo.TypeScriptSubmodulePath()} {
		for _, suite := range []string{"compiler", "conformance"} {
			dir := filepath.Join(root, "tests/cases", suite)
			err := filepath.WalkDir(dir, func(path string, d fs.DirEntry, err error) error {
				if err != nil || d.IsDir() {
					return err
				}
				data, err := os.ReadFile(path)
				if err != nil {
					return err
				}
				rel, err := filepath.Rel(root, path)
				if err != nil {
					return err
				}
				units, _, _, _, err := testrunner.ParseTestFilesAndSymlinks(string(data), path, func(name, source string, _ map[string]string) (unit, error) {
					return unit{filepath.Base(root) + "/" + suite, rel, name, source}, nil
				})
				if err != nil {
					return err
				}
				if len(units) == 0 {
					return fmt.Errorf("no units in %s", path)
				}
				for _, u := range units {
					jobs <- u
				}
				return nil
			})
			if err != nil {
				t.Fatal(err)
			}
		}
	}
	close(jobs)
	workers.Wait()
	writer.Flush()
	if err := writer.Error(); err != nil {
		t.Fatal(err)
	}
	if failed != 0 {
		t.Errorf("%d differences or errors across %d units", failed, total)
	}
}
