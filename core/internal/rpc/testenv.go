package rpc

import (
	"context"
	"log"
	"net/netip"
	"runtime"
	"time"

	"ThroneCore/internal/boxmain"
	"ThroneCore/internal/netmon"
	"ThroneCore/internal/physicaldns"
	"ThroneCore/internal/probe"
	"ThroneCore/internal/testenv"

	C "github.com/sagernet/sing-box/constant"
	"github.com/sagernet/sing-box/option"
)

type OutOfTunnelOpts struct {
	Enabled           bool
	PhysicalInterface string
	PhysicalResolvers []string
	AutoRedirectMark  uint32
}

// `current` measures the running instance instead of building one, and owns nothing.
func prepareTestEnv(current bool, needXray bool, xrayConfig string, xrayFullConfigs []string,
	coreConfig string, tags []string, useDefaultOutbound bool,
	xrayDNSStrategy string, oot ...OutOfTunnelOpts) (*testenv.Env[*boxmain.Box], error) {

	if current {
		box := currentBox()
		if box == nil {
			return nil, errInstanceNotRunning
		}
		return testenv.Current(box, tags, useDefaultOutbound), nil
	}

	var ootOpts OutOfTunnelOpts
	if len(oot) > 0 {
		ootOpts = oot[0]
	}

	request := testenv.Request{
		NeedXray:           needXray,
		XrayConfig:         xrayConfig,
		XrayFullConfigs:    xrayFullConfigs,
		XrayDNSStrategy:    xrayDNSStrategy,
		Tags:               tags,
		UseDefaultOutbound: useDefaultOutbound,
	}
	return testenv.Prepare(request, currentEgress, func(publish func(context.Context)) (*boxmain.Box, func(), error) {
		var probeRoutes probe.XrayProbeRoutes
		box, cancel, err := boxmain.Create([]byte(coreConfig), publish, func(options *option.Options) {
			if ootOpts.Enabled {
				applyOutOfTunnelOptions(options, ootOpts)
			} else {
				applyAutoRedirectMark(options, autoRedirectMark.Load())
			}
			probe.LimitWireGuardWorkers(options)
			probeRoutes = probe.CollectXrayProbeRoutes(options, xrayConfig, xrayFullConfigs)
		})
		if err != nil {
			return nil, nil, err
		}
		probeRoutes.Register(box.Context())
		return box, func() {
			box.CloseWithTimeout(cancel, 2*time.Second, log.Println, false)
		}, nil
	})
}

func applyOutOfTunnelOptions(options *option.Options, oot OutOfTunnelOpts) {
	if options.Route == nil {
		options.Route = &option.RouteOptions{}
	}
	physIface := oot.PhysicalInterface
	if physIface == "" || physicaldns.IsTunInterfaceName(physIface) {
		if ifc := netmon.DefaultInterface(); ifc != nil && !physicaldns.IsTunInterfaceName(ifc.Name) {
			physIface = ifc.Name
		} else {
			physIface = ""
		}
	}
	if physIface != "" {
		// sing-box ignores route.default_interface when auto_detect_interface is true.
		options.Route.AutoDetectInterface = false
		options.Route.DefaultInterface = physIface
	}
	if runtime.GOOS == "linux" && oot.AutoRedirectMark != 0 {
		applyAutoRedirectMark(options, oot.AutoRedirectMark)
	}
	// Rewrite local / physical-direct DNS servers to explicit typed physical resolvers (or IP literals fallback).
	if options.DNS != nil {
		var raw []netip.Addr
		for _, s := range oot.PhysicalResolvers {
			if a, err := netip.ParseAddr(s); err == nil {
				raw = append(raw, a)
			}
		}
		if len(raw) == 0 {
			raw = PhysicalResolversSnapshot()
		}
		filtered := physicaldns.FilterResolvers(raw, physIface)
		if len(filtered) > 0 {
			chosen := filtered[0].String()
			for i := range options.DNS.Servers {
				srv := &options.DNS.Servers[i]
				if srv.Type == C.DNSTypeLocal || srv.Type == physicaldns.TypePhysicalDirect {
					srv.Type = C.DNSTypeUDP
					srv.Options = &option.RemoteDNSServerOptions{
						DNSServerAddressOptions: option.DNSServerAddressOptions{
							Server: chosen,
						},
					}
				}
			}
		}
	}
}

// A probe box has no tun to mark its sockets, so the running Tun's auto_redirect nftables rules would capture them.
func applyAutoRedirectMark(options *option.Options, mark uint32) {
	if mark == 0 {
		return
	}
	for _, inbound := range options.Inbounds {
		// sing-box refuses route.default_mark next to its own tun auto_redirect.
		if inbound.Type == C.TypeTun {
			return
		}
	}
	if options.Route == nil {
		options.Route = &option.RouteOptions{}
	}
	if options.Route.DefaultMark == 0 {
		options.Route.DefaultMark = option.FwMark(mark)
	}
}
