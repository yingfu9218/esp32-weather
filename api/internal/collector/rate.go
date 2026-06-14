package collector

import (
	"strings"

	"github.com/shirou/gopsutil/v4/net"
)

// netSample 是某一时刻读取到的聚合网络字节计数。
// valid 为 false 表示尚未有成功的上一次采样。
type netSample struct {
	bytesSent uint64
	bytesRecv uint64
	valid     bool
}

// mbps 将字节计数差值按 dt 秒换算为兆比特每秒。
// 计数器回绕/重置或 dt 非正时返回 0。
func mbps(curr, prev uint64, dt float64) float64 {
	if dt <= 0 || curr < prev {
		return 0
	}
	return float64(curr-prev) * 8 / dt / 1_000_000
}

// computeRates 返回两个采样点之间的上行、下行 Mbps。
// 首次采样没有前值，按 0,0 返回。
func computeRates(prev, curr netSample, dt float64) (up, down float64) {
	if !prev.valid {
		return 0, 0
	}
	return mbps(curr.bytesSent, prev.bytesSent, dt), mbps(curr.bytesRecv, prev.bytesRecv, dt)
}

func networkSampleFromCounter(counter net.IOCountersStat) netSample {
	return netSample{bytesSent: counter.BytesSent, bytesRecv: counter.BytesRecv, valid: true}
}

func isLoopbackInterfaceName(name string) bool {
	lower := strings.ToLower(name)
	return lower == "lo" || lower == "lo0" || strings.HasPrefix(lower, "lo:")
}

func isVirtualInterfaceName(name string) bool {
	lower := strings.ToLower(name)
	prefixes := []string{
		"awdl", "bridge", "docker", "llw", "tap", "tun", "utun",
		"vboxnet", "veth", "vmnet",
	}
	for _, prefix := range prefixes {
		if strings.HasPrefix(lower, prefix) {
			return true
		}
	}
	return false
}

func isAutoNetworkCandidate(name string) bool {
	return !isLoopbackInterfaceName(name) && !isVirtualInterfaceName(name)
}

// computeNetworkRates 从单个网络接口计算速率。
// configuredIface 非空时只使用该接口；为空时选择当前差值最大的非虚拟接口。
func computeNetworkRates(counters []net.IOCountersStat, prevByIface map[string]netSample, configuredIface string, dt float64) (name string, up, down float64, ok bool) {
	if len(counters) == 0 {
		return "", 0, 0, false
	}

	if configuredIface != "" {
		for _, counter := range counters {
			if counter.Name != configuredIface {
				continue
			}
			curr := networkSampleFromCounter(counter)
			up, down = computeRates(prevByIface[counter.Name], curr, dt)
			return counter.Name, up, down, true
		}
		return "", 0, 0, false
	}

	var bestName string
	var bestUp, bestDown float64
	var bestTotal float64 = -1
	for _, counter := range counters {
		if !isAutoNetworkCandidate(counter.Name) {
			continue
		}
		curr := networkSampleFromCounter(counter)
		up, down := computeRates(prevByIface[counter.Name], curr, dt)
		total := up + down
		if total > bestTotal {
			bestName = counter.Name
			bestUp = up
			bestDown = down
			bestTotal = total
		}
	}
	if bestName == "" {
		return "", 0, 0, false
	}
	return bestName, bestUp, bestDown, true
}

func updateNetworkSamples(prevByIface map[string]netSample, counters []net.IOCountersStat) {
	for _, counter := range counters {
		prevByIface[counter.Name] = networkSampleFromCounter(counter)
	}
}
