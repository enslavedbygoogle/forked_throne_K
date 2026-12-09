package rpc

import "sync/atomic"

var testWorkerMode atomic.Bool

// SetTestWorkerMode marks this core process as Runner #2 (unprivileged out-of-tunnel test worker).
func SetTestWorkerMode(v bool) {
	testWorkerMode.Store(v)
}

// IsTestWorkerMode reports whether this core process is running as Runner #2.
func IsTestWorkerMode() bool {
	return testWorkerMode.Load()
}
