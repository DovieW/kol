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

// Optional client-supplied support label, never an authenticated principal.
var reporterID = regexp.MustCompile(`^[A-Za-z0-9_.@+-]{1,128}$`)
var appVersion = regexp.MustCompile(`^[0-9]{1,4}\.[0-9]{1,4}\.[0-9]{1,4}$`)
var buildRevision = regexp.MustCompile(`^(local|unknown|[a-f0-9]{7,40})$`)
var pasteReasons = strings.Fields("Unknown NoFailure KolFocused AccessRevoked InvalidRequest DestinationChanged ClipboardBusy ClipboardProtected ClipboardUnsupported ClipboardTooLarge ClipboardRead ClipboardWrite ClipboardChanged ModifiersHeld InputBlocked EnterUnconfirmed ClipboardRestore ClipboardUnread")
var providerReasons = strings.Fields("None NoSpeech ConnectionFailed RateLimited AccessDenied Rejected Unavailable Unconfirmed Live Other PreflightFailed BridgeInterrupted ConnectionLost ServerError InvalidResponse BudgetExceeded BudgetIdentity MissingKey WalletError")

var deliveryContext = regexp.MustCompile(`^((Ctrl[+]|Alt[+]|Shift[+]|Meta[+]){0,4}(F[1-9]|F[12][0-9]|F3[0-5]|[A-Z0-9]|Right|Left|Up|Down|Space|Return|Enter|Tab|Insert|Delete|End|Home|Backspace)|custom|overlay|app)/(send|ruleStop|reverseRule|stop|hold|toggle|pasteLast|other)/(paste|send|ruleSend|copy)/(focusOn|focusOff)/(first|retry)/(prepare|clipboard|dispatch|enter|entered)/(none|window|noField|lookup|compare|field|passwordFlag|password|context)$`)

type diagnostic struct {
	Version   string `json:"version,omitempty"`
	Revision  string `json:"revision,omitempty"`
	Context   string `json:"context,omitempty"`
	Timestamp int64  `json:"timestamp"`
	Event     string `json:"event"`
	Reason    string `json:"reason"`
}

func (d diagnostic) valid() bool {
	if d.Timestamp < 1000000000000 || d.Timestamp > 9999999999999 {
		return false
	}
	if d.Context != "" && (len(d.Context) > 100 || !deliveryContext.MatchString(d.Context)) {
		return false
	}
	switch d.Event {
	case "InstallFailed", "UpdateFailed":
		return d.Context == "" && slices.Contains(strings.Fields("Setup Detect Manifest Download Checksum Shutdown Busy Install Configure Launch Conflict StartupTimeout WindowTimeout"), d.Reason)
	case "StartupFailed":
		return d.Context == "" && (d.Reason == "Library" || d.Reason == "Session" || d.Reason == "Interrupted")
	case "UnexpectedExit", "WindowCrashed":
		return d.Context == "" && d.Reason == "Unknown"
	case "PasteRefused", "PasteBlocked", "CopyFailed", "EnterUnconfirmed":
		return slices.Contains(pasteReasons, d.Reason)
	case "TranscriptionFailed", "CleanupFailed":
		return slices.Contains(providerReasons, d.Reason)
	case "ScreenshotFailed", "ShortcutFailed", "CaptureFailed", "ClipboardRestoreFailed", "WindowFailed", "Problem":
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
			Submission string       `json:"submission,omitempty"`
			Version    string       `json:"version"`
			Platform   string       `json:"platform"`
			Reporter   string       `json:"reporter,omitempty"`
			Events     []diagnostic `json:"events"`
		}
		dec := json.NewDecoder(http.MaxBytesReader(w, r.Body, 8192))
		dec.DisallowUnknownFields()
		if dec.Decode(&batch) != nil || dec.Decode(new(any)) != io.EOF || (batch.Submission == "" && !appVersion.MatchString(batch.Version)) ||
			(batch.Submission != "" && (!slices.Contains([]string{"automatic", "manual"}, batch.Submission) || batch.Version != "")) ||
			(batch.Reporter != "" && !reporterID.MatchString(batch.Reporter)) ||
			!slices.Contains([]string{"winnt", "linux", "darwin"}, batch.Platform) || len(batch.Events) < 1 || len(batch.Events) > 20 {
			w.WriteHeader(http.StatusBadRequest)
			return
		}
		for _, item := range batch.Events {
			if !item.valid() || (batch.Submission != "" && ((item.Version != "unknown" && !appVersion.MatchString(item.Version)) || !buildRevision.MatchString(item.Revision))) ||
				(batch.Submission == "" && (item.Version != "" || item.Revision != "")) {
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
			submission := batch.Submission
			if submission == "" {
				submission = "legacy"
				item.Version = batch.Version
			}
			if _, err = tx.ExecContext(ctx, "INSERT INTO errors(received,occurred,version,platform,event,reason,context,reporter,revision,submission) VALUES(?,?,?,?,?,?,?,?,?,?)", now.UnixMilli(), item.Timestamp, item.Version, batch.Platform, item.Event, item.Reason, item.Context, batch.Reporter, item.Revision, submission); err != nil {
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
