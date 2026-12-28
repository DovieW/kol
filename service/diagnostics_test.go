package main

import (
	"database/sql"
	"net/http/httptest"
	"path/filepath"
	"strings"
	"testing"
	"time"
)

func TestContext(t *testing.T) {
	d := diagnostic{Timestamp: 1800000000000, Event: "PasteRefused", Reason: "DestinationChanged", Context: "F4/send/send/focusOff/first/clipboard/field"}
	if !d.valid() {
		t.Fatal("expected delivery context")
	}
	d.Context = "clipboard content"
	if d.valid() {
		t.Fatal("unexpected free text")
	}
}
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

func TestReporter(t *testing.T) {
	db, err := openStats(":memory:")
	if err != nil {
		t.Fatal(err)
	}
	defer db.Close()
	handler := diagnosticsHandler(db, "fixture")
	for _, tc := range []struct {
		value  string
		status int
	}{
		{"worker-1@example.test", 204}, {"unexpected text", 400}, {strings.Repeat("a", 129), 400},
	} {
		body := `{"platform":"winnt","version":"4.2.23","reporter":"` + tc.value + `","events":[{"timestamp":1800000000000,"event":"CaptureFailed","reason":"Unknown"}]}`
		req := httptest.NewRequest("POST", "/v1/diagnostics", strings.NewReader(body))
		req.Header.Set("Authorization", "Bearer fixture")
		w := httptest.NewRecorder()
		handler(w, req)
		if w.Code != tc.status {
			t.Errorf("got %d want %d", w.Code, tc.status)
		}
	}
	var count int
	var reporter string
	if err := db.QueryRow("SELECT count(*),max(reporter) FROM errors").Scan(&count, &reporter); err != nil || count != 1 || reporter != "worker-1@example.test" {
		t.Fatalf("rows %d reporter %q err %v", count, reporter, err)
	}
}

func TestDiagnosticsUpgrade(t *testing.T) {
	path := filepath.Join(t.TempDir(), "reports.db")
	old, err := sql.Open("sqlite", path)
	if err != nil {
		t.Fatal(err)
	}
	_, err = old.Exec(`CREATE TABLE errors(received INTEGER, occurred INTEGER, version TEXT, platform TEXT, event TEXT, reason TEXT);
	INSERT INTO errors VALUES(?,1800000000000,'4.2.19','winnt','PasteRefused','DestinationChanged')`, time.Now().UnixMilli())
	old.Close()
	if err != nil {
		t.Fatal(err)
	}
	db, err := openStats(path)
	if err != nil {
		t.Fatal(err)
	}
	defer db.Close()
	const detail = "Ctrl+Alt+Shift+Meta+Backspace/ruleStop/ruleSend/focusOff/retry/clipboard/passwordFlag"
	const item = `{"timestamp":1800000000123,"event":"EnterUnconfirmed","reason":"DestinationChanged","context":"` + detail + `"}`
	batch := `{"platform":"winnt","version":"4.2.20","reporter":"` + strings.Repeat("b", 128) + `","events":[` + strings.Repeat(item+",", 19) + item + `]}`
	req := httptest.NewRequest("POST", "/v1/diagnostics", strings.NewReader(batch))
	req.Header.Set("Authorization", "Bearer fixture")
	w := httptest.NewRecorder()
	diagnosticsHandler(db, "fixture")(w, req)
	if w.Code != 204 {
		t.Fatal(w.Code)
	}
	var prior, current int
	if err := db.QueryRow("SELECT SUM(context='' AND reporter=''), SUM(context=? AND length(reporter)=128) FROM errors", detail).Scan(&prior, &current); err != nil || prior != 1 || current != 20 {
		t.Fatalf("prior %d current %d err %v", prior, current, err)
	}
}

func TestLifecycleDiagnostics(t *testing.T) {
	for name, reason := range map[string]string{"InstallFailed": "Busy", "UpdateFailed": "Download", "StartupFailed": "Library", "WindowCrashed": "Unknown", "UnexpectedExit": "Unknown"} {
		d := diagnostic{Timestamp: 1800000000000, Event: name, Reason: reason}
		if !d.valid() {
			t.Fatal(name)
		}
		d.Reason = "sensitive text"
		if d.valid() {
			t.Fatal("accepted arbitrary message", name)
		}
	}
}
