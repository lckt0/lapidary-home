package hub

import (
	"bytes"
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
	body := []byte(`{"t":"result","rid":7,"ok":true}`)
	frame := NewSigner(session, "d").Sign(body)
	if want := append([]byte("00ea343513e7b0187e5e0152de42a7f4"), body...); !bytes.Equal(frame, want) {
		t.Errorf("frame %s", frame)
	}
}
