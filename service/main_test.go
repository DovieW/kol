package main

import (
	"encoding/json"
	"fmt"
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"
)

func example() map[string]string {
	return map[string]string{
		"KOL_ORG_NAME":      "Design",
		"KOL_GATEWAY_URL":   "https://ai.example.org/v1/",
		"KOL_SPEECH_MODEL":  "voice, voice-fast",
		"KOL_CLEANUP_MODEL": "team/text",
		"KOL_API_KEY":       "must-never-appear",
	}
}

func TestPublicContract(t *testing.T) {
	env := example()
	c, err := load(func(k string) string { return env[k] })
	if err != nil {
		t.Fatal(err)
	}
	h := handler(c)
	for _, tc := range []struct {
		method string
		path   string
		want   int
	}{
		{"GET", "/v1/config", 200}, {"HEAD", "/v1/config", 200},
		{"POST", "/v1/config", 405}, {"PUT", "/v1/config", 405},
		{"GET", "/.env", 404}, {"GET", "/healthz", 204},
	} {
		w := httptest.NewRecorder()
		h.ServeHTTP(w, httptest.NewRequest(tc.method, tc.path, nil))
		if w.Code != tc.want {
			t.Errorf("%s %s returned %d", tc.method, tc.path, w.Code)
		}
		if tc.method == http.MethodGet && tc.path == "/v1/config" {
			expected := `{"version":1,"name":"Design","gateway":"https://ai.example.org/v1","speech":["voice","voice-fast"],"cleanup":["team/text"]}`
			if w.Body.String() != expected || w.Header().Get("Content-Type") != "application/json" ||
				w.Header().Get("Cache-Control") != "no-store" {
				t.Errorf("unexpected configuration response %q", w.Body.String())
			}
		}
	}
	env["KOL_CLEANUP_MODEL"] = ""
	env["KOL_GATEWAY_URL"] = "http://127.0.0.1:9000/v1"
	c, err = load(func(k string) string { return env[k] })
	body, _ := json.Marshal(c)
	if err != nil || !strings.Contains(string(body), `"cleanup":[]`) {
		t.Fatal("speech-only configuration should be supported")
	}
}

func TestInvalidSettings(t *testing.T) {
	for key, values := range map[string][]string{
		"KOL_ORG_NAME":      {"", "A\nB", strings.Repeat("a", 101)},
		"KOL_GATEWAY_URL":   {"", "http://example.com", "https://user:secret@example.org", "https://a/?secret", "https://a/#", "https://a:0", "https://a:65536", "not a URL"},
		"KOL_SPEECH_MODEL":  {"", "x,x", "x, ,b", "a\nb", "unsafe?secret"},
		"KOL_CLEANUP_MODEL": {"model,", "a,a", strings.Repeat("x", 201)},
	} {
		for _, bad := range values {
			env := example()
			env[key] = bad
			_, err := load(func(k string) string { return env[k] })
			if err == nil || !strings.Contains(err.Error(), key) || strings.Contains(err.Error(), "secret") {
				t.Errorf("unexpected validation result for %s", key)
			}
		}
	}
}

func TestResponseLimit(t *testing.T) {
	var models []string
	for i := 0; i < 64; i++ {
		models = append(models, fmt.Sprintf("%02d%s", i, strings.Repeat("語", 198)))
	}
	env := example()
	env["KOL_CLEANUP_MODEL"] = strings.Join(models, ",")
	env["KOL_SPEECH_MODEL"] = env["KOL_CLEANUP_MODEL"]
	if _, err := load(func(k string) string { return env[k] }); err == nil {
		t.Fatal("a client cannot accept a response above 64 KiB")
	}
}

func TestProvision(t *testing.T) {
	env := example()
	get := func(k string) string { return env[k] }
	env["KOL_GATEWAY_KEY"] = "example-virtual-key"
	for _, token := range []string{"", "short", strings.Repeat(" ", 32)} {
		env["KOL_CONFIG_TOKEN"] = token
		if _, err := load(get); err == nil {
			t.Fatal("accepted invalid token")
		}
	}
	token := strings.Repeat("t", 40)
	env["KOL_CONFIG_TOKEN"] = token
	for _, key := range []string{"", "bad\nkey", token, strings.Repeat("x", 2049)} {
		env["KOL_GATEWAY_KEY"] = key
		if _, err := load(get); err == nil {
			t.Fatal("accepted invalid key")
		}
	}
	for _, key := range []string{"virtual-1", "virtual-2"} {
		env["KOL_GATEWAY_KEY"] = key
		c, err := load(get)
		if err != nil {
			t.Fatal(err)
		}
		h := handler(c)
		for _, tc := range []struct {
			wantKey bool
			auth    string
			status  int
			want    string
		}{
			{false, "", 200, ""}, {false, token, 200, ""}, {true, "", 403, ""}, {true, "wrong", 403, ""}, {true, token, 200, key},
		} {
			r := httptest.NewRequest("GET", "/v1/config", nil)
			if tc.wantKey {
				r.Header.Set("X-Kol-Managed-Key", "1")
			}
			if tc.auth != "" {
				r.Header.Set("Authorization", "Bearer "+tc.auth)
			}
			w := httptest.NewRecorder()
			h.ServeHTTP(w, r)
			if w.Code != tc.status || strings.Contains(w.Body.String(), token) || w.Header().Get("Cache-Control") != "no-store" {
				t.Fatal("invalid provisioning response")
			}
			if w.Code == 200 {
				var doc map[string]any
				if json.Unmarshal(w.Body.Bytes(), &doc) != nil || doc["name"] != "Design" {
					t.Fatal("missing settings")
				}
				got, _ := doc["gatewayKey"].(string)
				if got != tc.want {
					t.Fatal("wrong credential visibility")
				}
			} else if w.Body.Len() != 0 {
				t.Fatal("unexpected error body")
			}
		}
	}
}
