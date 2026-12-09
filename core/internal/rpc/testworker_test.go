package rpc

import (
	"net/netip"
	"testing"

	"github.com/sagernet/sing-box/option"
)

func TestWorkerModeBlocksStartStop(t *testing.T) {
	prev := IsTestWorkerMode()
	SetTestWorkerMode(true)
	defer SetTestWorkerMode(prev)

	if _, err := dispatch("Start", nil); err == nil {
		t.Fatal("expected Start to fail in test-worker mode")
	}
	if _, err := dispatch("Stop", nil); err == nil {
		t.Fatal("expected Stop to fail in test-worker mode")
	}
}

func TestUsableResolverPreservesZonedIPv6LinkLocal(t *testing.T) {
	zoned, _ := netip.ParseAddr("fe80::1%eth0")
	if !usableResolver(zoned) {
		t.Fatalf("expected zoned IPv6 link-local %v to be usable", zoned)
	}
	v4ll, _ := netip.ParseAddr("169.254.1.1")
	if usableResolver(v4ll) {
		t.Fatalf("expected IPv4 link-local %v to be rejected", v4ll)
	}
	loop, _ := netip.ParseAddr("127.0.0.1")
	if usableResolver(loop) {
		t.Fatalf("expected loopback %v to be rejected", loop)
	}
}

func TestApplyOutOfTunnelOptions(t *testing.T) {
	opts := &option.Options{
		Route: &option.RouteOptions{
			AutoDetectInterface: true,
		},
		DNS: &option.DNSOptions{
			Servers: []option.DNSServerOptions{
				{Tag: "dns-direct", Type: "local"},
			},
		},
	}
	applyOutOfTunnelOptions(opts, OutOfTunnelOpts{
		Enabled:           true,
		PhysicalInterface: "Ethernet0",
		PhysicalResolvers: []string{"127.0.0.1", "8.8.8.8"},
	})
	if opts.Route.AutoDetectInterface {
		t.Fatal("expected AutoDetectInterface to be false when DefaultInterface is set")
	}
	if opts.Route.DefaultInterface != "Ethernet0" {
		t.Fatalf("expected DefaultInterface=Ethernet0, got %q", opts.Route.DefaultInterface)
	}
	if opts.DNS.Servers[0].Type != "udp" {
		t.Fatalf("expected rewritten DNS server type=udp, got %q", opts.DNS.Servers[0].Type)
	}
}
