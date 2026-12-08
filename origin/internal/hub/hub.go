// Package hub holds the bridge connections and the live state of every home.
package hub

import (
	"context"
	"encoding/hex"
	"encoding/json"
	"errors"
	"log/slog"
	"net/http"
	"regexp"
	"sync"
	"time"

	"github.com/coder/websocket"

	"lapidarydev.com/home-origin/internal/store"
)

var (
	ErrOffline   = errors.New("bridge offline")
	ErrTimeout   = errors.New("bridge did not answer")
	ErrForbidden = errors.New("command not allowed")
)

const (
	pingInterval    = 30 * time.Second
	idleLimit       = 90 * time.Second
	handshakeLimit  = 15 * time.Second
	commandTimeout  = 15 * time.Second
	persistInterval = 30 * time.Second
	maxFrame        = 64 << 10
)

var HomeIDPattern = regexp.MustCompile(`^[0-9a-f]{16}$`)

// Commands the origin may relay (docs/cloud.md §2). The bridge enforces the
// same list; this copy gives a clean error without a round trip.
var allowedCommands = map[string]bool{
	"open": true, "close": true, "stop": true, "toggle": true, "move": true, "jog": true,
	"set_closed": true, "set_open": true, "settings": true, "rename": true, "restart": true,
}

func Allowed(cmd string) bool { return allowedCommands[cmd] }

type Result struct {
	OK    bool   `json:"ok"`
	Error string `json:"error,omitempty"`
}

// View is the home object of the app API.
type View struct {
	ID       string          `json:"id"`
	Name     string          `json:"name"`
	Online   bool            `json:"online"`
	LastSeen int64           `json:"last_seen"`
	Firmware string          `json:"fw"`
	Self     uint32          `json:"self"`
	Devices  json.RawMessage `json:"devices"`
}

type Hub struct {
	store *store.Store
	log   *slog.Logger

	mu    sync.Mutex
	homes map[string]*home
}

type home struct {
	id string

	mu          sync.Mutex
	name        string
	key         []byte
	bridge      *bridge
	lastSeen    time.Time
	fw          string
	self        uint32
	devices     json.RawMessage
	dirty       bool
	lastPersist time.Time
	subs        map[chan struct{}]struct{}
}

func New(st *store.Store, log *slog.Logger) *Hub {
	return &Hub{store: st, log: log, homes: map[string]*home{}}
}

// get returns the live record of a home, loading it from the store.
func (h *Hub) get(id string) (*home, error) {
	h.mu.Lock()
	defer h.mu.Unlock()
	if hm := h.homes[id]; hm != nil {
		return hm, nil
	}
	rec, err := h.store.Home(id)
	if err != nil {
		return nil, err
	}
	hm := &home{
		id: id, name: rec.Name, key: rec.Key, lastSeen: rec.LastSeen, fw: rec.Firmware,
		self: rec.Self, devices: json.RawMessage(rec.Devices), lastPersist: time.Now(),
		subs: map[chan struct{}]struct{}{},
	}
	h.homes[id] = hm
	return hm, nil
}

// notify wakes every live subscriber. Caller holds hm.mu.
func (hm *home) notify() {
	for ch := range hm.subs {
		select {
		case ch <- struct{}{}:
		default:
		}
	}
}

func (h *Hub) View(id string) (*View, error) {
	hm, err := h.get(id)
	if err != nil {
		return nil, err
	}
	hm.mu.Lock()
	defer hm.mu.Unlock()
	v := &View{ID: hm.id, Name: hm.name, Online: hm.bridge != nil, Firmware: hm.fw, Self: hm.self, Devices: hm.devices}
	if !hm.lastSeen.IsZero() {
		v.LastSeen = hm.lastSeen.UnixMilli()
	}
	if hm.bridge != nil {
		v.LastSeen = time.Now().UnixMilli()
	} else {
		v.Devices = markOffline(hm.devices)
	}
	if len(v.Devices) == 0 {
		v.Devices = json.RawMessage("[]")
	}
	return v, nil
}

// markOffline reports every device of a stale list as offline.
func markOffline(devices json.RawMessage) json.RawMessage {
	var list []map[string]json.RawMessage
	if err := json.Unmarshal(devices, &list); err != nil {
		return json.RawMessage("[]")
	}
	for _, d := range list {
		d["online"] = json.RawMessage("false")
	}
	out, _ := json.Marshal(list)
	return out
}

// Subscribe returns a channel that receives a value after every change.
func (h *Hub) Subscribe(id string) (<-chan struct{}, func(), error) {
	hm, err := h.get(id)
	if err != nil {
		return nil, nil, err
	}
	ch := make(chan struct{}, 1)
	hm.mu.Lock()
	hm.subs[ch] = struct{}{}
	hm.mu.Unlock()
	return ch, func() {
		hm.mu.Lock()
		delete(hm.subs, ch)
		hm.mu.Unlock()
	}, nil
}

