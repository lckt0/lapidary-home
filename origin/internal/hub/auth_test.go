package hub

import (
	"encoding/hex"
	"strings"
	"testing"
)

// Same vectors as test/host/run.sh, which checks the firmware's code.
func TestVectors(t *testing.T) {
	key, _ := hex.DecodeString(strings.Repeat("7c", 32))
	sn, dn := "00112233445566778899aabbccddeeff", "ffeeddccbbaa99887766554433221100"
	if got := DeviceMAC(key, sn, dn); got != "970bf7ce22d0e020f2cec4e4d26561d6777cf8a9a0f13aa47ff8582cefc9bff1" {
		t.Errorf("device mac %s", got)
	}
	if got := ServerMAC(key, sn, dn); got != "79b0bfe9552c877eebd1a00ad3cba4cf97d0381c8955e81f85aff49f15012366" {
		t.Errorf("server mac %s", got)
	}
	session := SessionKey(key, sn, dn)
	if got := hex.EncodeToString(session); got != "fe692c3274bcafcc28d5a14d21705ecd3cd6f10fcf189be3cb6a15d5f7c51a18" {
		t.Errorf("session %s", got)
	}
	// Sealed frames computed with Python's cryptography package (an independent
	// ChaCha20) — test/host/run.sh checks the firmware against the same values.
	body := []byte(`{"t":"result","rid":7,"ok":true}`)
	frame := NewSigner(session, "d").Sign(body)
	if got := hex.EncodeToString(frame); got != "ecbc8ea47b1c8e5b4c0fef53457e717fdabe960519ab09bbbdf3a87fd2d15bc6129382ebe240fe2efb7e7e6a30098502" {
		t.Errorf("d0 frame %s", got)
	}
	in := NewSigner(session, "s")
	in.counter = 5
	want, _ := hex.DecodeString("a17ae0c539571134a5fbfd41ec0917188ae702a83c60294141bed8ac")
	if got, ok := in.Open(want); !ok || string(got) != `{"t":"sync"}` {
		t.Errorf("s5 open %q %v", got, ok)
	}
}
