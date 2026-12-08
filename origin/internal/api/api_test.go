package api

import (
	"bytes"
	"context"
	"encoding/hex"
	"encoding/json"
	"errors"
	"io"
	"log/slog"
	"net/http"
	"net/http/httptest"
	"path/filepath"
	"strings"
	"testing"
	"time"

	"github.com/coder/websocket"

	"lapidarydev.com/home-origin/internal/bridgesim"
	"lapidarydev.com/home-origin/internal/hub"
	"lapidarydev.com/home-origin/internal/store"
)

const homeID = "3f9a0c1d2b4e5f60"

var keyHex = strings.Repeat("7c", 32)

func setup(t *testing.T) *httptest.Server {
	t.Helper()
	st, err := store.Open(filepath.Join(t.TempDir(), "origin.db"))
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { st.Close() })
	log := slog.New(slog.NewTextHandler(io.Discard, nil))
	h := hub.New(st, log)
	srv := httptest.NewServer(New(Config{}, st, h, log).Handler())
	t.Cleanup(srv.Close)
	return srv
}

func call(t *testing.T, srv *httptest.Server, method, path, token string, body any) (int, map[string]any) {
	t.Helper()
	var rd io.Reader
	if body != nil {
		b, _ := json.Marshal(body)
		rd = bytes.NewReader(b)
	}
	req, _ := http.NewRequest(method, srv.URL+path, rd)
	if token != "" {
		req.Header.Set("Authorization", "Bearer "+token)
	}
	resp, err := http.DefaultClient.Do(req)
	if err != nil {
		t.Fatal(err)
	}
	defer resp.Body.Close()
	var out map[string]any
	_ = json.NewDecoder(resp.Body).Decode(&out)
	return resp.StatusCode, out
}

func claim(t *testing.T, srv *httptest.Server, key string) (int, string) {
	code, out := call(t, srv, "POST", "/api/v1/claim", "", map[string]string{"home": homeID, "key": key, "name": "Ev", "device_name": "Test"})
	tok, _ := out["token"].(string)
	return code, tok
}

func errCode(out map[string]any) string {
	e, _ := out["error"].(map[string]any)
	s, _ := e["code"].(string)
	return s
}

func startBridge(t *testing.T, srv *httptest.Server, key []byte) (*bridgesim.Bridge, chan error) {
	b := bridgesim.New(srv.URL, homeID, key,
		&bridgesim.Curtain{ID: 100, Name: "Salon", Percent: 0, Target: 0, Calibrated: true, LastDir: -1, Online: true},
		&bridgesim.Curtain{ID: 200, Name: "Yatak", Online: true},
	)
	b.Speed = 500
	ctx, cancel := context.WithCancel(context.Background())
	done := make(chan error, 1)
	go func() { done <- b.Run(ctx) }()
	t.Cleanup(cancel)
	return b, done
}

func waitOnline(t *testing.T, srv *httptest.Server, token string, want bool) map[string]any {
	t.Helper()
	deadline := time.Now().Add(5 * time.Second)
	for {
		_, home := call(t, srv, "GET", "/api/v1/home", token, nil)
		if home["online"] == want {
			return home
		}
		if time.Now().After(deadline) {
			t.Fatalf("home online=%v never reached: %v", want, home)
		}
		time.Sleep(20 * time.Millisecond)
	}
}

func TestClaimAndKeys(t *testing.T) {
	srv := setup(t)
	if code, _ := claim(t, srv, "short"); code != 400 {
		t.Fatalf("bad key: %d", code)
	}
	code, tok := claim(t, srv, keyHex)
	if code != 200 || !strings.HasPrefix(tok, "lht_") {
		t.Fatalf("claim: %d %q", code, tok)
	}
	code, tok2 := claim(t, srv, keyHex)
	if code != 200 || tok2 == tok {
		t.Fatalf("second claim: %d", code)
	}
	code, out := call(t, srv, "POST", "/api/v1/claim", "", map[string]string{"home": homeID, "key": strings.Repeat("00", 32)})
	if code != 403 || errCode(out) != "wrong_key" {
		t.Fatalf("wrong key: %d %v", code, out)
	}
	home := waitOnline(t, srv, tok, false)
	if home["name"] != "Ev" || home["id"] != homeID {
		t.Fatalf("home: %v", home)
	}
	if code, out := call(t, srv, "PATCH", "/api/v1/home", tok, map[string]string{"name": "Yazlık"}); code != 200 || out["name"] != "Yazlık" {
		t.Fatalf("rename: %d %v", code, out)
	}
	if code, _ := call(t, srv, "DELETE", "/api/v1/session", tok, nil); code != 204 {
		t.Fatalf("logout: %d", code)
	}
	if code, out := call(t, srv, "GET", "/api/v1/home", tok, nil); code != 401 || errCode(out) != "unauthorized" {
		t.Fatalf("after logout: %d", code)
	}
	if code, _ := call(t, srv, "GET", "/api/v1/home", tok2, nil); code != 200 {
		t.Fatalf("other token revoked too: %d", code)
	}
}

