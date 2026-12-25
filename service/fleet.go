package main

import (
	"crypto/subtle"
	"database/sql"
	"encoding/json"
	"errors"
	"io"
	"net/http"
	"regexp"
	"slices"
	"strconv"
	"strings"
	"time"
)

const fleetSchema = `
CREATE TABLE IF NOT EXISTS installations(
 id TEXT PRIMARY KEY, account TEXT NOT NULL, organization TEXT NOT NULL,
 platform TEXT NOT NULL, version TEXT NOT NULL, revision TEXT NOT NULL,
 channel TEXT NOT NULL, cohort INTEGER NOT NULL, enrollment TEXT NOT NULL,
 microphone TEXT NOT NULL, shortcuts TEXT NOT NULL, credential TEXT NOT NULL,
 last_update TEXT NOT NULL, first_seen INTEGER NOT NULL, last_seen INTEGER NOT NULL
);
CREATE TABLE IF NOT EXISTS usage(
 installation TEXT NOT NULL, day_utc TEXT NOT NULL, version TEXT NOT NULL, model TEXT NOT NULL,
 sequence INTEGER NOT NULL, totals TEXT NOT NULL, latency TEXT NOT NULL,
 PRIMARY KEY(installation,day_utc,version,model)
);
CREATE INDEX IF NOT EXISTS usage_dates ON usage(day_utc);
`

type policy struct {
	Schema      int    `json:"schema"`
	Minimum     string `json:"minimum"`
	Recommended string `json:"recommended"`
	Channel     string `json:"channel"`
	Paused      bool   `json:"paused"`
	Rollout     int    `json:"rollout"`
}

func below(version, target string) bool {
	if target == "" || !appVersion.MatchString(version) || !appVersion.MatchString(target) {
		return false
	}
	v, t := strings.Split(version, "."), strings.Split(target, ".")
	for i := range v {
		a, _ := strconv.Atoi(v[i])
		b, _ := strconv.Atoi(t[i])
		if a != b {
			return a < b
		}
	}
	return false
}

func loadPolicy(getenv func(string) string) (policy, error) {
	p := policy{Schema: 1, Minimum: getenv("KOL_UPDATE_MINIMUM"), Recommended: getenv("KOL_UPDATE_RECOMMENDED"), Channel: getenv("KOL_UPDATE_CHANNEL"), Rollout: 100}
	for _, v := range []string{p.Minimum, p.Recommended} {
		if v != "" && !appVersion.MatchString(v) {
			return policy{}, errors.New("KOL_UPDATE_MINIMUM and KOL_UPDATE_RECOMMENDED must be empty or numeric x.y.z versions")
		}
	}
	if below(p.Recommended, p.Minimum) {
		return policy{}, errors.New("KOL_UPDATE_RECOMMENDED must meet the minimum")
	}
	if !slices.Contains([]string{"", "stable", "preview"}, p.Channel) {
		return policy{}, errors.New("KOL_UPDATE_CHANNEL must be blank, stable or preview")
	}
	if s := getenv("KOL_UPDATE_ROLLOUT"); s != "" {
		n, e := strconv.Atoi(s)
		if e != nil || n < 0 || n > 100 {
			return policy{}, errors.New("KOL_UPDATE_ROLLOUT must be a percentage from 0 to 100")
		}
		p.Rollout = n
	}
	if s := getenv("KOL_UPDATE_PAUSED"); s != "" {
		paused, e := strconv.ParseBool(s)
		if e != nil {
			return policy{}, errors.New("KOL_UPDATE_PAUSED must be true or false")
		}
		p.Paused = paused
	}
	return p, nil
}

func (p policy) serve(w http.ResponseWriter, _ *http.Request) {
	w.Header().Set("Content-Type", "application/json")
	w.Header().Set("Cache-Control", "no-store")
	json.NewEncoder(w).Encode(p)
}

var installID = regexp.MustCompile(`^[0-9a-f]{32}$`)
var counters = strings.Fields("count words audioMs completed firstTry autoRetry autoRecovered manual manualRecovered historyRecovered microphoneFailed speechFailed cleanupFailed pasteFailed copyFailed screenshotFailed enterFailed transcribed dispatched verified copied blocked unconfirmed historyOnly interrupted")

// Each bin is an inclusive upper bound in milliseconds. The last is overflow.
var bounds = []int{100, 250, 500, 750, 1000, 1500, 2000, 3000, 5000, 7500, 10000, 15000, 30000, 60000, 0}

type totals map[string]int64
type snapshot struct {
	Day      string  `json:"day"`
	Version  string  `json:"version"`
	Model    string  `json:"model"`
	Sequence int64   `json:"sequence"`
	Totals   totals  `json:"totals"`
	Latency  []int64 `json:"latency"`
}
type health struct {
	Schema       int        `json:"schema"`
	Installation string     `json:"installation"`
	Account      string     `json:"account"`
	Organization string     `json:"organization"`
	Version      string     `json:"version"`
	Revision     string     `json:"revision"`
	Platform     string     `json:"platform"`
	Channel      string     `json:"channel"`
	Cohort       int        `json:"cohort"`
	Enrollment   string     `json:"enrollment"`
	Microphone   string     `json:"microphone"`
	Shortcuts    string     `json:"shortcuts"`
	Credential   string     `json:"credential"`
	Update       string     `json:"update"`
	Usage        []snapshot `json:"usage"`
}

