package collector

import "testing"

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
