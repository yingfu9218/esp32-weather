package main

import (
	"context"
	"flag"
	"log"
	"net/http"
	"os"
	"os/signal"
	"syscall"
	"time"

	"github.com/gin-gonic/gin"

	"hostmon/internal/collector"
	"hostmon/internal/httpapi"
)

func main() {
	defaultAddr := os.Getenv("HOSTMON_ADDR")
	if defaultAddr == "" {
		defaultAddr = "0.0.0.0:9105"
	}
	addr := flag.String("addr", defaultAddr, "listen address host:port (env HOSTMON_ADDR)")
	interval := flag.Duration("interval", time.Second, "sampling interval, e.g. 1s, 2s")
	netIface := flag.String("net-iface", os.Getenv("HOSTMON_NET_IFACE"), "network interface to monitor, empty means auto-select (env HOSTMON_NET_IFACE)")
	flag.Parse()

	gin.SetMode(gin.ReleaseMode)

	ctx, stop := signal.NotifyContext(context.Background(), syscall.SIGINT, syscall.SIGTERM)
	defer stop()

	sampler := collector.NewWithNetworkInterface(*interval, *netIface)
	go sampler.Run(ctx)

	srv := &http.Server{Addr: *addr, Handler: httpapi.NewRouter(sampler)}

	go func() {
		if *netIface == "" {
			log.Printf("hostmon listening on %s (interval %s, net auto-select)", *addr, *interval)
		} else {
			log.Printf("hostmon listening on %s (interval %s, net iface %s)", *addr, *interval, *netIface)
		}
		if err := srv.ListenAndServe(); err != nil && err != http.ErrServerClosed {
			log.Fatalf("server: %v", err)
		}
	}()

	<-ctx.Done()
	log.Println("hostmon shutting down")
	shutdownCtx, cancel := context.WithTimeout(context.Background(), 5*time.Second)
	defer cancel()
	_ = srv.Shutdown(shutdownCtx)
}
