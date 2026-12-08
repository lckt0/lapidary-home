// Package bridgesim is a simulated Lapidary Home bridge: it speaks the bridge
// side of docs/cloud.md §2 and carries simulated curtains. Used by the tests
// and by cmd/fake-bridge for developing the app without hardware.
package bridgesim

import (
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"strings"
	"sync"
	"time"

	"github.com/coder/websocket"

	"lapidarydev.com/home-origin/internal/hub"
)

type Curtain struct {
	ID         uint32
	Name       string
	Percent    float64
	Target     float64
	Calibrated bool
	LastDir    int
	Online     bool
}

type Bridge struct {
	Origin string // http(s)://host[:port]
	Home   string
	Key    []byte
	// Speed of the simulated curtains in percent per second.
	Speed float64

	mu       sync.Mutex
	curtains []*Curtain
	changed  chan struct{}
}

func New(origin, home string, key []byte, curtains ...*Curtain) *Bridge {
	return &Bridge{Origin: origin, Home: home, Key: key, Speed: 25, curtains: curtains, changed: make(chan struct{}, 1)}
}

func (b *Bridge) poke() {
	select {
	case b.changed <- struct{}{}:
	default:
	}
}

func (b *Bridge) Curtain(id uint32) *Curtain {
	b.mu.Lock()
	defer b.mu.Unlock()
	for _, c := range b.curtains {
		if c.ID == id {
			cc := *c
			return &cc
		}
	}
	return nil
}

func (b *Bridge) devicesJSON() []byte {
	b.mu.Lock()
	defer b.mu.Unlock()
	type dev struct {
		ID     uint32         `json:"id"`
		Type   string         `json:"type"`
		Name   string         `json:"name"`
		FW     string         `json:"fw"`
		Online bool           `json:"online"`
		Local  bool           `json:"local"`
		State  map[string]any `json:"state"`
		Node   map[string]any `json:"node"`
	}
	const travel = 10240
	list := []dev{}
	for i, c := range b.curtains {
		pct := -1
		if c.Calibrated {
			pct = int(c.Percent + 0.5)
		}
		list = append(list, dev{
			ID: c.ID, Type: "curtain", Name: c.Name, FW: "sim", Online: c.Online || i == 0, Local: i == 0,
			State: map[string]any{
				"position": int(c.Percent / 100 * travel), "target": int(c.Target / 100 * travel),
				"travel": travel, "percent": pct, "moving": c.Percent != c.Target,
				"calibrated": c.Calibrated, "lastDirection": c.LastDir, "speed": 800, "accel": 600, "invert": false,
			},
			Node: map[string]any{"bridge": i == 0, "cloud": map[bool]string{true: "online", false: "off"}[i == 0],
				"origin": "", "home": "", "heap": 20000, "uptime": 100, "peers": len(b.curtains) - 1},
		})
	}
	self := uint32(0)
	if len(b.curtains) > 0 {
		self = b.curtains[0].ID
	}
	out, _ := json.Marshal(map[string]any{"t": "devices", "self": self, "devices": list})
	return out
}

func (b *Bridge) find(id uint32) *Curtain {
	for _, c := range b.curtains {
		if c.ID == id {
			return c
		}
	}
	return nil
}

// apply runs a command; returns the device error code or "".
func (b *Bridge) apply(id uint32, cmd string, args json.RawMessage) string {
	if !hub.Allowed(cmd) {
		return "forbidden"
	}
	b.mu.Lock()
	defer b.mu.Unlock()
	c := b.find(id)
	if c == nil {
		return "timeout"
	}
	var a struct {
		Percent *float64 `json:"percent"`
		Name    string   `json:"name"`
		Steps   int      `json:"steps"`
	}
	_ = json.Unmarshal(args, &a)
	needCal := func() bool { return !c.Calibrated }
	switch cmd {
	case "open", "close", "move", "toggle":
		if needCal() {
			return "not_calibrated"
		}
		t := 100.0
		switch cmd {
		case "close":
			t = 0
		case "move":
			if a.Percent == nil || *a.Percent < 0 || *a.Percent > 100 {
				return "bad_args"
			}
			t = *a.Percent
		case "toggle":
			if c.Percent != c.Target {
				c.Target = c.Percent
				return ""
			}
			if c.LastDir > 0 {
				t = 0
			}
		}
		if t > c.Percent {
			c.LastDir = 1
		} else if t < c.Percent {
			c.LastDir = -1
		}
		c.Target = t
	case "stop":
		c.Target = c.Percent
	case "rename":
		if a.Name == "" || len(a.Name) > 32 {
			return "bad_args"
		}
		c.Name = a.Name
	case "set_closed", "set_open":
		c.Calibrated = true
	case "jog", "settings", "restart":
	default:
		return "unknown_cmd"
	}
	b.poke()
	return ""
}

