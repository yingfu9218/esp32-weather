package collector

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
