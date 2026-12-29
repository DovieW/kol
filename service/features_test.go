package main

import (
	"encoding/json"
	"net/http/httptest"
	"strings"
	"testing"
)

func TestFeatureGrants(t *testing.T) {
	policy, err := loadFeatures(`{"defaults":{"featureShared":false},"users":{"editor":{"featureMeetings":true,"featureCli":true}}}`, true)
	if err != nil {
		t.Fatal(err)
	}
	c := config{Version: 1, policy: policy, token: strings.Repeat("a", 32), gatewayKey: "scoped-key"}
	h := handler(c)
	for _, tt := range []struct {
		client, auth, grant bool
		users               []string
	}{
		{false, true, false, []string{"editor"}},
		{true, false, false, []string{"editor"}},
		{true, true, true, []string{"Editor"}},
		{true, true, false, nil},
		{true, true, false, []string{"editor", "guest"}},
		{true, true, false, []string{"guest"}},
	} {
		r := httptest.NewRequest("GET", "/v1/config", nil)
		if tt.client {
			r.Header.Set("X-Kol-Features", "1")
		}
		if tt.auth {
			r.Header.Set("Authorization", "Bearer "+c.token)
			r.Header.Set("X-Kol-Managed-Key", "1")
		}
		for _, u := range tt.users {
			r.Header.Add("X-Kol-User", u)
		}
		w := httptest.NewRecorder()
		h.ServeHTTP(w, r)
		var response struct {
			Features   map[string]bool
			GatewayKey string
		}
		if w.Code != 200 || json.Unmarshal(w.Body.Bytes(), &response) != nil || w.Header().Get("Cache-Control") != "no-store" {
			t.Fatal("invalid response")
		}
		if (response.Features != nil) != tt.client || (response.GatewayKey != "") != tt.auth || strings.Contains(w.Body.String(), "editor") {
			t.Fatal("unexpected data")
		}
		if tt.client {
			if len(response.Features) != 6 || response.Features["featureMeetings"] != tt.grant || response.Features["featureCli"] != tt.grant || response.Features["featureShared"] || response.Features["featureYouTube"] {
				t.Fatal("unexpected grant")
			}
		}
	}
}

func TestAmbiguousAuthorization(t *testing.T) {
	c := config{Version: 1, token: strings.Repeat("a", 32), gatewayKey: "scoped-key"}
	h := handler(c)
	for _, protocol := range []string{"", "1"} {
		r := httptest.NewRequest("GET", "/v1/config", nil)
		r.Header.Set("X-Kol-Features", protocol)
		r.Header.Set("X-Kol-User", "editor")
		r.Header.Set("X-Kol-Managed-Key", "1")
		r.Header.Add("Authorization", "Bearer "+c.token)
		r.Header.Add("Authorization", "Bearer other")
		w := httptest.NewRecorder()
		h.ServeHTTP(w, r)
		if w.Code != 403 || w.Body.Len() != 0 {
			t.Fatal("accepted duplicate authorization headers")
		}
	}
}

func TestInvalidFeaturePolicy(t *testing.T) {
	for _, raw := range []string{`null`, `{"default":{}}`, `{}{}`, `{"defaults":{"unknown":true}}`, `{"defaults":{"featureCli":null}}`, `{"users":{"Alice":{}}}`, `{"users":{"user":{"featureMods":"false"}}}`} {
		if _, err := loadFeatures(raw, true); err == nil {
			t.Error("accepted invalid feature policy")
		}
	}
	if _, err := loadFeatures(`{"users":{"user":{"featureCli":true}}}`, false); err == nil {
		t.Fatal("user grant without trusted proxy")
	}
}
