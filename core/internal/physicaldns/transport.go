package physicaldns

import (
	"context"
	"errors"
	"net"
	"net/netip"
	"runtime"
	"slices"
	"strings"
	"sync"
	"sync/atomic"
	"syscall"
	"time"

	"ThroneCore/internal/netmon"

	"github.com/sagernet/sing-box/adapter"
	C "github.com/sagernet/sing-box/constant"
	"github.com/sagernet/sing-box/dns"
	"github.com/sagernet/sing-box/dns/transport"
	"github.com/sagernet/sing-box/log"
	"github.com/sagernet/sing-box/option"
	tun "github.com/sagernet/sing-tun"
	"github.com/sagernet/sing/common/control"
	E "github.com/sagernet/sing/common/exceptions"
	M "github.com/sagernet/sing/common/metadata"
	N "github.com/sagernet/sing/common/network"

	mDNS "github.com/miekg/dns"
)

const (
	TypePhysicalDirect = "physical-direct"
	dnsTimeout         = 5 * time.Second
	dnsAttempts        = 2
)

var fallbackLiterals = []netip.Addr{
	netip.MustParseAddr("1.1.1.1"),
	netip.MustParseAddr("2606:4700:4700::1111"),
}

// PhysicalDirectOptions configures the in-process physical-NIC DNS transport.
type PhysicalDirectOptions struct {
	option.LocalDNSServerOptions
	AutoRedirectOutputMark uint32 `json:"auto_redirect_output_mark,omitempty"`
}

// Register installs the physical-direct DNS transport into a box's DNSTransportRegistry.
func Register(registry *dns.TransportRegistry) {
	dns.RegisterTransport[option.LocalDNSServerOptions](registry, TypePhysicalDirect,
		func(ctx context.Context, logger log.ContextLogger, tag string, options option.LocalDNSServerOptions) (adapter.DNSTransport, error) {
			return NewTransport(ctx, logger, tag, options)
		})
}

type Transport struct {
	dns.TransportAdapter
	ctx             context.Context
	logger          log.ContextLogger
	dialer          N.Dialer
	outputMark      uint32
	serverSet       atomic.Pointer[serverSet]
	serverSetAccess sync.Mutex
}

type serverSet struct {
	key        string
	transports []adapter.DNSTransport
	scope      *adapter.Scope
}

func (s *serverSet) close() error {
	if s.scope != nil {
		return s.scope.Close()
	}
	return nil
}

func NewTransport(ctx context.Context, logger log.ContextLogger, tag string, options option.LocalDNSServerOptions) (*Transport, error) {
	return &Transport{
		TransportAdapter: dns.NewTransportAdapterWithLocalOptions(C.DNSTypeLocal, tag, options),
		ctx:              ctx,
		logger:           logger,
		dialer:           &physicalDialer{},
	}, nil
}

func (t *Transport) Start(stage adapter.StartStage, scope *adapter.Scope) error {
	if stage == adapter.StartStateInitialize && scope != nil {
		scope.Add(func() error {
			if ss := t.serverSet.Swap(nil); ss != nil {
				return ss.close()
			}
			return nil
		})
	}
	return nil
}

func (t *Transport) Reset() {
	if ss := t.serverSet.Load(); ss != nil {
		for _, tr := range ss.transports {
			tr.Reset()
		}
	}
}

func (t *Transport) ExchangeAsync(ctx context.Context, message *mDNS.Msg, callback func(response *mDNS.Msg, err error)) {
	go func() {
		resp, err := t.Exchange(ctx, message)
		callback(resp, err)
	}()
}

func (t *Transport) Exchange(ctx context.Context, message *mDNS.Msg) (*mDNS.Msg, error) {
	ss, err := t.ensureServers()
	if err != nil {
		return nil, err
	}
	if ss == nil || len(ss.transports) == 0 {
		return nil, errors.New("physical-direct: no DNS servers available")
	}
	fqdn := ""
	if len(message.Question) > 0 {
		fqdn = message.Question[0].Name
	}
	exchangers := make([]transport.AsyncExchanger, 0, dnsAttempts*len(ss.transports))
	for range dnsAttempts {
		for _, tr := range ss.transports {
			exchangers = append(exchangers, func(ctx context.Context, cb func(*mDNS.Msg, error)) {
				attemptCtx, cancel := context.WithTimeout(ctx, dnsTimeout)
				tr.ExchangeAsync(attemptCtx, transport.NewFanOutRequest(message, fqdn, false), func(resp *mDNS.Msg, err error) {
					cancel()
					cb(resp, err)
				})
			})
		}
	}
	done := make(chan struct{})
	var (
		resp    *mDNS.Msg
		lastErr error
	)
	go func() {
		defer close(done)
		for _, ex := range exchangers {
			var (
				r *mDNS.Msg
				e error
			)
			wg := sync.WaitGroup{}
			wg.Add(1)
			ex(ctx, func(m *mDNS.Msg, err error) {
				r, e = m, err
				wg.Done()
			})
			wg.Wait()
			if e == nil && r != nil {
				resp = r
				return
			}
			if e != nil {
				lastErr = e
			}
		}
	}()
	select {
	case <-done:
		return resp, lastErr
	case <-ctx.Done():
		return nil, ctx.Err()
	}
}

