package main

import (
	"bytes"
	"encoding/json"
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"
	"time"
)

func sampleHealth() health {
	return health{Schema: 1, Installation: strings.Repeat("1", 32), Account: "alice", Version: "4.3.0", Revision: "abcdef123456", Platform: "winnt", Channel: "stable", Cohort: 33,
		Enrollment: "connected", Microphone: "ready", Shortcuts: "missing", Credential: "ready", Update: "current",
		Usage: []snapshot{{Day: time.Now().UTC().Format(time.DateOnly), Version: "4.3.0", Model: "work-voice", Sequence: 9, Totals: totals{"count": 20, "firstTry": 17, "completed": 19, "dispatched": 19, "words": 700, "audioMs": 120000}, Latency: []int64{0, 0, 0, 0, 0, 0, 17, 2, 0, 0, 0, 0, 0, 0, 0}}}}
}

func TestFleet(t *testing.T) {
	db, err := openStats(":memory:")
	if err != nil {
		t.Fatal(err)
	}
	defer db.Close()
	req := func(input any, auth string, want int) {
		body, _ := json.Marshal(input)
		r := httptest.NewRequest("POST", "/v1/health", bytes.NewReader(body))
		r.Header.Set("Authorization", "Bearer "+auth)
		w := httptest.NewRecorder()
		healthHandler(db, "fixture")(w, r)
		if w.Code != want {
			t.Fatalf("health got %d want %d", w.Code, want)
		}
	}
	h := sampleHealth()
	req(h, "invalid", 403)
	req(h, "fixture", 204)
	req(h, "fixture", 204)
	h.Usage[0].Sequence--
	h.Usage[0].Totals["words"] = 42
	req(h, "fixture", 204)
	h.Account = "other"
	req(h, "fixture", 409)
	h = sampleHealth()
	h.Installation = strings.Repeat("2", 32)
	h.Version = "4.2.9"
	h.Usage = nil
	req(h, "fixture", 204)
	h = sampleHealth()
	h.Usage[0].Latency[0] = 500
	req(h, "fixture", 400)
	h = sampleHealth()
	h.Usage[0].Totals["transcript"] = 1
	req(h, "fixture", 400)
	req(map[string]string{"host": "workstation"}, "fixture", 400)
	p := policy{Schema: 1, Minimum: "4.3.0", Recommended: "4.3.2", Rollout: 10}
	d := dashboard{Tab: "overview", Days: 7, Policy: p}
	if err = d.read(t.Context(), db, nil, time.Now().UTC()); err != nil {
		t.Fatal(err)
	}
	if d.Overview.Totals["words"] != 700 || d.Overview.P95() != "≤3 s" || d.Active != 1 || d.Below != 1 || d.NeedsHelp != 2 ||
		len(d.People) != 1 || len(d.Devices) != 2 || d.Overview.Saved() != "0h 12m" || d.Overview.First() != "85.0%" {
		t.Fatalf("unexpected totals: %+v", d)
	}
	for _, v := range d.Devices {
		if v.Below && v.Eligibility != "Next idle" || !v.Below && v.Eligibility != "Waiting for rollout" {
			t.Fatal(v)
		}
	}
	admin := adminHandler(db, "<unsafe>", p, nil)
	for _, s := range []string{"/", "/overview", "/errors", "/people", "/people?q=none", "/releases", "/api/people", "/api/errors"} {
		w := httptest.NewRecorder()
		admin(w, httptest.NewRequest("GET", "http://127.0.0.1:8788"+s, nil))
		if w.Code != 200 || strings.Contains(w.Body.String(), "<unsafe>") {
			t.Fatalf("%s failed %d %s", s, w.Code, w.Body.String())
		}
		w = httptest.NewRecorder()
		handler(config{}).ServeHTTP(w, httptest.NewRequest("GET", s, nil))
		if w.Code != 404 {
			t.Fatal("public admin route", s, w.Code)
		}
	}
	w := httptest.NewRecorder()
	admin(w, httptest.NewRequest("GET", "http://external.example/people", nil))
	if w.Code != 403 {
		t.Fatal("admin host restriction")
	}
	for _, header := range []string{"Forwarded", "X-Forwarded-For", "X-Forwarded-Host", "X-Forwarded-Proto", "X-Real-IP", "Sec-Fetch-Site"} {
		request := httptest.NewRequest("GET", "http://localhost:8788/api/people", nil)
		request.Header.Set(header, "cross-site")
		w := httptest.NewRecorder()
		admin(w, request)
		if w.Code != 403 {
			t.Fatal("admin accepted a forwarded request", header)
		}
	}
}
func TestPolicy(t *testing.T) {
	if !below("4.2.10", "4.3.0") || below("4.10.1", "4.9.0") || below("4.3.0", "4.3.0") {
		t.Fatal("numeric versions")
	}
	for _, tc := range []map[string]string{{"KOL_UPDATE_ROLLOUT": "101"}, {"KOL_UPDATE_MINIMUM": "latest"}, {"KOL_UPDATE_MINIMUM": "4.2.12", "KOL_UPDATE_RECOMMENDED": "4.2.2"}, {"KOL_UPDATE_CHANNEL": "user"}, {"KOL_UPDATE_PAUSED": "maybe"}} {
		if _, err := loadPolicy(func(k string) string { return tc[k] }); err == nil {
			t.Fatal(tc)
		}
	}
	p, err := loadPolicy(func(string) string { return "" })
	if err != nil || p.Rollout != 100 || p.Paused || p.Channel != "" {
		t.Fatal(p, err)
	}
}

