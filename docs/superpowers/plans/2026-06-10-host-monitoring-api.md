# 主机监控 API Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Build a cross-platform (macOS/Linux/Windows) Go + Gin HTTP service in `api/` that exposes host metrics (CPU, memory, disk, network rate, uptime) as raw-number JSON at `GET /api/metrics`, with no auth, for the ESP32 firmware's 主机监控 page to consume.

**Architecture:** A background `Sampler` goroutine refreshes a full metrics `Snapshot` every interval (default 1s) using `gopsutil/v4`, storing it behind a `sync.RWMutex`. The Gin handler is a pure read of that cached snapshot, so requests never block on collection. Network throughput (Mbps) and CPU% are computed in the sampler from deltas between samples; the rate math is a pure, unit-tested function.

**Tech Stack:** Go 1.23+, `github.com/gin-gonic/gin`, `github.com/shirou/gopsutil/v4`. Module path `hostmon`. Go's built-in `testing` (TDD).

**Spec:** `docs/superpowers/specs/2026-06-10-host-monitoring-api-design.md`

---

## File Structure

```
api/
  .gitignore                       # ignore built binaries
  go.mod / go.sum                  # module hostmon
  main.go                          # flag/env parse, start sampler, wire router, graceful shutdown
  internal/collector/
    rate.go                        # pure: netSample, mbps(), computeRates()
    rate_test.go                   # unit tests for rate math
    collector.go                   # Snapshot + metric types, Sampler (New/Get/Run/sampleOnce)
    collector_test.go              # Get/set round-trip, zero-value
  internal/httpapi/
    handler.go                     # Provider interface, NewRouter()
    handler_test.go                # httptest: /api/metrics shape, /healthz
  README.md                        # build/run/cross-compile docs
```

Responsibilities are split by concern: `rate.go` is pure math (no deps), `collector.go` owns hardware sampling + caching, `httpapi` owns HTTP, `main.go` only wires them. Handler depends on a small `Provider` interface (not the concrete `Sampler`) so it is testable with a fake and never touches real hardware in tests.

---

### Task 1: Scaffold the Go module

**Files:**
- Create: `api/go.mod` (via `go mod init`)
- Create: `api/.gitignore`

- [ ] **Step 1: Create the module and directory layout**

Run from repo root:
```bash
mkdir -p api/internal/collector api/internal/httpapi
cd api && go mod init hostmon
```
Expected: creates `api/go.mod` with `module hostmon` and a `go 1.25` (or similar) line.

- [ ] **Step 2: Add dependencies**

Run from `api/`:
```bash
go get github.com/gin-gonic/gin@latest
go get github.com/shirou/gopsutil/v4@latest
```
Expected: `go.mod` now lists `github.com/gin-gonic/gin` and `github.com/shirou/gopsutil/v4`; `go.sum` is created.

- [ ] **Step 3: Create `api/.gitignore`**

```gitignore
# built binaries
/hostmon
/hostmon.exe
*.out
```

- [ ] **Step 4: Verify the module builds (empty)**

Run from `api/`:
```bash
go build ./...
```
Expected: no output, exit 0 (nothing to build yet, but module is valid).

- [ ] **Step 5: Commit**

```bash
cd .. && git add api/go.mod api/go.sum api/.gitignore
git commit -m "feat(api): scaffold hostmon go module with gin + gopsutil"
```

---

### Task 2: Network rate pure functions (TDD)

**Files:**
- Create: `api/internal/collector/rate.go`
- Test: `api/internal/collector/rate_test.go`

- [ ] **Step 1: Write the failing test**