func (t *Transport) ensureServers() (*serverSet, error) {
	iface := PhysicalDefaultInterface()
	ifaceName := ""
	if iface != nil {
		ifaceName = iface.Name
	}
	addrs := FilterResolvers(nil, ifaceName)
	key := ifaceName + "|" + joinAddrs(addrs)

	if ss := t.serverSet.Load(); ss != nil && ss.key == key {
		return ss, nil
	}
	t.serverSetAccess.Lock()
	defer t.serverSetAccess.Unlock()
	if ss := t.serverSet.Load(); ss != nil && ss.key == key {
		return ss, nil
	}

	scope := adapter.NewScope(t.ctx, t.logger)
	transports := make([]adapter.DNSTransport, 0, len(addrs))
	for _, addr := range addrs {
		saddr := M.SocksaddrFrom(addr, 53)
		tr := transport.NewUDPRaw(t.logger, dns.NewTransportAdapter(C.DNSTypeUDP, "", nil), t.dialer, saddr)
		if err := tr.Start(adapter.StartStateStart, scope); err != nil {
			_ = scope.Close()
			return nil, E.Cause(err, "physical-direct: start transport for ", saddr)
		}
		transports = append(transports, tr)
	}
	next := &serverSet{key: key, transports: transports, scope: scope}
	if old := t.serverSet.Swap(next); old != nil {
		_ = old.close()
	}
	return next, nil
}

// IsTunInterfaceName reports whether an interface name belongs to a TUN adapter.
func IsTunInterfaceName(name string) bool {
	lower := strings.ToLower(strings.TrimSpace(name))
	if lower == "" {
		return false
	}
	return lower == "throne-tun" ||
		strings.HasPrefix(lower, "utun") ||
		strings.HasPrefix(lower, "tun") ||
		strings.HasPrefix(lower, "wintun")
}

// PhysicalDefaultInterface returns the current non-TUN default interface.
func PhysicalDefaultInterface() *control.Interface {
	ifc := netmon.DefaultInterface()
	if ifc == nil || IsTunInterfaceName(ifc.Name) {
		return nil
	}
	return ifc
}

// FilterResolvers drops loopback/unspecified addresses, preserves zoned IPv6 link-local addresses
// bound to ifaceName, and falls back to IPv4+IPv6 literals when no routable resolvers remain.
func FilterResolvers(raw []netip.Addr, ifaceName string) []netip.Addr {
	out := make([]netip.Addr, 0, len(raw))
	for _, addr := range raw {
		addr = addr.Unmap()
		if !addr.IsValid() || addr.IsLoopback() || addr.IsUnspecified() || addr.IsMulticast() {
			continue
		}
		if addr.IsLinkLocalUnicast() {
			if addr.Is4() {
				continue
			}
			if addr.Zone() == "" {
				if ifaceName == "" {
					continue
				}
				addr = addr.WithZone(ifaceName)
			}
		}
		if !slices.Contains(out, addr) {
			out = append(out, addr)
		}
	}
	if len(out) == 0 {
		out = append(out, fallbackLiterals...)
	}
	return out
}

func joinAddrs(addrs []netip.Addr) string {
	parts := make([]string, len(addrs))
	for i, a := range addrs {
		parts[i] = a.String()
	}
	return strings.Join(parts, ",")
}

type physicalDialer struct {
	outputMark uint32
}

func (d *physicalDialer) DialContext(ctx context.Context, network string, destination M.Socksaddr) (net.Conn, error) {
	nd := &net.Dialer{
		Timeout: dnsTimeout,
		Control: d.controlFunc(),
	}
	return nd.DialContext(ctx, network, destination.String())
}

func (d *physicalDialer) ListenPacket(ctx context.Context, destination M.Socksaddr) (net.PacketConn, error) {
	lc := &net.ListenConfig{
		Control: d.controlFunc(),
	}
	return lc.ListenPacket(ctx, "udp", ":0")
}

func (d *physicalDialer) controlFunc() func(network, address string, c syscall.RawConn) error {
	finder := netmon.Finder()
	ifc := PhysicalDefaultInterface()
	var bind control.Func
	if finder != nil && ifc != nil {
		bind = control.BindToInterfaceFunc(finder, func(network, address string) (string, int, error) {
			return ifc.Name, ifc.Index, nil
		})
	}
	mark := d.outputMark
	if runtime.GOOS == "linux" && mark == 0 {
		mark = uint32(tun.DefaultAutoRedirectOutputMark)
	}
	return func(network, address string, c syscall.RawConn) error {
		if bind != nil {
			if err := bind(network, address, c); err != nil {
				return err
			}
		}
		if runtime.GOOS == "linux" && mark != 0 {
			if err := control.RoutingMark(mark)(network, address, c); err != nil && !errors.Is(err, syscall.EPERM) {
				return err
			}
		}
		return nil
	}
}
