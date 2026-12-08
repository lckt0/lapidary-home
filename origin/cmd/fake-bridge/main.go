// fake-bridge connects a simulated home with two curtains to an origin, for
// developing the app without hardware. It claims the home first and prints a
// pairing code the app can add.
//
//	go run ./cmd/fake-bridge -origin http://localhost:8080
package main

import (
	"bytes"
	"context"
	"encoding/hex"
	"encoding/json"
	"flag"
	"fmt"
	"log"
	"net/http"
	"os"
	"os/signal"
	"strings"
	"time"

	"lapidarydev.com/home-origin/internal/bridgesim"
)

func main() {
	origin := flag.String("origin", "http://localhost:8080", "origin URL")
	home := flag.String("home", "0123456789abcdef", "home id (16 hex)")
	keyHex := flag.String("key", strings.Repeat("ab", 32), "home key (64 hex)")
	flag.Parse()

	key, err := hex.DecodeString(*keyHex)
	if err != nil || len(key) != 32 {
		log.Fatal("key must be 64 hex characters")
	}
	*origin = strings.TrimSuffix(*origin, "/")

	body, _ := json.Marshal(map[string]string{"home": *home, "key": *keyHex, "name": "Test evi", "device_name": "fake-bridge"})
	resp, err := http.Post(*origin+"/api/v1/claim", "application/json", bytes.NewReader(body))
	if err != nil {
		log.Fatal(err)
	}
	resp.Body.Close()
	if resp.StatusCode != http.StatusOK {
		log.Fatalf("claim: HTTP %d", resp.StatusCode)
	}
	fmt.Printf("Pairing code:\nlhome:1:%s:%s:%s\n", *home, *keyHex, *origin)

	b := bridgesim.New(*origin, *home, key,
		&bridgesim.Curtain{ID: 2874244179, Name: "Salon perdesi", Percent: 30, Target: 30, Calibrated: true, LastDir: -1, Online: true},
		&bridgesim.Curtain{ID: 1611260001, Name: "Yatak odası", Calibrated: false, LastDir: -1, Online: true},
	)
	ctx, stop := signal.NotifyContext(context.Background(), os.Interrupt)
	defer stop()
	for ctx.Err() == nil {
		err := b.Run(ctx)
		log.Printf("bridge disconnected: %v", err)
		select {
		case <-ctx.Done():
		case <-time.After(3 * time.Second):
		}
	}
}