func TestBridgeRelay(t *testing.T) {
	srv := setup(t)
	_, tok := claim(t, srv, keyHex)
	key, _ := hex.DecodeString(keyHex)

	// Offline command.
	if code, out := call(t, srv, "POST", "/api/v1/home/cmd", tok, map[string]any{"id": 100, "cmd": "open"}); code != 409 || errCode(out) != "offline" {
		t.Fatalf("offline cmd: %d %v", code, out)
	}

	b, _ := startBridge(t, srv, key)
	home := waitOnline(t, srv, tok, true)
	devs := home["devices"].([]any)
	if len(devs) != 2 || home["self"].(float64) != 100 {
		t.Fatalf("devices: %v", home)
	}

	code, out := call(t, srv, "POST", "/api/v1/home/cmd", tok, map[string]any{"id": 100, "cmd": "move", "args": map[string]any{"percent": 40}})
	if code != 200 || out["ok"] != true {
		t.Fatalf("move: %d %v", code, out)
	}
	if c := b.Curtain(100); c.Target != 40 {
		t.Fatalf("target %v", c.Target)
	}
	code, out = call(t, srv, "POST", "/api/v1/home/cmd", tok, map[string]any{"id": 200, "cmd": "open"})
	if code != 200 || out["ok"] != false || out["error"] != "not_calibrated" {
		t.Fatalf("uncalibrated: %d %v", code, out)
	}
	if code, out := call(t, srv, "POST", "/api/v1/home/cmd", tok, map[string]any{"id": 100, "cmd": "bridge", "args": map[string]any{"ssid": "x"}}); code != 400 {
		t.Fatalf("bridge cmd allowed: %d %v", code, out)
	}
	if code, _ := call(t, srv, "POST", "/api/v1/home/cmd", tok, map[string]any{"id": 100, "cmd": "open", "args": []int{1}}); code != 400 {
		t.Fatalf("array args: %d", code)
	}
}

func TestLive(t *testing.T) {
	srv := setup(t)
	_, tok := claim(t, srv, keyHex)
	key, _ := hex.DecodeString(keyHex)

	ctx, cancel := context.WithTimeout(context.Background(), 10*time.Second)
	defer cancel()
	conn, _, err := websocket.Dial(ctx, "ws"+strings.TrimPrefix(srv.URL, "http")+"/api/v1/home/live?token="+tok, nil)
	if err != nil {
		t.Fatal(err)
	}
	defer conn.CloseNow()
	read := func() map[string]any {
		_, data, err := conn.Read(ctx)
		if err != nil {
			t.Fatal(err)
		}
		var m struct {
			T    string
			Home map[string]any
		}
		_ = json.Unmarshal(data, &m)
		if m.T != "home" {
			t.Fatalf("frame %s", data)
		}
		return m.Home
	}
	if h := read(); h["online"] != false {
		t.Fatalf("first: %v", h)
	}
	startBridge(t, srv, key)
	for h := read(); h["online"] != true; h = read() {
	}
	// A command shows up as a moving curtain, then as the final percent.
	go func() {
		b, _ := json.Marshal(map[string]any{"id": 100, "cmd": "open"})
		req, _ := http.NewRequest("POST", srv.URL+"/api/v1/home/cmd", bytes.NewReader(b))
		req.Header.Set("Authorization", "Bearer "+tok)
		if resp, err := http.DefaultClient.Do(req); err == nil {
			resp.Body.Close()
		}
	}()
	for {
		h := read()
		d := h["devices"].([]any)[0].(map[string]any)
		st := d["state"].(map[string]any)
		if st["percent"].(float64) == 100 && st["moving"] == false {
			break
		}
	}
}

func TestBridgeAuth(t *testing.T) {
	srv := setup(t)
	key, _ := hex.DecodeString(keyHex)
	// Unclaimed home.
	_, done := startBridge(t, srv, key)
	if err := <-done; !errors.Is(err, bridgesim.ErrRejected) || !strings.Contains(err.Error(), "unknown_home") {
		t.Fatalf("unclaimed: %v", err)
	}
	_, tok := claim(t, srv, keyHex)
	// Wrong key.
	_, done = startBridge(t, srv, bytes.Repeat([]byte{1}, 32))
	if err := <-done; !errors.Is(err, bridgesim.ErrRejected) || !strings.Contains(err.Error(), "bad_mac") {
		t.Fatalf("wrong key: %v", err)
	}
	waitOnline(t, srv, tok, false)
	// A bridge that goes away marks the home and its devices offline.
	ctx, cancel := context.WithCancel(context.Background())
	b := bridgesim.New(srv.URL, homeID, key, &bridgesim.Curtain{ID: 1, Name: "x", Online: true})
	go b.Run(ctx)
	waitOnline(t, srv, tok, true)
	cancel()
	home := waitOnline(t, srv, tok, false)
	d := home["devices"].([]any)[0].(map[string]any)
	if d["online"] != false || home["last_seen"].(float64) == 0 {
		t.Fatalf("stale device: %v", home)
	}
}

func TestSignerRejectsTampering(t *testing.T) {
	s := hub.NewSigner([]byte("k"), "d")
	frame := s.Sign([]byte(`{"t":"result","rid":1,"ok":true}`))
	r := hub.NewSigner([]byte("k"), "d")
	tampered := bytes.Replace(frame, []byte(`true`), []byte(`fals`), 1)
	if _, ok := r.Open(tampered); ok {
		t.Fatal("tampered frame accepted")
	}
	r2 := hub.NewSigner([]byte("k"), "d")
	if _, ok := r2.Open(frame); !ok {
		t.Fatal("valid frame refused")
	}
	if _, ok := r2.Open(frame); ok {
		t.Fatal("replayed frame accepted")
	}
}
