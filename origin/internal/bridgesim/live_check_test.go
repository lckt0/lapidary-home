package bridgesim

import (
	"context"
	"errors"
	"os"
	"strings"
	"testing"
	"time"
)

// LH_LIVE_ORIGIN=https://home.lapidary.me go test -run TestLiveReject ./internal/bridgesim
// Connects an unclaimed home through the real proxy chain; nothing is written.
func TestLiveReject(t *testing.T) {
	origin := os.Getenv("LH_LIVE_ORIGIN")
	if origin == "" {
		t.Skip("LH_LIVE_ORIGIN not set")
	}
	ctx, cancel := context.WithTimeout(context.Background(), 20*time.Second)
	defer cancel()
	b := New(origin, "ffffffffffffffff", make([]byte, 32))
	err := b.Run(ctx)
	if !errors.Is(err, ErrRejected) || !strings.Contains(err.Error(), "unknown_home") {
		t.Fatalf("want unknown_home rejection, got %v", err)
	}
}
