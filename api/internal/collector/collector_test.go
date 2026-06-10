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
