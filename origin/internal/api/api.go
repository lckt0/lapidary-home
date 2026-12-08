// Package api serves the origin's HTTP API (docs/cloud.md §2–3).
package api

import (
	"context"
	"encoding/hex"
	"encoding/json"
	"errors"
	"log/slog"
	"net"
	"net/http"
	"strings"
	"sync"
	"time"
	"unicode/utf8"

	"github.com/coder/websocket"

	"lapidarydev.com/home-origin/internal/hub"
	"lapidarydev.com/home-origin/internal/store"
)

type Config struct {
	// TrustProxy: take the client address from CF-Connecting-IP /
	// X-Forwarded-For (only behind a proxy that sets them).
	TrustProxy bool
	Version    string
}

type Server struct {
	cfg   Config
	store *store.Store
	hub   *hub.Hub
	log   *slog.Logger

	claimLimit *limiter
	cmdLimit   *limiter
}

func New(cfg Config, st *store.Store, h *hub.Hub, log *slog.Logger) *Server {
	return &Server{
		cfg: cfg, store: st, hub: h, log: log,
		claimLimit: newLimiter(10, time.Minute),
		cmdLimit:   newLimiter(30, 10*time.Second),
	}
}

func (s *Server) Handler() http.Handler {
	mux := http.NewServeMux()
	mux.HandleFunc("GET /{$}", s.index)
	mux.HandleFunc("GET /healthz", func(w http.ResponseWriter, _ *http.Request) { w.Write([]byte("ok\n")) })
	mux.HandleFunc("GET /api/v1/hub", s.hub.ServeBridge)
	mux.HandleFunc("POST /api/v1/claim", s.claim)
	mux.HandleFunc("GET /api/v1/home", s.authed(s.getHome))
	mux.HandleFunc("PATCH /api/v1/home", s.authed(s.patchHome))
	mux.HandleFunc("POST /api/v1/home/cmd", s.authed(s.command))
	mux.HandleFunc("GET /api/v1/home/live", s.authed(s.live))
	mux.HandleFunc("DELETE /api/v1/session", s.authed(s.logout))
	mux.HandleFunc("/api/", func(w http.ResponseWriter, _ *http.Request) {
		writeError(w, http.StatusNotFound, "not_found", "No such endpoint.")
	})
	return mux
}

// ---------- helpers ----------

func writeJSON(w http.ResponseWriter, status int, v any) {
	w.Header().Set("Content-Type", "application/json")
	w.Header().Set("Cache-Control", "no-store")
	w.WriteHeader(status)
	_ = json.NewEncoder(w).Encode(v)
}

func writeError(w http.ResponseWriter, status int, code, message string) {
	writeJSON(w, status, map[string]any{"error": map[string]string{"code": code, "message": message}})
}

func (s *Server) clientIP(r *http.Request) string {
	if s.cfg.TrustProxy {
		if ip := r.Header.Get("CF-Connecting-IP"); ip != "" {
			return ip
		}
		if xff := r.Header.Get("X-Forwarded-For"); xff != "" {
			return strings.TrimSpace(strings.Split(xff, ",")[0])
		}
	}
	host, _, err := net.SplitHostPort(r.RemoteAddr)
	if err != nil {
		return r.RemoteAddr
	}
	return host
}

func decode(w http.ResponseWriter, r *http.Request, v any) bool {
	r.Body = http.MaxBytesReader(w, r.Body, 16<<10)
	if err := json.NewDecoder(r.Body).Decode(v); err != nil {
		writeError(w, http.StatusBadRequest, "bad_request", "The request body is not valid JSON.")
		return false
	}
	return true
}

func cleanName(name string, max int) (string, bool) {
	name = strings.TrimSpace(name)
	if name == "" || !utf8.ValidString(name) || utf8.RuneCountInString(name) > max {
		return "", false
	}
	return name, true
}

type ctxKey struct{}

type auth struct {
	token string
	home  string
}