func TestBudgets(t *testing.T) {
	var calls int
	s := httptest.NewTLSServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		calls++
		if r.Header.Get("Authorization") != "Bearer server-only" {
			t.Error("missing admin authentication")
		}
		switch r.URL.Path {
		case "/customer/info":
			if r.URL.Query().Get("end_user_id") != "alice+test" {
				t.Error("customer ID")
			}
			w.Write([]byte(`{"user_id":"alice+test","spend":0,"litellm_budget_table":{"max_budget":10}}`))
		case "/management/v1/customer_members/alice":
			w.Write([]byte(`{"customer_member_id":"alice","customer_org_alias":"team","spend":4.5,"effective_budget":{"max_budget":5},"budget_reset_at":"2027-01-01T00:00:00Z"}`))
		default:
			http.Redirect(w, r, "https://example.invalid", 302)
		}
	}))
	defer s.Close()
	reader, err := newBudgetReader(func(k string) string {
		if k == "KOL_LITELLM_ADMIN_URL" {
			return s.URL
		}
		return "server-only"
	}, config{}, "")
	if err != nil {
		t.Fatal(err)
	}
	reader.client.Transport = s.Client().Transport
	for range 2 {
		one := reader.read(t.Context(), "", "alice+test")
		two := reader.read(t.Context(), "team", "alice")
		if one.Spend == nil || *one.Spend != 0 || *one.Limit != 10 || *two.Spend != 4.5 || *two.Limit != 5 || two.Reset != "2027-01-01" {
			t.Fatal("customer or member budget")
		}
	}
	if calls != 2 {
		t.Fatal("cache", calls)
	}
	if reader.read(t.Context(), "team", "unknown").Spend != nil || reader.read(t.Context(), "different", "alice").Limit != nil {
		t.Fatal("mismatched or inaccessible lookup")
	}
}

func TestErrorVersions(t *testing.T) {
	db, err := openStats(":memory:")
	if err != nil {
		t.Fatal(err)
	}
	defer db.Close()
	for _, mode := range []string{"automatic", "manual", "manual"} {
		req := httptest.NewRequest("POST", "/v1/diagnostics", strings.NewReader(`{"submission":"`+mode+`","platform":"linux","events":[{"timestamp":1800000000000,"event":"Problem","reason":"Unknown","version":"4.3.0","revision":"abcdef123456"},{"timestamp":1800000000100,"event":"Problem","reason":"Unknown","version":"unknown","revision":"unknown"}]}`))
		req.Header.Set("Authorization", "Bearer fixture")
		w := httptest.NewRecorder()
		diagnosticsHandler(db, "fixture")(w, req)
		if w.Code != 204 {
			t.Fatal(w.Code)
		}
	}
	d := dashboard{Tab: "errors", Days: 7, Query: "manual"}
	if err = d.read(t.Context(), db, nil, time.Now().UTC()); err != nil || len(d.Errors) != 4 || d.Errors[0].Version != "unknown" || d.Errors[1].Version != "4.3.0" {
		t.Fatal(d.Errors, err)
	}
}
