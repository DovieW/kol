package main

import (
	"context"
	"encoding/json"
	"errors"
	"io"
	"net/http"
	"net/url"
	"strings"
	"sync"
	"time"
)

type budget struct {
	Spend, Limit *float64
	Reset        string
}
type cachedBudget struct {
	value budget
	until time.Time
}
type budgetReader struct {
	base, secret string
	client       *http.Client
	cache        map[string]cachedBudget
	mu           sync.Mutex
	slots        chan struct{}
}

func newBudgetReader(getenv func(string) string, c config, token string) (*budgetReader, error) {
	base, key := strings.TrimRight(getenv("KOL_LITELLM_ADMIN_URL"), "/"), getenv("KOL_LITELLM_ADMIN_KEY")
	if base == "" && key == "" {
		return nil, nil
	}
	u, err := url.Parse(base)
	if err != nil || u.Scheme != "https" || u.Hostname() == "" || u.User != nil || u.RawQuery != "" || u.Fragment != "" || key == "" ||
		strings.ContainsAny(key, "\r\n ") || key == c.gatewayKey || key == c.token || key == token {
		return nil, errors.New("set an HTTPS KOL_LITELLM_ADMIN_URL and separate KOL_LITELLM_ADMIN_KEY, or leave both empty")
	}
	return &budgetReader{base: base, secret: key, cache: make(map[string]cachedBudget), slots: make(chan struct{}, 6),
		client: &http.Client{Timeout: 2500 * time.Millisecond, CheckRedirect: func(*http.Request, []*http.Request) error { return http.ErrUseLastResponse }}}, nil
}

func (b *budgetReader) read(ctx context.Context, org, id string) budget {
	if b == nil || !reporterID.MatchString(id) || id == "." || id == ".." {
		return budget{}
	}
	k := org + "/" + id
	b.mu.Lock()
	prev := b.cache[k]
	b.mu.Unlock()
	if time.Now().Before(prev.until) {
		return prev.value
	}
	select {
	case b.slots <- struct{}{}:
		defer func() { <-b.slots }()
	case <-ctx.Done():
		return budget{}
	}
	result := b.fetch(ctx, org, id)
	if ctx.Err() == nil {
		b.mu.Lock()
		if len(b.cache) > 10000 {
			clear(b.cache)
		}
		b.cache[k] = cachedBudget{result, time.Now().Add(5 * time.Minute)}
		b.mu.Unlock()
	}
	return result
}

// Do not copy raw proxy metadata, provider errors, or credentials into HTML,
// the public configuration or the local database.
func (b *budgetReader) fetch(ctx context.Context, org, id string) budget {
	endpoint := "/customer/info?end_user_id=" + url.QueryEscape(id)
	if org != "" {
		endpoint = "/management/v1/customer_members/" + url.PathEscape(id)
	}
	req, err := http.NewRequestWithContext(ctx, http.MethodGet, b.base+endpoint, nil)
	if err != nil {
		return budget{}
	}
	req.Header.Set("Authorization", "Bearer "+b.secret)
	resp, err := b.client.Do(req)
	if err != nil {
		return budget{}
	}
	defer resp.Body.Close()
	if resp.StatusCode != http.StatusOK {
		return budget{}
	}
	type limit struct {
		Max *float64 `json:"max_budget"`
	}
	var result struct {
		Customer  string   `json:"user_id"`
		EndUser   string   `json:"end_user_id"`
		Member    string   `json:"customer_member_id"`
		Org       string   `json:"customer_org_alias"`
		Spend     *float64 `json:"spend"`
		Reset     string   `json:"budget_reset_at"`
		Max       *float64 `json:"max_budget"`
		Effective limit    `json:"effective_budget"`
		Budget    limit    `json:"litellm_budget_table"`
	}
	dec := json.NewDecoder(io.LimitReader(resp.Body, 128<<10))
	if dec.Decode(&result) != nil || dec.Decode(new(any)) != io.EOF || result.Spend == nil || *result.Spend < 0 {
		return budget{}
	}
	maxBudget := result.Max
	if org != "" {
		if result.Member != id || (result.Org != "" && result.Org != org) {
			return budget{}
		}
		maxBudget = result.Effective.Max
	} else {
		if result.Customer != id && result.EndUser != id {
			return budget{}
		}
		if maxBudget == nil {
			maxBudget = result.Budget.Max
		}
	}
	if maxBudget != nil && *maxBudget < 0 {
		maxBudget = nil
	}
	var reset string
	if t, e := time.Parse(time.RFC3339, result.Reset); e == nil {
		reset = t.UTC().Format(time.DateOnly)
	}
	return budget{result.Spend, maxBudget, reset}
}