// step advances the simulated motors; returns true if anything moves.
func (b *Bridge) step(dt float64) bool {
	b.mu.Lock()
	defer b.mu.Unlock()
	moving := false
	for _, c := range b.curtains {
		if c.Percent == c.Target {
			continue
		}
		d := b.Speed * dt
		if c.Target > c.Percent {
			c.Percent = min(c.Target, c.Percent+d)
		} else {
			c.Percent = max(c.Target, c.Percent-d)
		}
		moving = true
	}
	return moving
}

func hubURL(origin string) string {
	u := strings.TrimSuffix(origin, "/")
	u = strings.Replace(u, "https://", "wss://", 1)
	u = strings.Replace(u, "http://", "ws://", 1)
	return u + "/api/v1/hub"
}

var ErrRejected = errors.New("rejected by origin")

// Run keeps one connection until ctx ends or the connection fails.
func (b *Bridge) Run(ctx context.Context) error {
	conn, _, err := websocket.Dial(ctx, hubURL(b.Origin), nil)
	if err != nil {
		return err
	}
	defer conn.CloseNow()

	_, data, err := conn.Read(ctx)
	if err != nil {
		return err
	}
	var ch struct{ T, Nonce string }
	if json.Unmarshal(data, &ch) != nil || ch.T != "challenge" {
		return errors.New("no challenge")
	}
	dn := hub.Nonce()
	hello, _ := json.Marshal(map[string]string{"t": "hello", "home": b.Home, "nonce": dn, "fw": "sim",
		"mac": hub.DeviceMAC(b.Key, ch.Nonce, dn)})
	if err := conn.Write(ctx, websocket.MessageText, hello); err != nil {
		return err
	}
	_, data, err = conn.Read(ctx)
	if err != nil {
		return err
	}
	var wel struct{ T, MAC, Reason string }
	_ = json.Unmarshal(data, &wel)
	if wel.T == "reject" {
		return fmt.Errorf("%w: %s", ErrRejected, wel.Reason)
	}
	if wel.T != "welcome" || wel.MAC != hub.ServerMAC(b.Key, ch.Nonce, dn) {
		return errors.New("origin failed to authenticate")
	}
	session := hub.SessionKey(b.Key, ch.Nonce, dn)
	in, out := hub.NewSigner(session, "s"), hub.NewSigner(session, "d")

	var writeMu sync.Mutex
	send := func(body []byte) error {
		writeMu.Lock()
		defer writeMu.Unlock()
		return conn.Write(ctx, websocket.MessageBinary, out.Sign(body))
	}
	if err := send(b.devicesJSON()); err != nil {
		return err
	}

	ctx, cancel := context.WithCancel(ctx)
	defer cancel()
	go func() {
		tick := time.NewTicker(200 * time.Millisecond)
		defer tick.Stop()
		lastSent := time.Now()
		wasMoving := false
		for {
			select {
			case <-ctx.Done():
				return
			case <-b.changed:
			case <-tick.C:
				moving := b.step(0.2)
				stopped := wasMoving && !moving
				wasMoving = moving
				if !stopped && !moving && time.Since(lastSent) < 60*time.Second {
					continue
				}
				if moving && time.Since(lastSent) < time.Second {
					continue
				}
			}
			if send(b.devicesJSON()) != nil {
				cancel()
				return
			}
			lastSent = time.Now()
		}
	}()

	for {
		_, data, err := conn.Read(ctx)
		if err != nil {
			return err
		}
		body, ok := in.Open(data)
		if !ok {
			return errors.New("bad frame mac from origin")
		}
		var f struct {
			T    string          `json:"t"`
			RID  uint32          `json:"rid"`
			ID   uint32          `json:"id"`
			Cmd  string          `json:"cmd"`
			Args json.RawMessage `json:"args"`
		}
		if json.Unmarshal(body, &f) != nil {
			continue
		}
		switch f.T {
		case "cmd":
			res := map[string]any{"t": "result", "rid": f.RID, "ok": true}
			if e := b.apply(f.ID, f.Cmd, f.Args); e != "" {
				res["ok"], res["error"] = false, e
			}
			msg, _ := json.Marshal(res)
			if err := send(msg); err != nil {
				return err
			}
		case "sync":
			b.poke()
		}
	}
}
