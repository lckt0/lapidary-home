// lh-origin: the Lapidary Home origin server.
//
//	lh-origin serve    run the server (LH_ADDR, LH_DATA, LH_TRUST_PROXY)
//	lh-origin health   exit 0 if the local server answers (container health check)
package main

import (
	"context"
	"errors"
	"fmt"
	"log/slog"
	"net/http"
	"os"
	"os/signal"
	"path/filepath"
	"syscall"
	"time"

	"lapidarydev.com/home-origin/internal/api"
	"lapidarydev.com/home-origin/internal/hub"
	"lapidarydev.com/home-origin/internal/store"
)

var version = "dev"

func env(name, def string) string {
	if v := os.Getenv(name); v != "" {
		return v
	}
	return def
}

func main() {
	cmd := "serve"
	if len(os.Args) > 1 {
		cmd = os.Args[1]
	}
	switch cmd {
	case "serve":
		if err := serve(); err != nil {
			fmt.Fprintln(os.Stderr, err)
			os.Exit(1)
		}
	case "health":
		addr := env("LH_ADDR", ":8080")
		if addr[0] == ':' {
			addr = "127.0.0.1" + addr
		}
		c := http.Client{Timeout: 3 * time.Second}
		resp, err := c.Get("http://" + addr + "/healthz")
		if err != nil || resp.StatusCode != http.StatusOK {
			os.Exit(1)
		}
	case "version":
		fmt.Println(version)
	default:
		fmt.Fprintln(os.Stderr, "usage: lh-origin [serve|health|version]")
		os.Exit(2)
	}
}

func serve() error {
	log := slog.New(slog.NewTextHandler(os.Stderr, nil))
	data := env("LH_DATA", "./data")
	if err := os.MkdirAll(data, 0o750); err != nil {
		return err
	}
	st, err := store.Open(filepath.Join(data, "origin.db"))
	if err != nil {
		return err
	}
	defer st.Close()

	h := hub.New(st, log)
	srv := api.New(api.Config{TrustProxy: env("LH_TRUST_PROXY", "") == "true", Version: version}, st, h, log)
	httpSrv := &http.Server{
		Addr:              env("LH_ADDR", ":8080"),
		Handler:           srv.Handler(),
		ReadHeaderTimeout: 10 * time.Second,
	}

	ctx, stop := signal.NotifyContext(context.Background(), os.Interrupt, syscall.SIGTERM)
	defer stop()
	go func() {
		t := time.NewTicker(24 * time.Hour)
		defer t.Stop()
		for {
			if err := st.PruneTokens(365 * 24 * time.Hour); err != nil {
				log.Warn("prune tokens", "err", err)
			}
			select {
			case <-ctx.Done():
				return
			case <-t.C:
			}
		}
	}()
	go func() {
		<-ctx.Done()
		sctx, cancel := context.WithTimeout(context.Background(), 5*time.Second)
		defer cancel()
		_ = httpSrv.Shutdown(sctx)
	}()

	log.Info("Lapidary Home origin", "version", version, "addr", httpSrv.Addr, "data", data)
	err = httpSrv.ListenAndServe()
	h.Shutdown()
	if errors.Is(err, http.ErrServerClosed) {
		return nil
	}
	return err
}