func (s snapshot) valid(now time.Time) bool {
	d, err := time.Parse(time.DateOnly, s.Day)
	t := s.Totals
	if err != nil || d.After(now.AddDate(0, 0, 1)) || d.Before(now.AddDate(0, 0, -366)) ||
		!appVersion.MatchString(s.Version) || !alias.MatchString(s.Model) ||
		s.Sequence < 1 || s.Sequence > 1_000_000_000 || len(s.Latency) != len(bounds) || t["count"] < 1 || t["count"] > 100000 {
		return false
	}
	for k, v := range t {
		if !slices.Contains(counters, k) || v < 0 {
			return false
		}
		max := t["count"]
		if k == "words" {
			max *= 1_000_000
		}
		if k == "audioMs" {
			max *= 86_400_000
		}
		if v > max {
			return false
		}
	}
	var n int64
	for _, v := range s.Latency {
		if v < 0 || v > t["count"] {
			return false
		}
		n += v
	}
	return n <= t["dispatched"] && t["firstTry"] <= t["completed"] && t["autoRecovered"] <= t["autoRetry"] &&
		t["manualRecovered"] <= t["manual"] && t["historyRecovered"] <= t["completed"]
}
func (h health) valid(now time.Time) bool {
	if h.Schema != 1 || !installID.MatchString(h.Installation) || (h.Account != "" && !reporterID.MatchString(h.Account)) ||
		(h.Organization != "" && (h.Account == "" || !reporterID.MatchString(h.Organization))) ||
		!appVersion.MatchString(h.Version) || !buildRevision.MatchString(h.Revision) ||
		!slices.Contains([]string{"winnt", "linux", "darwin"}, h.Platform) ||
		!slices.Contains([]string{"stable", "preview"}, h.Channel) || h.Cohort < 0 || h.Cohort >= 100 ||
		!slices.Contains([]string{"pending", "connected", "error"}, h.Enrollment) ||
		!slices.Contains([]string{"unknown", "current", "available", "checking", "installing", "failed", "installed", "rollback", "paused", "manual", "deferred", "pinned"}, h.Update) ||
		len(h.Usage) > 8 {
		return false
	}
	for _, v := range []string{h.Microphone, h.Shortcuts, h.Credential} {
		if v != "ready" && v != "unknown" && v != "missing" {
			return false
		}
	}
	for _, s := range h.Usage {
		if !s.valid(now) {
			return false
		}
	}
	return true
}

// Like /v1/stats, the authenticating reverse proxy adds the ingestion token.
// Account names identify reports only. They never grant access.
func healthHandler(db *sql.DB, token string) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		w.Header().Set("Cache-Control", "no-store")
		if token == "" || subtle.ConstantTimeCompare([]byte(r.Header.Get("Authorization")), []byte("Bearer "+token)) != 1 {
			w.WriteHeader(http.StatusForbidden)
			return
		}
		now := time.Now().UTC()
		var h health
		dec := json.NewDecoder(http.MaxBytesReader(w, r.Body, 32768))
		dec.DisallowUnknownFields()
		if dec.Decode(&h) != nil || dec.Decode(new(any)) != io.EOF || !h.valid(now) {
			w.WriteHeader(http.StatusBadRequest)
			return
		}
		ctx := r.Context()
		tx, err := db.BeginTx(ctx, nil)
		if err != nil {
			w.WriteHeader(http.StatusServiceUnavailable)
			return
		}
		defer tx.Rollback()
		res, err := tx.ExecContext(ctx, `INSERT INTO installations VALUES (?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)
    ON CONFLICT(id) DO UPDATE SET version=excluded.version,revision=excluded.revision,
     channel=excluded.channel,cohort=excluded.cohort,enrollment=excluded.enrollment,
     microphone=excluded.microphone,shortcuts=excluded.shortcuts,credential=excluded.credential,
     last_update=excluded.last_update,last_seen=excluded.last_seen
    WHERE account=excluded.account AND organization=excluded.organization AND platform=excluded.platform`,
			h.Installation, h.Account, h.Organization, h.Platform, h.Version, h.Revision, h.Channel, h.Cohort, h.Enrollment, h.Microphone, h.Shortcuts, h.Credential, h.Update, now.Unix(), now.Unix())
		if err != nil {
			w.WriteHeader(http.StatusServiceUnavailable)
			return
		}
		if n, _ := res.RowsAffected(); n == 0 {
			w.WriteHeader(http.StatusConflict)
			return
		}
		for _, s := range h.Usage {
			t, _ := json.Marshal(s.Totals)
			hist, _ := json.Marshal(s.Latency)
			_, err = tx.ExecContext(ctx, `INSERT INTO usage VALUES (?,?,?,?,?,?,?)
    ON CONFLICT(installation,day_utc,version,model) DO UPDATE SET sequence=excluded.sequence,
     totals=excluded.totals,latency=excluded.latency WHERE sequence<excluded.sequence`,
				h.Installation, s.Day, s.Version, s.Model, s.Sequence, string(t), string(hist))
			if err != nil {
				w.WriteHeader(http.StatusServiceUnavailable)
				return
			}
		}
		if _, err = tx.ExecContext(ctx, "DELETE FROM usage WHERE day_utc<?", now.AddDate(0, 0, -366).Format(time.DateOnly)); err != nil || tx.Commit() != nil {
			w.WriteHeader(http.StatusServiceUnavailable)
			return
		}
		w.WriteHeader(http.StatusNoContent)
	}
}
