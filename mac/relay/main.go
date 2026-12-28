// Command charm-network belongs to the native app. Its private pipes carry
// status and short-lived browser links. Only a paired watch can request its Pet.
package main

import (
	"bufio"
	"context"
	"encoding/json"
	"errors"
	"io"
	"log"
	"os"
	"os/signal"
	"path/filepath"
	"strings"
	"sync/atomic"
	"syscall"
	"time"

	"github.com/YusukeIt0/dot-charm/mac/relay/internal/hostpaths"
	"tailscale.com/envknob"
	"tailscale.com/tsnet"
)

func main() {
	// A shell's machine credentials, custom control plane and proxy settings
	// must never select the account used by this app.
	for _, item := range os.Environ() {
		key, _, _ := strings.Cut(item, "=")
		if strings.HasPrefix(key, "TS_") {
			os.Unsetenv(key)
		}
	}
	log.SetOutput(io.Discard)
	envknob.SetNoLogsNoSupport()
	syscall.Umask(0077)
	out, err := os.Stdout.Stat()
	if err != nil || out.Mode()&os.ModeNamedPipe == 0 {
		os.Exit(2)
	}
	ctx, cancel := signal.NotifyContext(context.Background(), syscall.SIGTERM, os.Interrupt)
	defer cancel()
	refresh := make(chan struct{}, 1)
	var request atomic.Uint32
	go func() {
		defer cancel()
		input := bufio.NewScanner(os.Stdin)
		for input.Scan() {
			version, update := strings.CutPrefix(input.Text(), "install-watch ")
			if update {
				request.Store(number(version))
			}
			if update || input.Text() == "refresh" {
				select {
				case refresh <- struct{}{}:
				default:
				}
			}
		}
	}()
	enc := json.NewEncoder(os.Stdout)
	if err := run(ctx, refresh, enc, &request); err != nil && ctx.Err() == nil {
		_ = enc.Encode(event{State: "unavailable"})
		os.Exit(1)
	}
}

func run(ctx context.Context, refresh <-chan struct{}, enc *json.Encoder, request *atomic.Uint32) error {
	paths, err := hostpaths.Current()
	if err != nil {
		return err
	}
	dir := paths.Network
	if err = os.MkdirAll(dir, 0700); err != nil {
		return err
	}
	info, err := os.Lstat(dir)
	if err != nil || !info.IsDir() || info.Mode().Perm()&0077 != 0 {
		return errors.New("insecure state directory")
	}
	lock, err := os.OpenFile(filepath.Join(dir, "instance.lock"), os.O_CREATE|os.O_RDWR, 0600)
	if err != nil {
		return err
	}
	defer lock.Close()
	if err = syscall.Flock(int(lock.Fd()), syscall.LOCK_EX|syscall.LOCK_NB); err != nil {
		return err
	}
	node := &tsnet.Server{Dir: dir, Hostname: "dot-charm", UserLogf: func(string, ...any) {}}
	client, err := node.LocalClient()
	if err != nil {
		return err
	}
	defer node.Close()
	pub := publication{dir: dir, node: node, source: images(filepath.Join(dir, "pet.sock"))}
	defer pub.close()
	home, err := os.UserHomeDir()
	if err != nil {
		return err
	}
	exe, err := os.Executable()
	if err != nil {
		return err
	}
	publish := func(e event) event {
		before := pub.service
		e = pub.update(e)
		version := request.Swap(0)
		if pub.service != nil && pub.service == before {
			return pub.service.updates.display(e, version, time.Now())
		}
		return e
	}
	return observe(ctx, client, refresh, enc, publish, func(progress func(int)) error {
		path, err := small.prepare(ctx, modelPaths(home), modelClient(), progress)
		if err != nil {
			return err
		}
		pub.worker = &speechWorker{binary: filepath.Join(filepath.Dir(exe), "charm-speech"), model: path, spec: small}
		return nil
	})
}