Create `api/internal/collector/rate_test.go`:
```go
package collector

import "testing"

func TestMbps(t *testing.T) {
	tests := []struct {
		name       string
		curr, prev uint64
		dt         float64
		want       float64
	}{
		// 125000 bytes * 8 = 1_000_000 bits = 1 Mbps over 1s
		{"one megabit over one second", 125_000, 0, 1, 1.0},
		{"counter wrap returns zero", 50, 100, 1, 0},
		{"zero dt returns zero", 1_000_000, 0, 0, 0},
		{"negative dt returns zero", 1_000_000, 0, -1, 0},
	}
	for _, tt := range tests {
		t.Run(tt.name, func(t *testing.T) {
			if got := mbps(tt.curr, tt.prev, tt.dt); got != tt.want {
				t.Fatalf("mbps(%d,%d,%v) = %v, want %v", tt.curr, tt.prev, tt.dt, got, tt.want)
			}
		})
	}
}

func TestComputeRatesFirstSampleIsZero(t *testing.T) {
	prevInvalid := netSample{valid: false}
	curr := netSample{bytesSent: 1_000_000_000, bytesRecv: 1_000_000_000, valid: true}
	if up, down := computeRates(prevInvalid, curr, 1); up != 0 || down != 0 {
		t.Fatalf("first sample must report 0,0; got %v,%v", up, down)
	}
}

func TestComputeRatesNormal(t *testing.T) {
	prev := netSample{bytesSent: 0, bytesRecv: 0, valid: true}
	curr := netSample{bytesSent: 125_000, bytesRecv: 250_000, valid: true}
	up, down := computeRates(prev, curr, 1)
	if up != 1.0 || down != 2.0 {
		t.Fatalf("want up=1,down=2; got up=%v,down=%v", up, down)
	}
}
```

- [ ] **Step 2: Run test to verify it fails**

Run from `api/`:
```bash
go test ./internal/collector/ -run 'TestMbps|TestComputeRates' -v
```
Expected: FAIL — compile error, `undefined: mbps`, `undefined: netSample`, `undefined: computeRates`.

- [ ] **Step 3: Write minimal implementation**

Create `api/internal/collector/rate.go`:
```go
package collector

// netSample is a point-in-time read of aggregate network byte counters.
// valid is false before the first successful read.
type netSample struct {
	bytesSent uint64
	bytesRecv uint64
	valid     bool
}

// mbps converts a byte counter delta over dt seconds into megabits/second.
// Returns 0 on counter wrap/reset (curr < prev) or non-positive dt.
func mbps(curr, prev uint64, dt float64) float64 {
	if dt <= 0 || curr < prev {
		return 0
	}
	return float64(curr-prev) * 8 / dt / 1_000_000
}

// computeRates returns (upMbps, downMbps) between two samples over dt seconds.
// If prev is not yet valid (first sample) it returns 0,0.
func computeRates(prev, curr netSample, dt float64) (up, down float64) {
	if !prev.valid {
		return 0, 0
	}
	return mbps(curr.bytesSent, prev.bytesSent, dt), mbps(curr.bytesRecv, prev.bytesRecv, dt)
}
```

- [ ] **Step 4: Run test to verify it passes**

Run from `api/`:
```bash
go test ./internal/collector/ -run 'TestMbps|TestComputeRates' -v
```
Expected: PASS (all subtests ok).

- [ ] **Step 5: Commit**

```bash
cd .. && git add api/internal/collector/rate.go api/internal/collector/rate_test.go
git commit -m "feat(api): network rate pure functions with unit tests"
```

---

### Task 3: Snapshot types + Sampler

**Files:**
- Create: `api/internal/collector/collector.go`
- Test: `api/internal/collector/collector_test.go`

- [ ] **Step 1: Write the failing test**

Create `api/internal/collector/collector_test.go`:
```go
package collector

import (
	"testing"
	"time"
)

func TestNewSamplerStartsZero(t *testing.T) {
	s := New(time.Second)
	got := s.Get()
	if got.CollectedAt != 0 || got.CPU.Percent != 0 {
		t.Fatalf("new sampler should be zero-valued, got %+v", got)
	}
}

func TestSamplerGetReturnsStoredSnapshot(t *testing.T) {
	s := New(time.Second)
	var snap Snapshot
	snap.CPU.Percent = 42
	snap.Disk.Path = "/"
	snap.CollectedAt = 123
	s.set(snap)

	got := s.Get()
	if got.CPU.Percent != 42 || got.Disk.Path != "/" || got.CollectedAt != 123 {
		t.Fatalf("Get did not return stored snapshot, got %+v", got)
	}
}
```

- [ ] **Step 2: Run test to verify it fails**

Run from `api/`:
```bash
go test ./internal/collector/ -run 'TestNewSampler|TestSamplerGet' -v
```
Expected: FAIL — compile error, `undefined: New`, `undefined: Snapshot`, `s.set undefined`.

- [ ] **Step 3: Write minimal implementation**

