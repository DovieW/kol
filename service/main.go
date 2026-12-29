// Kol distributes defaults and optionally provisions a work key behind an authenticated proxy.
package main

import (
	"crypto/subtle"
	"encoding/json"
	"errors"
	"log"
	"net/http"
	"net/url"
	"os"
	"regexp"
	"strconv"
	"strings"
	"time"
	"unicode"
	"unicode/utf16"
	"unicode/utf8"
)

type config struct {
	gatewayKey, token string
	policy            featurePolicy
	Features          featureMap `json:"features,omitempty"`
	Version           int        `json:"version"`
	Name              string     `json:"name"`
	Gateway           string     `json:"gateway"`
	Speech            []string   `json:"speech"`
	Cleanup           []string   `json:"cleanup"`
}

var alias = regexp.MustCompile(`^[\p{L}\p{N}_.+@:/ -]{1,200}$`)

func models(value string) ([]string, error) {
	out := []string{}
	if strings.TrimSpace(value) == "" {
		return out, nil
	}
	seen := make(map[string]bool)
	for _, name := range strings.Split(value, ",") {
		name = strings.TrimSpace(name)
		if !alias.MatchString(name) || seen[name] || len(out) >= 64 {
			return nil, errors.New("use a comma-separated list of up to 64 unique model IDs")
		}
		seen[name] = true
		out = append(out, name)
	}
	return out, nil
}

func load(getenv func(string) string) (config, error) {
	c := config{Version: 1}
	c.Name = strings.TrimSpace(getenv("KOL_ORG_NAME"))
	if c.Name == "" || !utf8.ValidString(c.Name) || len(utf16.Encode([]rune(c.Name))) > 100 ||
		strings.IndexFunc(c.Name, unicode.IsControl) >= 0 {
		return config{}, errors.New("KOL_ORG_NAME must be a single line of 1 to 100 characters")
	}
	c.Gateway = strings.TrimRight(strings.TrimSpace(getenv("KOL_GATEWAY_URL")), "/")
	u, err := url.Parse(c.Gateway)
	if err != nil || len(c.Gateway) > 2048 || u.Hostname() == "" || u.User != nil ||
		strings.ContainsAny(c.Gateway, "\\?# \t\r\n") || u.Port() == "0" ||
		(u.Scheme != "https" && !(u.Scheme == "http" &&
			(u.Hostname() == "localhost" || u.Hostname() == "127.0.0.1" || u.Hostname() == "::1"))) {
		return config{}, errors.New("KOL_GATEWAY_URL must be an HTTPS base URL without credentials, query or fragment")
	}
	if u.Port() != "" {
		port, err := strconv.ParseUint(u.Port(), 10, 16)
		if err != nil || port == 0 {
			return config{}, errors.New("KOL_GATEWAY_URL has an invalid port")
		}
	}
	c.Speech, err = models(getenv("KOL_SPEECH_MODEL"))
	if err != nil || len(c.Speech) == 0 {
		return config{}, errors.New("KOL_SPEECH_MODEL needs one default and up to 63 unique alternatives")
	}
	c.Cleanup, err = models(getenv("KOL_CLEANUP_MODEL"))
	if err != nil {
		return config{}, errors.New("KOL_CLEANUP_MODEL must be blank or list up to 64 unique model IDs")
	}
	c.gatewayKey, c.token = getenv("KOL_GATEWAY_KEY"), getenv("KOL_CONFIG_TOKEN")
	if c.gatewayKey != "" || c.token != "" {
		if !regexp.MustCompile(`^[!-~]+$`).MatchString(c.gatewayKey) || len(c.gatewayKey) > 2048 {
			return config{}, errors.New("set KOL_GATEWAY_KEY to a printable key of at most 2048 bytes")
		}
		if len(c.token) < 32 || len(c.token) > 256 || !regexp.MustCompile(`^[A-Za-z0-9_-]+$`).MatchString(c.token) || c.token == c.gatewayKey {
			return config{}, errors.New("set a separate KOL_CONFIG_TOKEN of 32–256 URL-safe characters")
		}
	}
	c.policy, err = loadFeatures(getenv("KOL_FEATURE_POLICY"), c.token != "")
	if err != nil {
		return config{}, err
	}
	// Leave headroom for all ten feature switches in a negotiated response.
	if body, err := json.Marshal(c.provision()); err != nil || len(body)+320 > 64*1024 {
		return config{}, errors.New("shorten the model lists to keep the response within 64 KiB")
	}
	return c, nil
}

func (c config) provision() any {
	return struct {
		config
		Key string `json:"gatewayKey,omitempty"`
	}{c, c.gatewayKey}
}

