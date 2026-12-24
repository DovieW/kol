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
	batch := `{"platform":"winnt","version":"4.2.20","events":[` + strings.Repeat(item+",", 19) + item + `]}`
	req := httptest.NewRequest("POST", "/v1/diagnostics", strings.NewReader(batch))
	req.Header.Set("Authorization", "Bearer fixture")
	w := httptest.NewRecorder()
	diagnosticsHandler(db, "fixture")(w, req)
	if w.Code != 204 {
		t.Fatal(w.Code)
	}
	var prior, current int
	if err := db.QueryRow("SELECT SUM(context=''), SUM(context=?) FROM errors", detail).Scan(&prior, &current); err != nil || prior != 1 || current != 20 {
		t.Fatalf("prior %d current %d err %v", prior, current, err)
	}
}