func (h *Hub) Rename(id, name string) error {
	hm, err := h.get(id)
	if err != nil {
		return err
	}
	if err := h.store.Rename(id, name); err != nil {
		return err
	}
	hm.mu.Lock()
	hm.name = name
	hm.notify()
	hm.mu.Unlock()
	return nil
}

// Command relays a command to the home's bridge and waits for its result.
func (h *Hub) Command(ctx context.Context, id string, node uint32, cmd string, args json.RawMessage) (Result, error) {
	if !Allowed(cmd) || node == 0 {
		return Result{}, ErrForbidden
	}
	hm, err := h.get(id)
	if err != nil {
		return Result{}, err
	}
	hm.mu.Lock()
	b := hm.bridge
	hm.mu.Unlock()
	if b == nil {
		return Result{}, ErrOffline
	}
	if len(args) == 0 {
		args = json.RawMessage("{}")
	}
	rid, wait := b.pending()
	defer b.forget(rid)
	msg, _ := json.Marshal(map[string]any{"t": "cmd", "rid": rid, "id": node, "cmd": cmd, "args": args})
	if err := b.send(ctx, msg); err != nil {
		return Result{}, ErrOffline
	}
	ctx, cancel := context.WithTimeout(ctx, commandTimeout)
	defer cancel()
	select {
	case r, ok := <-wait:
		if !ok {
			return Result{}, ErrOffline
		}
		return r, nil
	case <-ctx.Done():
		return Result{}, ErrTimeout
	}
}

// ---------- bridge connections ----------

type bridge struct {
	conn *websocket.Conn
	home *home

	in *Signer // read loop only

	writeMu sync.Mutex
	out     *Signer

	waitMu  sync.Mutex
	nextRID uint32
	waits   map[uint32]chan Result
}

func (b *bridge) send(ctx context.Context, body []byte) error {
	b.writeMu.Lock()
	defer b.writeMu.Unlock()
	ctx, cancel := context.WithTimeout(ctx, 10*time.Second)
	defer cancel()
	return b.conn.Write(ctx, websocket.MessageBinary, b.out.Sign(body))
}

func (b *bridge) pending() (uint32, chan Result) {
	b.waitMu.Lock()
	defer b.waitMu.Unlock()
	b.nextRID++
	ch := make(chan Result, 1)
	b.waits[b.nextRID] = ch
	return b.nextRID, ch
}

func (b *bridge) forget(rid uint32) {
	b.waitMu.Lock()
	delete(b.waits, rid)
	b.waitMu.Unlock()
}

func (b *bridge) complete(rid uint32, r Result) {
	b.waitMu.Lock()
	ch := b.waits[rid]
	delete(b.waits, rid)
	b.waitMu.Unlock()
	if ch != nil {
		ch <- r
	}
}

func (b *bridge) closeWaits() {
	b.waitMu.Lock()
	for rid, ch := range b.waits {
		close(ch)
		delete(b.waits, rid)
	}
	b.waitMu.Unlock()
}

type frame struct {
	T       string          `json:"t"`
	Home    string          `json:"home"`
	Nonce   string          `json:"nonce"`
	FW      string          `json:"fw"`
	MAC     string          `json:"mac"`
	RID     uint32          `json:"rid"`
	OK      bool            `json:"ok"`
	Error   string          `json:"error"`
	Self    uint32          `json:"self"`
	Devices json.RawMessage `json:"devices"`
}

// ServeBridge handles GET /api/v1/hub.
func (h *Hub) ServeBridge(w http.ResponseWriter, r *http.Request) {
	conn, err := websocket.Accept(w, r, &websocket.AcceptOptions{InsecureSkipVerify: true})
	if err != nil {
		return
	}
	conn.SetReadLimit(maxFrame)
	defer conn.CloseNow()

	hm, b, fw, err := h.handshake(r.Context(), conn)
	if err != nil {
		h.log.Info("bridge handshake failed", "remote", r.RemoteAddr, "err", err)
		return
	}
	h.log.Info("bridge online", "home", hm.id, "fw", fw, "remote", r.RemoteAddr)

	hm.mu.Lock()
	old := hm.bridge
	hm.bridge = b
	hm.fw = fw
	hm.lastSeen = time.Now()
	hm.dirty = true
	hm.notify()
	hm.mu.Unlock()
	if old != nil {
		old.conn.Close(websocket.StatusPolicyViolation, "replaced")
	}

	ctx, cancel := context.WithCancel(r.Context())
	defer cancel()
	go h.pinger(ctx, conn)

	err = h.readLoop(ctx, hm, b)
	h.log.Info("bridge offline", "home", hm.id, "err", err)

	b.closeWaits()
	hm.mu.Lock()
	if hm.bridge == b {
		hm.bridge = nil
		hm.lastSeen = time.Now()
		hm.notify()
	}
	h.persistLocked(hm, true)
	hm.mu.Unlock()
}

func (h *Hub) pinger(ctx context.Context, conn *websocket.Conn) {
	t := time.NewTicker(pingInterval)
	defer t.Stop()
	for {
		select {
		case <-ctx.Done():
			return
		case <-t.C:
			pctx, cancel := context.WithTimeout(ctx, 20*time.Second)
			err := conn.Ping(pctx)
			cancel()
			if err != nil {
				conn.CloseNow()
				return
			}
		}
	}
}

