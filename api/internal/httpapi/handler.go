package httpapi

import (
	"net/http"

	"github.com/gin-gonic/gin"

	"hostmon/internal/collector"
)

// Provider 提供最近一次指标快照，*collector.Sampler 满足该接口。
type Provider interface {
	Get() collector.Snapshot
}

// NewRouter 构建提供监控 API 的 Gin 引擎。接口不做鉴权。
func NewRouter(p Provider) *gin.Engine {
	r := gin.New()
	r.Use(gin.Recovery())

	r.GET("/api/metrics", func(c *gin.Context) {
		c.JSON(http.StatusOK, p.Get())
	})
	r.GET("/healthz", func(c *gin.Context) {
		c.JSON(http.StatusOK, gin.H{"status": "ok"})
	})
	return r
}