Create `api/internal/collector/collector.go`:
```go
package collector

import (
	"context"
	"log"
	"runtime"
	"sync"
	"time"

	"github.com/shirou/gopsutil/v4/cpu"
	"github.com/shirou/gopsutil/v4/disk"
	"github.com/shirou/gopsutil/v4/host"
	"github.com/shirou/gopsutil/v4/mem"
	"github.com/shirou/gopsutil/v4/net"
)

// CPUMetrics is overall CPU usage and reported clock frequency.
type CPUMetrics struct {
	Percent float64 `json:"percent"`
	GHz     float64 `json:"ghz"`
}

// MemoryMetrics is RAM usage.
type MemoryMetrics struct {
	Percent    float64 `json:"percent"`
	UsedBytes  uint64  `json:"used_bytes"`
	TotalBytes uint64  `json:"total_bytes"`
}

// DiskMetrics is usage of the root/system partition.
type DiskMetrics struct {
	Percent    float64 `json:"percent"`
	UsedBytes  uint64  `json:"used_bytes"`
	TotalBytes uint64  `json:"total_bytes"`
	Path       string  `json:"path"`
}

// NetworkMetrics is instantaneous throughput in megabits/second.
type NetworkMetrics struct {
	UpMbps   float64 `json:"up_mbps"`
	DownMbps float64 `json:"down_mbps"`
}

// Snapshot is the full set of metrics captured at one instant.
type Snapshot struct {
	CPU           CPUMetrics     `json:"cpu"`
	Memory        MemoryMetrics  `json:"memory"`
	Disk          DiskMetrics    `json:"disk"`
	Network       NetworkMetrics `json:"network"`
	UptimeSeconds uint64         `json:"uptime_seconds"`
	CollectedAt   int64          `json:"collected_at"`
}

// Sampler periodically collects metrics and caches the latest Snapshot.
type Sampler struct {
	interval time.Duration

	mu   sync.RWMutex
	snap Snapshot

	prevNet netSample
}

// New returns a Sampler that will sample at the given interval.
func New(interval time.Duration) *Sampler {
	return &Sampler{interval: interval}
}

// Get returns the most recent snapshot. Safe for concurrent use.
func (s *Sampler) Get() Snapshot {
	s.mu.RLock()
	defer s.mu.RUnlock()
	return s.snap
}

func (s *Sampler) set(snap Snapshot) {
	s.mu.Lock()
	s.snap = snap
	s.mu.Unlock()
}

// rootPath is the partition whose usage represents "the disk" on this OS.
func rootPath() string {
	if runtime.GOOS == "windows" {
		return `C:\`
	}
	return "/"
}

// Run samples until ctx is cancelled. Blocks; call in a goroutine.
func (s *Sampler) Run(ctx context.Context) {
	s.sampleOnce() // prime so /api/metrics has data before the first tick
	ticker := time.NewTicker(s.interval)
	defer ticker.Stop()
	for {
		select {
		case <-ctx.Done():
			return
		case <-ticker.C:
			s.sampleOnce()
		}
	}
}

// sampleOnce collects all metrics once. On per-metric failure it logs and keeps
// the previous good value, so the response never breaks on a single failure.
func (s *Sampler) sampleOnce() {
	snap := s.Get() // start from last good values
	snap.CollectedAt = time.Now().Unix()

	if pcts, err := cpu.Percent(0, false); err != nil {
		log.Printf("collector: cpu percent: %v", err)
	} else if len(pcts) > 0 {
		snap.CPU.Percent = pcts[0]
	}

	if info, err := cpu.Info(); err != nil {
		log.Printf("collector: cpu info: %v", err)
	} else if len(info) > 0 {
		snap.CPU.GHz = info[0].Mhz / 1000.0
	}

	if vm, err := mem.VirtualMemory(); err != nil {
		log.Printf("collector: mem: %v", err)
	} else {
		snap.Memory.Percent = vm.UsedPercent
		snap.Memory.UsedBytes = vm.Used
		snap.Memory.TotalBytes = vm.Total
	}

	path := rootPath()
	if du, err := disk.Usage(path); err != nil {
		log.Printf("collector: disk: %v", err)
	} else {
		snap.Disk.Percent = du.UsedPercent
		snap.Disk.UsedBytes = du.Used
		snap.Disk.TotalBytes = du.Total
		snap.Disk.Path = path
	}

	if counters, err := net.IOCounters(false); err != nil {
		log.Printf("collector: net: %v", err)
	} else if len(counters) > 0 {
		curr := netSample{bytesSent: counters[0].BytesSent, bytesRecv: counters[0].BytesRecv, valid: true}
		up, down := computeRates(s.prevNet, curr, s.interval.Seconds())
		snap.Network.UpMbps = up
		snap.Network.DownMbps = down
		s.prevNet = curr
	}

	if up, err := host.Uptime(); err != nil {
		log.Printf("collector: uptime: %v", err)
	} else {
		snap.UptimeSeconds = up
	}

	s.set(snap)
}
```

