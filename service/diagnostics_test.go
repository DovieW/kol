package main

import (
	"net/http/httptest"
	"strings"
	"testing"
)

func TestDiagnostics(t *testing.T) {
	db, err := openStats(":memory:")
	if err != nil {
		t.Fatal(err)
	}
	defer db.Close()
	handler := diagnosticsHandler(db, "fixture")
	event := `{"timestamp":1800000000000,"event":"PasteRefused","reason":"ClipboardUnsupported"}`
	for _, tc := range []struct {
		auth, events string
		status       int
	}{
		{"", event, 403}, {"Bearer fixture", event, 204}, {"Bearer fixture", "", 400},
		{"Bearer fixture", event + "," + strings.Replace(event, "ClipboardUnsupported", "sensitive text", 1), 400},
		{"Bearer fixture", strings.Replace(event, "{", `{"metric":3,`, 1), 400},
		{"Bearer fixture", strings.Repeat(event+",", 20) + event, 400},
	} {
		req := httptest.NewRequest("POST", "/v1/diagnostics", strings.NewReader(`{"platform":"winnt","version":"4.2.19","events":[`+tc.events+`]}`))
		req.Header.Set("Authorization", tc.auth)
		w := httptest.NewRecorder()
		handler(w, req)
		if w.Code != tc.status {
			t.Errorf("got %d want %d", w.Code, tc.status)
		}
	}
	var n int
	if err = db.QueryRow("SELECT COUNT(*) FROM errors").Scan(&n); err != nil || n != 1 {
		t.Fatalf("rows %d err %v", n, err)
	}
}