func (h *Hub) handshake(ctx context.Context, conn *websocket.Conn) (*home, *bridge, string, error) {
	ctx, cancel := context.WithTimeout(ctx, handshakeLimit)
	defer cancel()

	sn := Nonce()
	challenge, _ := json.Marshal(map[string]string{"t": "challenge", "nonce": sn})
	if err := conn.Write(ctx, websocket.MessageText, challenge); err != nil {
		return nil, nil, "", err
	}
	_, data, err := conn.Read(ctx)
	if err != nil {
		return nil, nil, "", err
	}
	var hello frame
	if json.Unmarshal(data, &hello) != nil || hello.T != "hello" || !HomeIDPattern.MatchString(hello.Home) ||
		len(hello.Nonce) != 32 || !isHex(hello.Nonce) {
		return nil, nil, "", errors.New("bad hello")
	}
	reject := func(reason string) {
		msg, _ := json.Marshal(map[string]string{"t": "reject", "reason": reason})
		_ = conn.Write(ctx, websocket.MessageText, msg)
		conn.Close(websocket.StatusPolicyViolation, reason)
	}
	hm, err := h.get(hello.Home)
	if errors.Is(err, store.ErrNotFound) {
		reject("unknown_home")
		return nil, nil, "", errors.New("unknown home " + hello.Home)
	}
	if err != nil {
		return nil, nil, "", err
	}
	if DeviceMAC(hm.key, sn, hello.Nonce) != hello.MAC {
		reject("bad_mac")
		return nil, nil, "", errors.New("bad mac for " + hello.Home)
	}
	welcome, _ := json.Marshal(map[string]string{"t": "welcome", "mac": ServerMAC(hm.key, sn, hello.Nonce)})
	if err := conn.Write(ctx, websocket.MessageText, welcome); err != nil {
		return nil, nil, "", err
	}
	session := SessionKey(hm.key, sn, hello.Nonce)
	fw := hello.FW
	if len(fw) > 32 {
		fw = fw[:32]
	}
	b := &bridge{conn: conn, home: hm, out: NewSigner(session, "s"), waits: map[uint32]chan Result{}}
	b.in = NewSigner(session, "d")
	return hm, b, fw, nil
}

func isHex(s string) bool {
	_, err := hex.DecodeString(s)
	return err == nil
}

func (h *Hub) readLoop(ctx context.Context, hm *home, b *bridge) error {
	for {
		rctx, cancel := context.WithTimeout(ctx, idleLimit)
		kind, data, err := b.conn.Read(rctx)
		cancel()
		if err != nil {
			return err
		}
		body, ok := b.in.Open(data)
		if kind != websocket.MessageBinary {
			ok = false
		}
		if !ok {
			b.conn.Close(websocket.StatusPolicyViolation, "bad mac")
			return errors.New("bad frame mac")
		}
		var f frame
		if err := json.Unmarshal(body, &f); err != nil {
			continue
		}
		switch f.T {
		case "devices":
			if !json.Valid(f.Devices) || len(f.Devices) == 0 || f.Devices[0] != '[' {
				continue
			}
			hm.mu.Lock()
			hm.self = f.Self
			hm.devices = append(json.RawMessage(nil), f.Devices...)
			hm.lastSeen = time.Now()
			hm.dirty = true
			hm.notify()
			h.persistLocked(hm, false)
			hm.mu.Unlock()
		case "result":
			b.complete(f.RID, Result{OK: f.OK, Error: f.Error})
		}
	}
}

// persistLocked writes the snapshot to the store at most every
// persistInterval (or now if forced). Caller holds hm.mu.
func (h *Hub) persistLocked(hm *home, force bool) {
	if !hm.dirty || (!force && time.Since(hm.lastPersist) < persistInterval) {
		return
	}
	if err := h.store.SaveSnapshot(hm.id, hm.lastSeen, hm.fw, hm.self, string(hm.devices)); err != nil {
		h.log.Warn("save snapshot", "home", hm.id, "err", err)
		return
	}
	hm.dirty = false
	hm.lastPersist = time.Now()
}

// Sync asks the bridge for a fresh device list (no-op when offline).
func (h *Hub) Sync(ctx context.Context, id string) {
	hm, err := h.get(id)
	if err != nil {
		return
	}
	hm.mu.Lock()
	b := hm.bridge
	hm.mu.Unlock()
	if b != nil {
		_ = b.send(ctx, []byte(`{"t":"sync"}`))
	}
}

// Shutdown saves every snapshot.
func (h *Hub) Shutdown() {
	h.mu.Lock()
	homes := make([]*home, 0, len(h.homes))
	for _, hm := range h.homes {
		homes = append(homes, hm)
	}
	h.mu.Unlock()
	for _, hm := range homes {
		hm.mu.Lock()
		h.persistLocked(hm, true)
		hm.mu.Unlock()
	}
}