func (s *Server) authed(next http.HandlerFunc) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		token, ok := strings.CutPrefix(r.Header.Get("Authorization"), "Bearer ")
		if !ok {
			token = r.URL.Query().Get("token")
		}
		token = strings.TrimSpace(token)
		if !strings.HasPrefix(token, "lht_") {
			writeError(w, http.StatusUnauthorized, "unauthorized", "Sign in again.")
			return
		}
		home, err := s.store.TokenHome(token)
		if errors.Is(err, store.ErrNotFound) {
			writeError(w, http.StatusUnauthorized, "unauthorized", "Sign in again.")
			return
		}
		if err != nil {
			s.serverError(w, err)
			return
		}
		next(w, r.WithContext(context.WithValue(r.Context(), ctxKey{}, auth{token, home})))
	}
}

func authOf(r *http.Request) auth { return r.Context().Value(ctxKey{}).(auth) }

func (s *Server) serverError(w http.ResponseWriter, err error) {
	s.log.Error("request failed", "err", err)
	writeError(w, http.StatusInternalServerError, "server_error", "Something went wrong; try again.")
}

// ---------- handlers ----------

func (s *Server) index(w http.ResponseWriter, _ *http.Request) {
	w.Header().Set("Content-Type", "text/html; charset=utf-8")
	w.Write([]byte(`<!doctype html><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Lapidary Home origin</title>
<style>body{font:16px/1.5 system-ui,sans-serif;background:#000;color:#eee;max-width:40rem;margin:4rem auto;padding:0 1rem}code{background:#1c1c1c;padding:.1rem .3rem}</style>
<h1>Lapidary Home</h1><p>Bu sunucu bir Lapidary Home <b>origin</b>'idir: evdeki köprü kartlarını Lapidary Home uygulamasına bağlar.</p>
<p>Kurulumda origin olarak bu adresi girin.</p><p><small>` + s.cfg.Version + `</small></p>`))
}

type claimRequest struct {
	Home       string `json:"home"`
	Key        string `json:"key"`
	Name       string `json:"name"`
	DeviceName string `json:"device_name"`
}

func (s *Server) claim(w http.ResponseWriter, r *http.Request) {
	if !s.claimLimit.allow(s.clientIP(r)) {
		w.Header().Set("Retry-After", "60")
		writeError(w, http.StatusTooManyRequests, "rate_limited", "Too many attempts; wait a minute.")
		return
	}
	var req claimRequest
	if !decode(w, r, &req) {
		return
	}
	key, err := hex.DecodeString(req.Key)
	if !hub.HomeIDPattern.MatchString(req.Home) || err != nil || len(key) != 32 || strings.ToLower(req.Key) != req.Key {
		writeError(w, http.StatusBadRequest, "bad_request", "Invalid home id or key.")
		return
	}
	name := "Ev"
	if req.Name != "" {
		n, ok := cleanName(req.Name, 40)
		if !ok {
			writeError(w, http.StatusBadRequest, "bad_request", "Invalid home name.")
			return
		}
		name = n
	}
	device, ok := cleanName(req.DeviceName, 60)
	if !ok {
		device = "Phone"
	}
	if _, err := s.store.Claim(req.Home, key, name); errors.Is(err, store.ErrWrongKey) {
		writeError(w, http.StatusForbidden, "wrong_key", "This home exists with another key.")
		return
	} else if err != nil {
		s.serverError(w, err)
		return
	}
	token, err := s.store.NewToken(req.Home, device)
	if err != nil {
		s.serverError(w, err)
		return
	}
	view, err := s.hub.View(req.Home)
	if err != nil {
		s.serverError(w, err)
		return
	}
	s.log.Info("home claimed", "home", req.Home, "device", device)
	writeJSON(w, http.StatusOK, map[string]any{"token": token, "home": view})
}

func (s *Server) getHome(w http.ResponseWriter, r *http.Request) {
	view, err := s.hub.View(authOf(r).home)
	if err != nil {
		s.serverError(w, err)
		return
	}
	writeJSON(w, http.StatusOK, view)
}

func (s *Server) patchHome(w http.ResponseWriter, r *http.Request) {
	var req struct {
		Name string `json:"name"`
	}
	if !decode(w, r, &req) {
		return
	}
	name, ok := cleanName(req.Name, 40)
	if !ok {
		writeError(w, http.StatusBadRequest, "bad_request", "Invalid home name.")
		return
	}
	id := authOf(r).home
	if err := s.hub.Rename(id, name); err != nil {
		s.serverError(w, err)
		return
	}
	s.getHome(w, r)
}

