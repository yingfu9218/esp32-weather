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

// CPUMetrics 是整体 CPU 使用率和报告的主频。
type CPUMetrics struct {
	Percent float64 `json:"percent"`
	GHz     float64 `json:"ghz"`
}

// MemoryMetrics 是内存使用情况。
type MemoryMetrics struct {
	Percent    float64 `json:"percent"`
	UsedBytes  uint64  `json:"used_bytes"`
	TotalBytes uint64  `json:"total_bytes"`
}

// DiskMetrics 是根/系统分区的磁盘使用情况。
type DiskMetrics struct {
	Percent    float64 `json:"percent"`
	UsedBytes  uint64  `json:"used_bytes"`
	TotalBytes uint64  `json:"total_bytes"`
	Path       string  `json:"path"`
}

// NetworkMetrics 是瞬时网络吞吐，单位为 Mbps。
type NetworkMetrics struct {
	UpMbps   float64 `json:"up_mbps"`
	DownMbps float64 `json:"down_mbps"`
	Iface    string  `json:"iface,omitempty"`
}

// Snapshot 是一次采样得到的完整指标集合。
type Snapshot struct {
	CPU           CPUMetrics     `json:"cpu"`
	Memory        MemoryMetrics  `json:"memory"`
	Disk          DiskMetrics    `json:"disk"`
	Network       NetworkMetrics `json:"network"`
	UptimeSeconds uint64         `json:"uptime_seconds"`
	CollectedAt   int64          `json:"collected_at"`
}

// Sampler 定期采集指标，并缓存最近一次 Snapshot。
type Sampler struct {
	interval time.Duration
	netIface string

	mu   sync.RWMutex
	snap Snapshot

	prevNetByIface map[string]netSample
}

// New 返回一个按指定间隔采样的 Sampler。
func New(interval time.Duration) *Sampler {
	return NewWithNetworkInterface(interval, "")
}

// NewWithNetworkInterface 返回一个按指定间隔采样的 Sampler。
// netIface 为空时自动选择当前流量最大的非虚拟接口；非空时只统计该接口。
func NewWithNetworkInterface(interval time.Duration, netIface string) *Sampler {
	return &Sampler{
		interval:       interval,
		netIface:       netIface,
		prevNetByIface: make(map[string]netSample),
	}
}

// Get 返回最近一次快照，可安全并发调用。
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

// rootPath 返回当前系统用于代表“磁盘”的分区路径。
func rootPath() string {
	if runtime.GOOS == "windows" {
		return `C:\`
	}
	return "/"
}

// Run 持续采样直到 ctx 取消。该方法会阻塞，调用方应放入 goroutine。
func (s *Sampler) Run(ctx context.Context) {
	s.sampleOnce()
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

// sampleOnce 采集一次全部指标。单项采集失败时记录日志并保留上次成功值。
func (s *Sampler) sampleOnce() {
	snap := s.Get()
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

	if counters, err := net.IOCounters(true); err != nil {
		log.Printf("collector: net: %v", err)
	} else if len(counters) > 0 {
		if name, up, down, ok := computeNetworkRates(counters, s.prevNetByIface, s.netIface, s.interval.Seconds()); ok {
			snap.Network.UpMbps = up
			snap.Network.DownMbps = down
			snap.Network.Iface = name
		} else if s.netIface != "" {
			log.Printf("collector: net interface %q not found", s.netIface)
		}
		updateNetworkSamples(s.prevNetByIface, counters)
	}

	if up, err := host.Uptime(); err != nil {
		log.Printf("collector: uptime: %v", err)
	} else {
		snap.UptimeSeconds = up
	}

	s.set(snap)
}
