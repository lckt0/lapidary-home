package hub

import (
	"crypto/hmac"
	"crypto/rand"
	"crypto/sha256"
	"encoding/binary"
	"encoding/hex"
	"strconv"

	"golang.org/x/crypto/chacha20"
)

// Wire format of docs/cloud.md §2.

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

// Signer seals or opens the frames of one direction of a connection: the JSON
// is encrypted with ChaCha20 (key HMAC(S, "lh1|enc|"+dir), nonce = 4 zero
// bytes + the frame counter as 64-bit little endian) and the ciphertext is
// authenticated with HMAC(S, dir ":" counter ":" ciphertext), first 16 bytes.
// Frame = tag || ciphertext, sent as a binary WebSocket message.
type Signer struct {
	macKey  []byte
	encKey  []byte
	dir     string
	counter uint64
}

const tagLen = 16

func NewSigner(session []byte, dir string) *Signer {
	return &Signer{macKey: session, encKey: mac(session, "lh1|enc|"+dir), dir: dir}
}

func (s *Signer) tag(ciphertext []byte) []byte {
	m := hmac.New(sha256.New, s.macKey)
	m.Write([]byte(s.dir + ":" + strconv.FormatUint(s.counter, 10) + ":"))
	m.Write(ciphertext)
	return m.Sum(nil)[:tagLen]
}

func (s *Signer) crypt(dst, src []byte) {
	var nonce [chacha20.NonceSize]byte
	binary.LittleEndian.PutUint64(nonce[4:], s.counter)
	c, err := chacha20.NewUnauthenticatedCipher(s.encKey, nonce[:])
	if err != nil {
		panic(err)
	}
	c.XORKeyStream(dst, src)
}

// Sign returns the sealed frame for body and advances the counter.
func (s *Signer) Sign(body []byte) []byte {
	frame := make([]byte, tagLen+len(body))
	s.crypt(frame[tagLen:], body)
	copy(frame, s.tag(frame[tagLen:]))
	s.counter++
	return frame
}

// Open checks a frame and returns its JSON body.
func (s *Signer) Open(frame []byte) ([]byte, bool) {
	if len(frame) < tagLen {
		return nil, false
	}
	ciphertext := frame[tagLen:]
	if !hmac.Equal(s.tag(ciphertext), frame[:tagLen]) {
		return nil, false
	}
	body := make([]byte, len(ciphertext))
	s.crypt(body, ciphertext)
	s.counter++
	return body, true
}
