// Package store keeps the origin's durable state in SQLite: homes (with their
// keys and the last device list) and the app tokens issued for them.
package store

import (
	"crypto/rand"
	"crypto/sha256"
	"crypto/subtle"
	"database/sql"
	"encoding/hex"
	"errors"
	"fmt"
	"time"

	_ "modernc.org/sqlite"
)

var (
	ErrNotFound = errors.New("not found")
	ErrWrongKey = errors.New("wrong key")
)

type Home struct {
	ID       string
	Name     string
	Key      []byte // 32 bytes
	Created  time.Time
	LastSeen time.Time // zero if the bridge never connected
	Firmware string
	Self     uint32
	Devices  string // JSON array, "[]" if unknown
}

type Store struct{ db *sql.DB }

const schema = `
CREATE TABLE IF NOT EXISTS homes (
	id        TEXT PRIMARY KEY,
	name      TEXT NOT NULL,
	key       BLOB NOT NULL,
	created   INTEGER NOT NULL,
	last_seen INTEGER NOT NULL DEFAULT 0,
	fw        TEXT NOT NULL DEFAULT '',
	self      INTEGER NOT NULL DEFAULT 0,
	devices   TEXT NOT NULL DEFAULT '[]'
);
CREATE TABLE IF NOT EXISTS tokens (
	hash        TEXT PRIMARY KEY,
	home        TEXT NOT NULL REFERENCES homes(id) ON DELETE CASCADE,
	device_name TEXT NOT NULL,
	created     INTEGER NOT NULL,
	last_used   INTEGER NOT NULL
);
CREATE INDEX IF NOT EXISTS tokens_home ON tokens(home);
`

func Open(path string) (*Store, error) {
	db, err := sql.Open("sqlite", "file:"+path+"?_pragma=journal_mode(WAL)&_pragma=busy_timeout(10000)&_pragma=foreign_keys(1)&_pragma=synchronous(NORMAL)")
	if err != nil {
		return nil, err
	}
	db.SetMaxOpenConns(1)
	if _, err := db.Exec(schema); err != nil {
		db.Close()
		return nil, fmt.Errorf("schema: %w", err)
	}
	return &Store{db: db}, nil
}

func (s *Store) Close() error { return s.db.Close() }

func ms(t time.Time) int64 {
	if t.IsZero() {
		return 0
	}
	return t.UnixMilli()
}

func fromMs(v int64) time.Time {
	if v == 0 {
		return time.Time{}
	}
	return time.UnixMilli(v)
}

func (s *Store) Home(id string) (*Home, error) {
	var h Home
	var created, lastSeen int64
	err := s.db.QueryRow(`SELECT id, name, key, created, last_seen, fw, self, devices FROM homes WHERE id = ?`, id).
		Scan(&h.ID, &h.Name, &h.Key, &created, &lastSeen, &h.Firmware, &h.Self, &h.Devices)
	if errors.Is(err, sql.ErrNoRows) {
		return nil, ErrNotFound
	}
	if err != nil {
		return nil, err
	}
	h.Created, h.LastSeen = fromMs(created), fromMs(lastSeen)
	return &h, nil
}

// Claim creates the home if it is new, or checks the key of an existing one.
func (s *Store) Claim(id string, key []byte, name string) (*Home, error) {
	h, err := s.Home(id)
	if errors.Is(err, ErrNotFound) {
		_, err = s.db.Exec(`INSERT INTO homes (id, name, key, created) VALUES (?, ?, ?, ?) ON CONFLICT(id) DO NOTHING`,
			id, name, key, time.Now().UnixMilli())
		if err != nil {
			return nil, err
		}
		h, err = s.Home(id)
	}
	if err != nil {
		return nil, err
	}
	if subtle.ConstantTimeCompare(h.Key, key) != 1 {
		return nil, ErrWrongKey
	}
	return h, nil
}

func (s *Store) Rename(id, name string) error {
	_, err := s.db.Exec(`UPDATE homes SET name = ? WHERE id = ?`, name, id)
	return err
}

// SaveSnapshot stores the bridge's last device list.
func (s *Store) SaveSnapshot(id string, lastSeen time.Time, fw string, self uint32, devices string) error {
	_, err := s.db.Exec(`UPDATE homes SET last_seen = ?, fw = ?, self = ?, devices = ? WHERE id = ?`,
		ms(lastSeen), fw, self, devices, id)
	return err
}

func hashToken(token string) string {
	sum := sha256.Sum256([]byte(token))
	return hex.EncodeToString(sum[:])
}

// NewToken issues an app token for the home.
func (s *Store) NewToken(home, deviceName string) (string, error) {
	var b [24]byte
	if _, err := rand.Read(b[:]); err != nil {
		return "", err
	}
	token := "lht_" + hex.EncodeToString(b[:])
	now := time.Now().UnixMilli()
	_, err := s.db.Exec(`INSERT INTO tokens (hash, home, device_name, created, last_used) VALUES (?, ?, ?, ?, ?)`,
		hashToken(token), home, deviceName, now, now)
	return token, err
}

// TokenHome returns the home a token belongs to, and marks the token used.
func (s *Store) TokenHome(token string) (string, error) {
	var home string
	var lastUsed int64
	h := hashToken(token)
	err := s.db.QueryRow(`SELECT home, last_used FROM tokens WHERE hash = ?`, h).Scan(&home, &lastUsed)
	if errors.Is(err, sql.ErrNoRows) {
		return "", ErrNotFound
	}
	if err != nil {
		return "", err
	}
	if now := time.Now().UnixMilli(); now-lastUsed > int64(time.Hour/time.Millisecond) {
		_, _ = s.db.Exec(`UPDATE tokens SET last_used = ? WHERE hash = ?`, now, h)
	}
	return home, nil
}

func (s *Store) RevokeToken(token string) error {
	_, err := s.db.Exec(`DELETE FROM tokens WHERE hash = ?`, hashToken(token))
	return err
}

// PruneTokens drops tokens unused for `idle`.
func (s *Store) PruneTokens(idle time.Duration) error {
	_, err := s.db.Exec(`DELETE FROM tokens WHERE last_used < ?`, time.Now().Add(-idle).UnixMilli())
	return err
}