func (s *Server) command(w http.ResponseWriter, r *http.Request) {
	a := authOf(r)
	if !s.cmdLimit.allow(a.home) {
		w.Header().Set("Retry-After", "5")
		writeError(w, http.StatusTooManyRequests, "rate_limited", "Too many commands; slow down.")
		return
	}
	var req struct {
		ID   uint32          `json:"id"`
		Cmd  string          `json:"cmd"`
		Args json.RawMessage `json:"args"`
	}
	if !decode(w, r, &req) {
		return
	}
	if len(req.Args) > 0 && (req.Args[0] != '{' || !json.Valid(req.Args)) {
		writeError(w, http.StatusBadRequest, "bad_request", "args must be an object.")
		return
	}
	if req.ID == 0 || !hub.Allowed(req.Cmd) {
		writeError(w, http.StatusBadRequest, "bad_request", "Unknown or forbidden command.")
		return
	}
	res, err := s.hub.Command(r.Context(), a.home, req.ID, req.Cmd, req.Args)
	switch {
	case errors.Is(err, hub.ErrOffline):
		writeError(w, http.StatusConflict, "offline", "The home is not connected.")
	case errors.Is(err, hub.ErrTimeout):
		writeError(w, http.StatusGatewayTimeout, "timeout", "The home did not answer.")
	case err != nil:
		s.serverError(w, err)
	default:
		writeJSON(w, http.StatusOK, res)
	}
}

func (s *Server) live(w http.ResponseWriter, r *http.Request) {
	id := authOf(r).home
	conn, err := websocket.Accept(w, r, &websocket.AcceptOptions{InsecureSkipVerify: true})
	if err != nil {
		return
	}
	defer conn.CloseNow()
	changes, unsubscribe, err := s.hub.Subscribe(id)
	if err != nil {
		conn.Close(websocket.StatusInternalError, "")
		return
	}
	defer unsubscribe()
	// The app sends nothing; CloseRead notices when it goes away.
	ctx := conn.CloseRead(r.Context())
	s.hub.Sync(ctx, id)

	ping := time.NewTicker(30 * time.Second)
	defer ping.Stop()
	push := func() error {
		view, err := s.hub.View(id)
		if err != nil {
			return err
		}
		msg, _ := json.Marshal(map[string]any{"t": "home", "home": view})
		wctx, cancel := context.WithTimeout(ctx, 10*time.Second)
		defer cancel()
		return conn.Write(wctx, websocket.MessageText, msg)
	}
	if push() != nil {
		return
	}
	for {
		select {
		case <-ctx.Done():
			return
		case <-changes:
			// Coalesce bursts (a moving curtain reports every second).
			time.Sleep(100 * time.Millisecond)
			if push() != nil {
				return
			}
		case <-ping.C:
			pctx, cancel := context.WithTimeout(ctx, 15*time.Second)
			err := conn.Ping(pctx)
			cancel()
			if err != nil {
				return
			}
		}
	}
}

func (s *Server) logout(w http.ResponseWriter, r *http.Request) {
	if err := s.store.RevokeToken(authOf(r).token); err != nil {
		s.serverError(w, err)
		return
	}
	w.WriteHeader(http.StatusNoContent)
}

// ---------- rate limiting ----------

// limiter allows `n` events per `window` per key (fixed window).
type limiter struct {
	n      int
	window time.Duration

	mu     sync.Mutex
	counts map[string]*bucket
}

type bucket struct {
	start time.Time
	count int
}

func newLimiter(n int, window time.Duration) *limiter {
	return &limiter{n: n, window: window, counts: map[string]*bucket{}}
}

func (l *limiter) allow(key string) bool {
	l.mu.Lock()
	defer l.mu.Unlock()
	now := time.Now()
	if len(l.counts) > 10000 {
		for k, b := range l.counts {
			if now.Sub(b.start) > l.window {
				delete(l.counts, k)
			}
		}
	}
	b := l.counts[key]
	if b == nil || now.Sub(b.start) > l.window {
		l.counts[key] = &bucket{start: now, count: 1}
		return true
	}
	b.count++
	return b.count <= l.n
}
