package main

import (
	"bufio"
	"encoding/json"
	"fmt"
	"io"
	"net/http"
	"os"
	"os/exec"
	"path/filepath"
	"sort"
	"strconv"
	"strings"
	"sync"
)

type Record struct {
	Id       int64  `json:"id"`
	Amount   int64  `json:"amount"`
	Category string `json:"category"`
}

func must(e error) {
	if e != nil {
		panic(e)
	}
}
func num(s string) int64 { n, e := strconv.ParseInt(s, 10, 64); must(e); return n }
func primes(n int64) int64 {
	var count int64
	for k := int64(2); k < n; k++ {
		prime := true
		for d := int64(2); d*d <= k; d++ {
			if k%d == 0 {
				prime = false
				break
			}
		}
		if prime {
			count++
		}
	}
	return count
}
func main() {
	mode := os.Args[1]
	switch mode {
	case "json_small", "json_large":
		data, e := os.ReadFile(os.Args[2])
		must(e)
		var rows []Record
		must(json.Unmarshal(data, &rows))
		var sum int64
		for _, r := range rows {
			sum += r.Id + r.Amount + int64(len(r.Category))
		}
		fmt.Println(len(rows), sum)
	case "csv":
		f, e := os.Open(os.Args[2])
		must(e)
		defer f.Close()
		s := bufio.NewScanner(f)
		var count, sum int64
		for s.Scan() {
			if s.Text() == "" {
				continue
			}
			parts := strings.Split(s.Text(), ",")
			sum += num(parts[0]) + num(parts[1]) + int64(len(parts[2]))
			count++
		}
		must(s.Err())
		fmt.Println(count, sum)
	case "wordfreq":
		f, e := os.Open(os.Args[2])
		must(e)
		defer f.Close()
		s := bufio.NewScanner(f)
		s.Split(bufio.ScanWords)
		counts := map[string]int64{}
		for s.Scan() {
			counts[s.Text()]++
		}
		must(s.Err())
		keys := make([]string, 0, len(counts))
		for k := range counts {
			keys = append(keys, k)
		}
		sort.Slice(keys, func(i, j int) bool {
			if counts[keys[i]] == counts[keys[j]] {
				return keys[i] < keys[j]
			}
			return counts[keys[i]] > counts[keys[j]]
		})
		for _, k := range keys[:20] {
			fmt.Println(k, counts[k])
		}
	case "dirwalk":
		var count, bytes int64
		must(filepath.WalkDir(os.Args[2], func(path string, d os.DirEntry, e error) error {
			if e != nil {
				return e
			}
			if d.Type().IsRegular() {
				s, e := d.Info()
				if e != nil {
					return e
				}
				count++
				bytes += s.Size()
			}
			return nil
		}))
		fmt.Println(count, bytes)
	case "strbuild":
		var s strings.Builder
		for i := 0; i < 500000; i++ {
			s.WriteString("line-")
			s.WriteString(strconv.Itoa(i))
			s.WriteString("-abcdefghijklmnopqrstuvwxyz0123456789\n")
		}
		a := s.String()
		fmt.Println(len(a), a[:6], a[len(a)-5:len(a)-1])
	case "mapheavy":
		values := map[string]int64{}
		for i := int64(0); i < 1000000; i++ {
			values["key-"+strconv.FormatInt(i, 10)] = i*3 + 1
		}
		var sum int64
		for i := int64(0); i < 1000000; i++ {
			sum += values["key-"+strconv.FormatInt(i, 10)]
		}
		fmt.Println(len(values), sum)
	case "subproc":
		var sum int64
		for i := 0; i < 200; i++ {
			out, e := exec.Command("/bin/echo", strconv.Itoa(i)).Output()
			must(e)
			sum += num(strings.TrimSpace(string(out)))
		}
		fmt.Println(sum)
	case "http":
		var wg sync.WaitGroup
		var sums [8]int64
		client := &http.Client{Transport: &http.Transport{MaxIdleConnsPerHost: 8}}
		for w := 0; w < 8; w++ {
			wg.Add(1)
			go func(w int) {
				defer wg.Done()
				for i := w; i < 500; i += 8 {
					res, e := client.Get(os.Args[2] + "/" + strconv.Itoa(i))
					must(e)
					body, e := io.ReadAll(res.Body)
					must(e)
					must(res.Body.Close())
					if res.StatusCode != 200 {
						panic("bad status")
					}
					sums[w] += num(string(body))
				}
			}(w)
		}
		wg.Wait()
		var sum int64
		for _, v := range sums {
			sum += v
		}
		fmt.Println(sum)
	case "cpu_conc":
		var wg sync.WaitGroup
		var sums [8]int64
		for w := 0; w < 8; w++ {
			wg.Add(1)
			go func(w int) { defer wg.Done(); sums[w] = primes(150000 + int64(w)*1000) }(w)
		}
		wg.Wait()
		var sum int64
		for _, v := range sums {
			sum += v
		}
		fmt.Println(sum)
	default:
		panic("unknown workload")
	}
}
