package main

import (
	"net/http/httptest"
	"path/filepath"
	"strings"
	"testing"
)

func TestDailyStats(t *testing.T) {
	path := filepath.Join(t.TempDir(), "stats.db")
	db, err := openStats(path)
	if err != nil {
		t.Fatal(err)
	}
	h := statsHandler(db, "test")
	for _, tc := range []struct {
		key, body string
		code      int
	}{
		{"bad", "{}", 403}, {"test", `{"words":3,"audioMs":400,"text":"no"}`, 400}, {"test", `{"words":-1,"audioMs":23}`, 400}, {"test", `{"words":1,"audioMs":23}{}`, 400}, {"test", `{"words":3,"audioMs":400}`, 204}, {"test", `{"words":2,"audioMs":200}`, 204}} {
		w := httptest.NewRecorder()
		r := httptest.NewRequest("POST", "/v1/stats", strings.NewReader(tc.body))
		r.Header.Set("Authorization", "Bearer "+tc.key)
		h(w, r)
		if w.Code != tc.code {
			t.Errorf("got %d want %d", w.Code, tc.code)
		}
	}
	db.Close()
	db, err = openStats(path)
	if err != nil {
		t.Fatal(err)
	}
	defer db.Close()
	var n, w, ms int
	if err = db.QueryRow("SELECT SUM(dictations),SUM(words),SUM(audio_ms) FROM daily_stats").Scan(&n, &w, &ms); err != nil || n != 2 || w != 5 || ms != 600 {
		t.Fatalf("totals %v %d %d %d", err, n, w, ms)
	}
}
