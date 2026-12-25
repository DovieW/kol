package main

import (
	"crypto/subtle"
	"database/sql"
	"encoding/json"
	"io"
	"net/http"
	"time"

	_ "modernc.org/sqlite"
)

func openStats(path string) (*sql.DB, error) {
	db, err := sql.Open("sqlite", path)
	if err != nil {
		return nil, err
	}
	db.SetMaxOpenConns(1)
	if _, err = db.Exec(`CREATE TABLE IF NOT EXISTS daily_stats (
 day_utc TEXT PRIMARY KEY, dictations INTEGER NOT NULL,
 words INTEGER NOT NULL, audio_ms INTEGER NOT NULL);
 CREATE TABLE IF NOT EXISTS errors (received INTEGER NOT NULL, occurred INTEGER NOT NULL,
 version TEXT NOT NULL, platform TEXT NOT NULL, event TEXT NOT NULL, reason TEXT NOT NULL)`); err != nil {
		db.Close()
		return nil, err
	}
	// Add columns independently so installations at either earlier schema can upgrade.
	for _, column := range []string{"context", "reporter", "revision", "submission"} {
		var count int
		err = db.QueryRow("SELECT COUNT(*) FROM pragma_table_info('errors') WHERE name=?", column).Scan(&count)
		if err == nil && count == 0 {
			_, err = db.Exec("ALTER TABLE errors ADD COLUMN " + column + " TEXT NOT NULL DEFAULT ''")
		}
		if err != nil {
			db.Close()
			return nil, err
		}
	}
	if _, err = db.Exec(fleetSchema); err != nil {
		db.Close()
		return nil, err
	}
	return db, nil
}

func statsHandler(db *sql.DB, token string) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		w.Header().Set("Cache-Control", "no-store")
		if token == "" || subtle.ConstantTimeCompare([]byte(r.Header.Get("Authorization")), []byte("Bearer "+token)) != 1 {
			w.WriteHeader(http.StatusForbidden)
			return
		}
		var entry struct {
			Words   *int64 `json:"words"`
			AudioMS int64  `json:"audioMs"`
		}
		d := json.NewDecoder(http.MaxBytesReader(w, r.Body, 256))
		d.DisallowUnknownFields()
		if d.Decode(&entry) != nil || d.Decode(new(any)) != io.EOF || entry.Words == nil || *entry.Words < 0 || *entry.Words > 1000000 || entry.AudioMS <= 0 || entry.AudioMS > 86400000 {
			w.WriteHeader(http.StatusBadRequest)
			return
		}
		_, err := db.ExecContext(r.Context(), `INSERT INTO daily_stats(day_utc,dictations,words,audio_ms) VALUES(?,1,?,?)
 ON CONFLICT(day_utc) DO UPDATE SET dictations=dictations+1,words=words+excluded.words,audio_ms=audio_ms+excluded.audio_ms`, time.Now().UTC().Format(time.DateOnly), *entry.Words, entry.AudioMS)
		if err != nil {
			w.WriteHeader(http.StatusServiceUnavailable)
			return
		}
		w.WriteHeader(http.StatusNoContent)
	}
}
