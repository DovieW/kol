package main

import (
	"crypto/subtle"
	"database/sql"
	"encoding/json"
	"io"
	"net/http"
	"regexp"
	"slices"
	"strings"
	"time"
)

var appVersion = regexp.MustCompile(`^[0-9]{1,4}\.[0-9]{1,4}\.[0-9]{1,4}$`)
var pasteReasons = strings.Fields("Unknown NoFailure KolFocused AccessRevoked InvalidRequest DestinationChanged ClipboardBusy ClipboardProtected ClipboardUnsupported ClipboardTooLarge ClipboardRead ClipboardWrite ClipboardChanged ModifiersHeld InputBlocked EnterUnconfirmed ClipboardRestore ClipboardUnread")
var providerReasons = strings.Fields("None NoSpeech ConnectionFailed RateLimited AccessDenied Rejected Unavailable Unconfirmed Live Other PreflightFailed BridgeInterrupted ConnectionLost ServerError InvalidResponse BudgetExceeded BudgetIdentity MissingKey WalletError")

type diagnostic struct {
	Timestamp int64  `json:"timestamp"`
	Event     string `json:"event"`
	Reason    string `json:"reason"`
}

func (d diagnostic) valid() bool {
	if d.Timestamp < 1000000000000 || d.Timestamp > 9999999999999 {
		return false
	}
	switch d.Event {
	case "PasteRefused", "PasteBlocked", "CopyFailed", "EnterUnconfirmed":
		return slices.Contains(pasteReasons, d.Reason)
	case "TranscriptionFailed":
		return slices.Contains(providerReasons, d.Reason)
	case "ClipboardRestoreFailed", "WindowFailed", "Problem":
		return d.Reason == "Unknown"
	}
	return false
}

func diagnosticsHandler(db *sql.DB, token string) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		w.Header().Set("Cache-Control", "no-store")
		if token == "" || subtle.ConstantTimeCompare([]byte(r.Header.Get("Authorization")), []byte("Bearer "+token)) != 1 {
			w.WriteHeader(http.StatusForbidden)
			return
		}
		var batch struct {
			Version  string       `json:"version"`
			Platform string       `json:"platform"`
			Events   []diagnostic `json:"events"`
		}
		dec := json.NewDecoder(http.MaxBytesReader(w, r.Body, 4096))
		dec.DisallowUnknownFields()
		if dec.Decode(&batch) != nil || dec.Decode(new(any)) != io.EOF || !appVersion.MatchString(batch.Version) ||
			!slices.Contains([]string{"winnt", "linux", "darwin"}, batch.Platform) || len(batch.Events) < 1 || len(batch.Events) > 20 {
			w.WriteHeader(http.StatusBadRequest)
			return
		}
		for _, item := range batch.Events {
			if !item.valid() {
				w.WriteHeader(http.StatusBadRequest)
				return
			}
		}
		ctx := r.Context()
		tx, err := db.BeginTx(ctx, nil)
		if err != nil {
			w.WriteHeader(http.StatusServiceUnavailable)
			return
		}
		defer tx.Rollback()
		now := time.Now().UTC()
		for _, item := range batch.Events {
			if _, err = tx.ExecContext(ctx, "INSERT INTO errors(received,occurred,version,platform,event,reason) VALUES(?,?,?,?,?,?)", now.UnixMilli(), item.Timestamp, batch.Version, batch.Platform, item.Event, item.Reason); err != nil {
				w.WriteHeader(http.StatusServiceUnavailable)
				return
			}
		}
		_, err = tx.ExecContext(ctx, "DELETE FROM errors WHERE received < ? OR rowid <= (SELECT rowid FROM errors ORDER BY rowid DESC LIMIT 1 OFFSET 10000)", now.AddDate(0, 0, -30).UnixMilli())
		if err != nil || tx.Commit() != nil {
			w.WriteHeader(http.StatusServiceUnavailable)
			return
		}
		w.WriteHeader(http.StatusNoContent)
	}
}