- [ ] **Step 4: Run test to verify it passes**

Run from `api/`:
```bash
go test ./internal/collector/ -v
```
Expected: PASS — all collector tests (rate + sampler) green.

- [ ] **Step 5: Smoke-check real collection on this machine**

Run from `api/`:
```bash
go vet ./internal/collector/
```
Expected: no output, exit 0 (confirms gopsutil imports resolve and compile on this OS).

- [ ] **Step 6: Commit**

```bash
cd .. && git add api/internal/collector/collector.go api/internal/collector/collector_test.go
git commit -m "feat(api): gopsutil sampler with cached snapshot"
```

---

### Task 4: HTTP handler (TDD)

**Files:**
- Create: `api/internal/httpapi/handler.go`
- Test: `api/internal/httpapi/handler_test.go`

- [ ] **Step 1: Write the failing test**

Create `api/internal/httpapi/handler_test.go`:
```go
package httpapi

import (
	"encoding/json"
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"

	"github.com/gin-gonic/gin"

	"hostmon/internal/collector"
)

type fakeProvider struct{ snap collector.Snapshot }

func (f fakeProvider) Get() collector.Snapshot { return f.snap }

func TestMetricsEndpoint(t *testing.T) {
	gin.SetMode(gin.TestMode)

	var snap collector.Snapshot
	snap.CPU.Percent = 35.2
	snap.CPU.GHz = 2.11
	snap.Memory.Percent = 62
	snap.Memory.UsedBytes = 10522669056
	snap.Memory.TotalBytes = 17179869184
	snap.Disk.Path = "/"
	snap.Network.UpMbps = 12.5
	snap.Network.DownMbps = 38.6
	snap.UptimeSeconds = 477360
	snap.CollectedAt = 1749567600

	router := NewRouter(fakeProvider{snap: snap})
	req := httptest.NewRequest(http.MethodGet, "/api/metrics", nil)
	w := httptest.NewRecorder()
	router.ServeHTTP(w, req)

	if w.Code != http.StatusOK {
		t.Fatalf("status = %d, want 200", w.Code)
	}
	if ct := w.Header().Get("Content-Type"); !strings.HasPrefix(ct, "application/json") {
		t.Fatalf("content-type = %q, want application/json...", ct)
	}

	var got collector.Snapshot
	if err := json.Unmarshal(w.Body.Bytes(), &got); err != nil {
		t.Fatalf("response is not valid JSON: %v", err)
	}
	if got.CPU.GHz != 2.11 || got.Network.UpMbps != 12.5 ||
		got.Memory.TotalBytes != 17179869184 || got.UptimeSeconds != 477360 ||
		got.Disk.Path != "/" {
		t.Fatalf("JSON round-trip mismatch: %+v", got)
	}
}

func TestHealthz(t *testing.T) {
	gin.SetMode(gin.TestMode)
	router := NewRouter(fakeProvider{})
	req := httptest.NewRequest(http.MethodGet, "/healthz", nil)
	w := httptest.NewRecorder()
	router.ServeHTTP(w, req)

	if w.Code != http.StatusOK {
		t.Fatalf("status = %d, want 200", w.Code)
	}
	var body map[string]string
	if err := json.Unmarshal(w.Body.Bytes(), &body); err != nil || body["status"] != "ok" {
		t.Fatalf("healthz body = %q", w.Body.String())
	}
}
```

- [ ] **Step 2: Run test to verify it fails**

Run from `api/`:
```bash
go test ./internal/httpapi/ -v
```
Expected: FAIL — compile error, `undefined: NewRouter`.

- [ ] **Step 3: Write minimal implementation**