func handler(c config) http.Handler {
	body, _ := json.Marshal(c)
	private, _ := json.Marshal(c.provision())
	mux := http.NewServeMux()
	mux.HandleFunc("GET /healthz", func(w http.ResponseWriter, _ *http.Request) {
		w.WriteHeader(http.StatusNoContent)
	})
	mux.HandleFunc("GET /v1/config", func(w http.ResponseWriter, r *http.Request) {
		w.Header().Set("Content-Type", "application/json")
		w.Header().Set("Cache-Control", "no-store")
		w.Header().Set("X-Content-Type-Options", "nosniff")
		w.Header().Set("Vary", "Authorization, X-Kol-Managed-Key, X-Kol-Features, X-Kol-User")
		// Never use the customer ID supplied to the AI gateway for grants.
		// The private proxy must strip any incoming identity and set exactly
		// one authenticated account, or omit it for the global defaults.
		authorized := c.token != "" && len(r.Header.Values("Authorization")) == 1 &&
			subtle.ConstantTimeCompare([]byte(r.Header.Get("Authorization")), []byte("Bearer "+c.token)) == 1
		if r.Header.Get("X-Kol-Features") == "1" {
			var user string
			if authorized && len(r.Header.Values("X-Kol-User")) == 1 {
				user = strings.ToLower(r.Header.Get("X-Kol-User"))
			}
			view := c
			view.Features = c.policy.forUser(user)
			var response any = view
			if c.gatewayKey != "" && r.Header.Get("X-Kol-Managed-Key") == "1" {
				if !authorized {
					w.WriteHeader(http.StatusForbidden)
					return
				}
				response = view.provision()
			}
			_ = json.NewEncoder(w).Encode(response)
			return
		}
		if c.gatewayKey != "" && r.Header.Get("X-Kol-Managed-Key") == "1" {
			if !authorized {
				w.WriteHeader(http.StatusForbidden)
				return
			}
			w.Write(private)
			return
		}
		w.Write(body)
	})
	return mux
}

func main() {
	if len(os.Args) == 2 && os.Args[1] == "-healthcheck" {
		client := http.Client{Timeout: 2 * time.Second}
		resp, err := client.Get("http://127.0.0.1:8080/healthz")
		if err != nil || resp.StatusCode != http.StatusNoContent {
			os.Exit(1)
		}
		resp.Body.Close()
		return
	}
	c, err := load(os.Getenv)
	if err != nil {
		log.Fatal(err)
	}
	routes := http.NewServeMux()
	routes.Handle("/", handler(c))
	p, err := loadPolicy(os.Getenv)
	if err != nil {
		log.Fatal(err)
	}
	routes.HandleFunc("GET /v1/updates", p.serve)
	if path := os.Getenv("KOL_STATS_DB"); path != "" {
		token := os.Getenv("KOL_STATS_TOKEN")
		if !regexp.MustCompile(`^[A-Za-z0-9_-]{32,256}$`).MatchString(token) || token == c.token || token == c.gatewayKey {
			log.Fatal("set a separate KOL_STATS_TOKEN of 32–256 URL-safe characters")
		}
		db, err := openStats(path)
		if err != nil {
			log.Fatal("cannot open stats database")
		}
		defer db.Close()
		reader, err := newBudgetReader(os.Getenv, c, token)
		if err != nil {
			log.Fatal(err)
		}
		adminAddr := "127.0.0.1:8081"
		if os.Getenv("KOL_ADMIN_CONTAINER") == "1" {
			adminAddr = ":8081"
		}
		admin := &http.Server{Addr: adminAddr, Handler: adminHandler(db, c.Name, p, reader), ReadHeaderTimeout: 5 * time.Second, ReadTimeout: 8 * time.Second, WriteTimeout: 12 * time.Second, IdleTimeout: 30 * time.Second, MaxHeaderBytes: 8192}
		go func() { log.Fatal(admin.ListenAndServe()) }()
		routes.HandleFunc("POST /v1/health", healthHandler(db, token))
		routes.HandleFunc("POST /v1/stats", statsHandler(db, token))
		routes.HandleFunc("POST /v1/diagnostics", diagnosticsHandler(db, token))
	}
	s := &http.Server{
		Addr:              ":8080",
		Handler:           routes,
		ReadTimeout:       8 * time.Second,
		ReadHeaderTimeout: 5 * time.Second,
		WriteTimeout:      5 * time.Second,
		IdleTimeout:       30 * time.Second,
		MaxHeaderBytes:    8192,
	}
	log.Print("Kol configuration service listening on port 8080")
	log.Fatal(s.ListenAndServe())
}
