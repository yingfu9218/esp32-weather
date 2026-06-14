package collector

import (
	"testing"

	"github.com/shirou/gopsutil/v4/net"
)

func TestMbps(t *testing.T) {
	tests := []struct {
		name       string
		curr, prev uint64
		dt         float64
		want       float64
	}{
		// 125000 字节 * 8 = 1_000_000 比特，1 秒内即 1 Mbps。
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

func TestComputeNetworkRatesUsesConfiguredInterfaceOnly(t *testing.T) {
	prev := map[string]netSample{
		"en0":     {bytesSent: 1_000_000, bytesRecv: 2_000_000, valid: true},
		"utun0":   {bytesSent: 5_000_000, bytesRecv: 9_000_000, valid: true},
		"docker0": {bytesSent: 7_000_000, bytesRecv: 11_000_000, valid: true},
	}
	counters := []net.IOCountersStat{
		{Name: "en0", BytesSent: 1_125_000, BytesRecv: 2_250_000},
		{Name: "utun0", BytesSent: 6_000_000, BytesRecv: 11_000_000},
		{Name: "docker0", BytesSent: 9_000_000, BytesRecv: 14_000_000},
	}

	name, up, down, ok := computeNetworkRates(counters, prev, "en0", 1)
	if !ok || name != "en0" || up != 1.0 || down != 2.0 {
		t.Fatalf("configured interface got name=%q up=%v down=%v ok=%v", name, up, down, ok)
	}
}

func TestComputeNetworkRatesAutoChoosesSingleActiveInterface(t *testing.T) {
	prev := map[string]netSample{
		"en0":     {bytesSent: 1_000_000, bytesRecv: 2_000_000, valid: true},
		"utun0":   {bytesSent: 5_000_000, bytesRecv: 9_000_000, valid: true},
		"docker0": {bytesSent: 7_000_000, bytesRecv: 11_000_000, valid: true},
		"lo0":     {bytesSent: 20_000_000, bytesRecv: 20_000_000, valid: true},
	}
	counters := []net.IOCountersStat{
		{Name: "en0", BytesSent: 1_125_000, BytesRecv: 2_250_000},
		{Name: "utun0", BytesSent: 5_250_000, BytesRecv: 9_250_000},
		{Name: "docker0", BytesSent: 7_500_000, BytesRecv: 11_500_000},
		{Name: "lo0", BytesSent: 25_000_000, BytesRecv: 25_000_000},
	}

	name, up, down, ok := computeNetworkRates(counters, prev, "", 1)
	if !ok || name != "en0" || up != 1.0 || down != 2.0 {
		t.Fatalf("auto interface got name=%q up=%v down=%v ok=%v", name, up, down, ok)
	}
}