Create `api/internal/httpapi/handler.go`:
```go
package httpapi

import (
	"net/http"

	"github.com/gin-gonic/gin"

	"hostmon/internal/collector"
)

// Provider supplies the latest metrics snapshot. *collector.Sampler satisfies it.
type Provider interface {
	Get() collector.Snapshot
}

// NewRouter builds the gin engine serving the metrics API. No auth.
func NewRouter(p Provider) *gin.Engine {
	r := gin.New()
	r.Use(gin.Recovery())

	r.GET("/api/metrics", func(c *gin.Context) {
		c.JSON(http.StatusOK, p.Get())
	})
	r.GET("/healthz", func(c *gin.Context) {
		c.JSON(http.StatusOK, gin.H{"status": "ok"})
	})
	return r
}
```

- [ ] **Step 4: Run test to verify it passes**

Run from `api/`:
```bash
go test ./internal/httpapi/ -v
```
Expected: PASS — `TestMetricsEndpoint` and `TestHealthz` ok.

- [ ] **Step 5: Commit**

```bash
cd .. && git add api/internal/httpapi/handler.go api/internal/httpapi/handler_test.go
git commit -m "feat(api): gin router for /api/metrics and /healthz"
```

---

### Task 5: Wire up `main.go`

**Files:**
- Create: `api/main.go`

- [ ] **Step 1: Write `main.go`**

Create `api/main.go`:
```go
package main

import (
	"context"
	"flag"
	"log"
	"net/http"
	"os"
	"os/signal"
	"syscall"
	"time"

	"github.com/gin-gonic/gin"

	"hostmon/internal/collector"
	"hostmon/internal/httpapi"
)

func main() {
	defaultAddr := os.Getenv("HOSTMON_ADDR")
	if defaultAddr == "" {
		defaultAddr = "0.0.0.0:9105"
	}
	addr := flag.String("addr", defaultAddr, "listen address host:port (env HOSTMON_ADDR)")
	interval := flag.Duration("interval", time.Second, "sampling interval, e.g. 1s, 2s")
	flag.Parse()

	gin.SetMode(gin.ReleaseMode)

	ctx, stop := signal.NotifyContext(context.Background(), syscall.SIGINT, syscall.SIGTERM)
	defer stop()

	sampler := collector.New(*interval)
	go sampler.Run(ctx)

	srv := &http.Server{Addr: *addr, Handler: httpapi.NewRouter(sampler)}

	go func() {
		log.Printf("hostmon listening on %s (interval %s)", *addr, *interval)
		if err := srv.ListenAndServe(); err != nil && err != http.ErrServerClosed {
			log.Fatalf("server: %v", err)
		}
	}()

	<-ctx.Done()
	log.Println("hostmon shutting down")
	shutdownCtx, cancel := context.WithTimeout(context.Background(), 5*time.Second)
	defer cancel()
	_ = srv.Shutdown(shutdownCtx)
}
```

- [ ] **Step 2: Build the whole module**

Run from `api/`:
```bash
go build ./...
```
Expected: no output, exit 0.

- [ ] **Step 3: Run the full test suite**

Run from `api/`:
```bash
go test ./...
```
Expected: `ok  hostmon/internal/collector` and `ok  hostmon/internal/httpapi` (main has no tests).

- [ ] **Step 4: Manual smoke test — start, curl, stop**

Run from `api/`:
```bash
go run . --interval 1s &
SERVER_PID=$!
sleep 2
curl -s http://localhost:9105/healthz
echo
curl -s http://localhost:9105/api/metrics
echo
kill $SERVER_PID
```
Expected:
- `healthz` → `{"status":"ok"}`
- `metrics` → JSON with non-zero `memory.total_bytes`, `disk.total_bytes`, `uptime_seconds`, a `cpu.percent` in 0–100, and a `collected_at` timestamp. (`network.up_mbps`/`down_mbps` may be small/0 if idle; `cpu.ghz` may be 0 on Apple Silicon — this machine is Intel so expect a real value.)

- [ ] **Step 5: Commit**

```bash
cd .. && git add api/main.go
git commit -m "feat(api): main entrypoint with flags, env addr, graceful shutdown"
```

---

### Task 6: README + cross-compile verification

**Files:**
- Create: `api/README.md`

- [ ] **Step 1: Write `api/README.md`**

