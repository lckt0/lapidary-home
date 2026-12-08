package hub

import (
	"crypto/hmac"
	"crypto/rand"
	"crypto/sha256"
	"encoding/hex"
	"strconv"
)

// Wire format of docs/cloud.md §2.

const macHexLen = 32 // 16 bytes of HMAC-SHA256

func mac(key []byte, msg string) []byte {
	m := hmac.New(sha256.New, key)
	m.Write([]byte(msg))
	return m.Sum(nil)
}

func macHex(key []byte, msg string) string { return hex.EncodeToString(mac(key, msg)) }

func Nonce() string {
	var b [16]byte
	if _, err := rand.Read(b[:]); err != nil {
		panic(err)
	}
	return hex.EncodeToString(b[:])
}

// DeviceMAC is what the bridge sends in "hello".
func DeviceMAC(key []byte, serverNonce, deviceNonce string) string {
	return macHex(key, "lh1|dev|"+serverNonce+"|"+deviceNonce)
}

// ServerMAC is what the origin sends in "welcome".
func ServerMAC(key []byte, serverNonce, deviceNonce string) string {
	return macHex(key, "lh1|srv|"+deviceNonce+"|"+serverNonce)
}

func SessionKey(key []byte, serverNonce, deviceNonce string) []byte {
	return mac(key, "lh1|session|"+serverNonce+"|"+deviceNonce)
}

// Signer signs or checks the frames of one direction of a connection.
type Signer struct {
	key     []byte
	dir     string
	counter uint64
}

func NewSigner(session []byte, dir string) *Signer { return &Signer{key: session, dir: dir} }

func (s *Signer) tag(body []byte) string {
	return macHex(s.key, s.dir+":"+strconv.FormatUint(s.counter, 10)+":"+string(body))[:macHexLen]
}

// Sign returns the frame for body and advances the counter.
func (s *Signer) Sign(body []byte) []byte {
	t := s.tag(body)
	s.counter++
	return append([]byte(t), body...)
}

// Open checks a frame and returns its JSON body.
func (s *Signer) Open(frame []byte) ([]byte, bool) {
	if len(frame) < macHexLen {
		return nil, false
	}
	body := frame[macHexLen:]
	if !hmac.Equal([]byte(s.tag(body)), frame[:macHexLen]) {
		return nil, false
	}
	s.counter++
	return body, true
}
