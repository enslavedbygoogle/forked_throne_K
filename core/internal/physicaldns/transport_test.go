package physicaldns

import (
	"net/netip"
	"testing"
)

func TestFilterResolvers(t *testing.T) {
	raw := []netip.Addr{
		netip.MustParseAddr("127.0.0.1"),
		netip.MustParseAddr("::1"),
		netip.MustParseAddr("0.0.0.0"),
		netip.MustParseAddr("169.254.1.1"),
		netip.MustParseAddr("fe80::1"),
		netip.MustParseAddr("fe80::2%eth0"),
		netip.MustParseAddr("8.8.8.8"),
	}
	got := FilterResolvers(raw, "Ethernet")
	want := []netip.Addr{
		netip.MustParseAddr("fe80::1%Ethernet"),
		netip.MustParseAddr("fe80::2%eth0"),
		netip.MustParseAddr("8.8.8.8"),
	}
	if len(got) != len(want) {
		t.Fatalf("got %v, want %v", got, want)
	}
	for i := range want {
		if got[i] != want[i] {
			t.Fatalf("idx %d: got %v, want %v", i, got[i], want[i])
		}
	}
}

func TestFilterResolversFallback(t *testing.T) {
	got := FilterResolvers([]netip.Addr{netip.MustParseAddr("127.0.0.1")}, "")
	if len(got) != 2 || got[0] != netip.MustParseAddr("1.1.1.1") || got[1] != netip.MustParseAddr("2606:4700:4700::1111") {
		t.Fatalf("unexpected fallback: %v", got)
	}
}

func TestIsTunInterfaceName(t *testing.T) {
	for _, name := range []string{"throne-tun", "utun3", "tun0", "wintun"} {
		if !IsTunInterfaceName(name) {
			t.Fatalf("expected %q to be detected as TUN", name)
		}
	}
	for _, name := range []string{"Ethernet", "Wi-Fi", "eth0", "en0"} {
		if IsTunInterfaceName(name) {
			t.Fatalf("expected %q not to be detected as TUN", name)
		}
	}
}
