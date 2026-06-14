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
	snap.Network.Iface = "en0"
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
		got.Disk.Path != "/" || got.Network.Iface != "en0" {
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