Create `api/README.md`:
```markdown
# hostmon — 主机监控 API

Cross-platform (macOS / Linux / Windows) host metrics over HTTP, for the ESP32
weather/dashboard 主机监控 page. Built with Go + Gin + gopsutil. No auth.

## Run

```bash
cd api
go run .                      # listens on 0.0.0.0:9105, samples every 1s
go run . --addr 0.0.0.0:8080  # custom address
go run . --interval 2s        # custom sampling interval
HOSTMON_ADDR=0.0.0.0:9000 go run .   # address via env
```

Flag precedence: `--addr` > `HOSTMON_ADDR` > default `0.0.0.0:9105`.

## Endpoints

- `GET /api/metrics` — full metrics snapshot (see shape below)
- `GET /healthz` — `{"status":"ok"}`

```json
{
  "cpu":     { "percent": 35.2, "ghz": 2.11 },
  "memory":  { "percent": 62.0, "used_bytes": 10522669056, "total_bytes": 17179869184 },
  "disk":    { "percent": 48.0, "used_bytes": 274877906944, "total_bytes": 549755813888, "path": "/" },
  "network": { "up_mbps": 12.5, "down_mbps": 38.6 },
  "uptime_seconds": 477360,
  "collected_at": 1749567600
}
```

All values are raw numbers; the firmware formats them (`9.8 / 16 GB`, `↑ 12.5 Mbps`,
`5 天 12 小时 36 分`). `cpu.ghz` is 0 when the platform does not report a frequency
(e.g. Apple Silicon); `disk.path` is `/` on Unix and `C:\` on Windows.

## Build / cross-compile

```bash
go build -o hostmon .                                   # current platform
GOOS=linux   GOARCH=amd64 go build -o hostmon-linux .
GOOS=windows GOARCH=amd64 go build -o hostmon.exe .
GOOS=darwin  GOARCH=arm64 go build -o hostmon-mac-arm .
```

## Test

```bash
go test ./...
```
```

- [ ] **Step 2: Verify cross-compilation for all three OSes**

Run from `api/`:
```bash
GOOS=linux   GOARCH=amd64 go build -o /tmp/hostmon-linux .
GOOS=windows GOARCH=amd64 go build -o /tmp/hostmon.exe .
GOOS=darwin  GOARCH=arm64 go build -o /tmp/hostmon-mac .
echo "all three built:" && ls -la /tmp/hostmon-linux /tmp/hostmon.exe /tmp/hostmon-mac
```
Expected: three binaries built with no errors — confirms gopsutil compiles for linux/windows/darwin.

- [ ] **Step 3: Final full verification**

Run from `api/`:
```bash
go vet ./... && go test ./...
```
Expected: vet clean; `ok hostmon/internal/collector`, `ok hostmon/internal/httpapi`.

- [ ] **Step 4: Commit**

```bash
cd .. && git add api/README.md
git commit -m "docs(api): hostmon README with run, endpoints, cross-compile"
```

---

## Self-Review

**Spec coverage:**
- §2 decisions (gopsutil, sampled rate, raw numbers, single endpoint, root disk, :9105, no auth) → Tasks 3,4,5 ✓
- §3 architecture (background sampler + RWMutex cache + pure-read handler) → Task 3 (`Run`/`Get`/`set`), Task 4 (handler) ✓
- §4 contract (`/api/metrics` JSON fields, `/healthz`) → Task 3 (types/json tags), Task 4 (routes), tested in Task 4 ✓
- §5 cross-platform calls (cpu/mem/disk/net/host, rootPath) → Task 3 `sampleOnce` ✓
- §5 rate math (×8, wrap→0, dt≤0→0, first-sample→0) → Task 2 ✓
- §6 config (`--addr`/`HOSTMON_ADDR`/`--interval`, last-good-on-failure, always 200) → Task 5 (flags), Task 3 (`sampleOnce` keeps prior snap on error) ✓
- §7 structure (module `hostmon`, internal/collector, internal/httpapi) → Tasks 1–5 ✓
- §8 tests + acceptance (`go test ./...`, 3-platform build, curl smoke) → Tasks 2,4 (unit), Task 5 (smoke), Task 6 (cross-compile) ✓

**Placeholder scan:** No TBD/TODO; every code step shows complete code; every command lists expected output. ✓

**Type consistency:** `Snapshot`/`CPUMetrics`/`MemoryMetrics`/`DiskMetrics`/`NetworkMetrics`, `netSample{bytesSent,bytesRecv,valid}`, `New`/`Get`/`set`/`Run`/`sampleOnce`/`computeRates`/`mbps`/`rootPath`, and the `Provider` interface are named identically across Tasks 2–5. Handler depends on `Provider` (satisfied by `*Sampler.Get`), used consistently in Task 4 test and Task 5 wiring. ✓
