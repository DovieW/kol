package main

import (
	"context"
	"database/sql"
	_ "embed"
	"encoding/json"
	"fmt"
	"html/template"
	"math"
	"net"
	"net/http"
	"slices"
	"sort"
	"strconv"
	"strings"
	"sync"
	"time"
)

//go:embed dashboard.html
var dashboardHTML string

type metrics struct {
	Totals  totals
	Latency []int64
}

func (m *metrics) merge(t totals, h []int64) {
	if m.Totals == nil {
		m.Totals = totals{}
		m.Latency = make([]int64, len(bounds))
	}
	for k, v := range t {
		m.Totals[k] += v
	}
	for i, v := range h {
		if i < len(m.Latency) {
			m.Latency[i] += v
		}
	}
}
func (m metrics) P95() string {
	var n int64
	for _, v := range m.Latency {
		n += v
	}
	if n == 0 {
		return "—"
	}
	target := (n*95 + 99) / 100
	for i, v := range m.Latency {
		target -= v
		if target <= 0 {
			if bounds[i] == 0 {
				return ">60 s"
			}
			if bounds[i] < 1000 {
				return fmt.Sprintf("≤%d ms", bounds[i])
			}
			return fmt.Sprintf("≤%g s", float64(bounds[i])/1000)
		}
	}
	return "—"
}
func (m metrics) First() string   { return percent(m.Totals["firstTry"], m.Totals["count"]) }
func (m metrics) Failures() int64 { return m.Totals["count"] - m.Totals["completed"] }
func (m metrics) Failed() string  { return percent(m.Failures(), m.Totals["count"]) }
func (m metrics) Help() string    { return percent(m.Totals["manual"], m.Totals["count"]) }
func (m metrics) Saved() string {
	if m.Totals["count"] == 0 {
		return "—"
	}
	minutes := int64(math.Round(float64(m.Totals["words"])/50 - float64(m.Totals["audioMs"])/60000))
	sign := ""
	if minutes < 0 {
		sign = "−"
		minutes = -minutes
	}
	return fmt.Sprintf("%s%dh %02dm", sign, minutes/60, minutes%60)
}
func percent(a, b int64) string {
	if b < 1 {
		return "—"
	}
	return fmt.Sprintf("%.1f%%", float64(a)*100/float64(b))
}

type group struct {
	Label string
	metrics
}
type installation struct {
	ID, Account, Organization, Platform, Version, Revision, Channel, Enrollment, Microphone, Shortcuts, Credential, Update, Eligibility string
	Cohort                                                                                                                              int
	First, Last                                                                                                                         int64
	Below, Behind                                                                                                                       bool
	metrics
}

func (p policy) apply(i *installation) {
	i.Below = below(i.Version, p.Minimum)
	i.Behind = below(i.Version, p.Recommended)
	switch {
	case i.Platform == "linux":
		i.Eligibility = "Manual"
	case p.Paused:
		i.Eligibility = "Paused"
	case i.Update == "pinned":
		i.Eligibility = "Rollback held"
	case i.Below:
		i.Eligibility = "Next idle"
	case i.Cohort >= p.Rollout:
		i.Eligibility = "Waiting for rollout"
	case i.Behind:
		i.Eligibility = "Recommended"
	default:
		i.Eligibility = "Eligible"
	}
}

type person struct {
	Account, Organization string
	Devices               []*installation
	Last                  int64
	Budget                budget
	metrics
}
type failure struct {
	Received, Occurred                                                        int64
	Version, Revision, Platform, Event, Reason, Context, Reporter, Submission string
}
type dashboard struct {
	Name, Tab, Query, Today, Since         string
	Days, Active, Below, Behind, NeedsHelp int
	Policy                                 policy
	Devices                                []*installation
	People                                 []*person
	Errors                                 []failure
	Models, Versions, Series               []group
	Peak                                   int64
	Overview                               metrics
	Legacy                                 totals
}

func matches(s string, fields ...string) bool {
	return s == "" || strings.Contains(strings.ToLower(strings.Join(fields, " ")), strings.ToLower(s))
}
func (d *dashboard) readErrors(ctx context.Context, db *sql.DB, start time.Time) error {
	rows, err := db.QueryContext(ctx, `SELECT received,occurred,version,revision,platform,event,reason,context,reporter,submission
 FROM errors WHERE received>=? ORDER BY received DESC,rowid DESC`, start.UnixMilli())
	if err != nil {
		return err
	}
	defer rows.Close()
	for rows.Next() {
		var e failure
		if err = rows.Scan(&e.Received, &e.Occurred, &e.Version, &e.Revision, &e.Platform, &e.Event, &e.Reason, &e.Context, &e.Reporter, &e.Submission); err != nil {
			return err
		}
		if e.Submission == "" {
			e.Submission = "legacy"
		}
		if !matches(d.Query, e.Event, e.Reason, e.Version, e.Revision, e.Reporter, e.Platform, e.Submission, e.Context) {
			continue
		}
		d.Errors = append(d.Errors, e)
		if len(d.Errors) == 250 {
			break
		}
	}
	return rows.Err()
}
func (d *dashboard) read(ctx context.Context, db *sql.DB, reader *budgetReader, now time.Time) error {
	start := now.Truncate(24*time.Hour).AddDate(0, 0, 1-d.Days)
	d.Since = start.Format(time.DateOnly)
	d.Today = now.Format(time.DateOnly)
	if d.Tab == "errors" {
		return d.readErrors(ctx, db, start)
	}
	devices := map[string]*installation{}
	accounts := map[string]*person{}
	byDevice := map[string]*person{}
	rows, err := db.QueryContext(ctx, `SELECT id,account,organization,platform,version,revision,channel,cohort,enrollment,microphone,shortcuts,credential,last_update,first_seen,last_seen FROM installations ORDER BY last_seen DESC,id`)
	if err != nil {
		return err
	}
	defer rows.Close()
	for rows.Next() {
		i := new(installation)
		if err = rows.Scan(&i.ID, &i.Account, &i.Organization, &i.Platform, &i.Version, &i.Revision, &i.Channel, &i.Cohort, &i.Enrollment, &i.Microphone, &i.Shortcuts, &i.Credential, &i.Update, &i.First, &i.Last); err != nil {
			return err
		}
		d.Policy.apply(i)
		if !matches(d.Query, i.ID, i.Account, i.Organization, i.Platform, i.Version, i.Revision, i.Channel, i.Enrollment, i.Update, i.Eligibility) {
			continue
		}
		if i.Below {
			d.Below++
		}
		if i.Behind {
			d.Behind++
		}
		if i.Microphone == "missing" || i.Credential == "missing" || i.Shortcuts == "missing" || i.Enrollment != "connected" || i.Update == "failed" {
			d.NeedsHelp++
		}
		devices[i.ID] = i
		d.Devices = append(d.Devices, i)
		key := i.Organization + "/" + i.Account
		if i.Account == "" {
			key = "anonymous:" + i.ID
		}
		p := accounts[key]
		if p == nil {
			p = &person{Account: i.Account, Organization: i.Organization, Last: i.Last}
			accounts[key] = p
			d.People = append(d.People, p)
		}
		byDevice[i.ID] = p
		p.Devices = append(p.Devices, i)
	}
	if err = rows.Err(); err != nil {
		return err
	}
	rows.Close()
	models, versions, days := map[string]*metrics{}, map[string]*metrics{}, map[string]*metrics{}
	rows, err = db.QueryContext(ctx, "SELECT installation,day_utc,version,model,totals,latency FROM usage WHERE day_utc BETWEEN ? AND ?", d.Since, d.Today)
	if err != nil {
		return err
	}
	defer rows.Close()
	for rows.Next() {
		var id, day, version, model string
		var data, hist []byte
		if err = rows.Scan(&id, &day, &version, &model, &data, &hist); err != nil {
			return err
		}
		if devices[id] == nil {
			continue
		}
		var t totals
		var h []int64
		if err = json.Unmarshal(data, &t); err != nil {
			return err
		}
		if err = json.Unmarshal(hist, &h); err != nil {
			return err
		}
		d.Overview.merge(t, h)
		devices[id].merge(t, h)
		byDevice[id].merge(t, h)
		add := func(a map[string]*metrics, k string) {
			if a[k] == nil {
				a[k] = &metrics{}
			}
			a[k].merge(t, h)
		}
		add(models, model)
		add(versions, version)
		add(days, day)
	}
	if err = rows.Err(); err != nil {
		return err
	}
	rows.Close()
	for _, p := range d.People {
		if p.Totals["count"] > 0 {
			d.Active++
		}
	}
	ranked := func(source map[string]*metrics) []group {
		var g []group
		for name, v := range source {
			g = append(g, group{name, *v})
		}
		sort.Slice(g, func(a, b int) bool {
			if g[a].Totals["count"] == g[b].Totals["count"] {
				return g[a].Label < g[b].Label
			}
			return g[a].Totals["count"] > g[b].Totals["count"]
		})
		return g
	}
	d.Models = ranked(models)
	d.Versions = ranked(versions)
	for t := start; !t.After(now); t = t.AddDate(0, 0, 1) {
		k := t.Format(time.DateOnly)
		m := days[k]
		if m == nil {
			m = &metrics{Totals: totals{}}
		}
		d.Peak = max(d.Peak, m.Totals["count"])
		d.Series = append(d.Series, group{k, *m})
	}
	if d.Tab == "overview" && d.Query == "" {
		var count, words, audio int64
		if err = db.QueryRowContext(ctx, "SELECT coalesce(sum(dictations),0),coalesce(sum(words),0),coalesce(sum(audio_ms),0) FROM daily_stats WHERE day_utc BETWEEN ? AND ?", d.Since, d.Today).Scan(&count, &words, &audio); err != nil {
			return err
		}
		d.Legacy = totals{"count": count, "words": words, "audioMs": audio}
	}
	if d.Tab == "people" && reader != nil {
		ctx, cancel := context.WithTimeout(ctx, 3*time.Second)
		defer cancel()
		var wg sync.WaitGroup
		jobs := make(chan *person)
		for range 6 {
			wg.Go(func() {
				for p := range jobs {
					p.Budget = reader.read(ctx, p.Organization, p.Account)
				}
			})
		}
		for _, p := range d.People {
			jobs <- p
		}
		close(jobs)
		wg.Wait()
	}
	return nil
}

var dashboardTemplate = template.Must(template.New("dashboard").Funcs(template.FuncMap{
	"sub": func(a, b int64) int64 { return a - b },
	"number": func(n int64) string {
		v := strconv.FormatInt(n, 10)
		for i := len(v) - 3; i > 0; i -= 3 {
			v = v[:i] + "," + v[i:]
		}
		return v
	},
	"height": func(n, peak int64) float64 {
		if peak == 0 || n == 0 {
			return 0
		}
		return max(1, float64(n)*100/float64(peak))
	},
	"utc":   func(n int64) string { return time.Unix(n, 0).UTC().Format("Jan 2, 15:04") },
	"stamp": func(n int64) string { return time.UnixMilli(n).UTC().Format("Jan 2, 15:04:05") },
	"money": func(n *float64) string {
		if n == nil {
			return "Unavailable"
		}
		return fmt.Sprintf("$%.2f", *n)
	},
	"near": func(b budget) bool { return b.Limit != nil && b.Spend != nil && *b.Spend >= .8**b.Limit },
	"short": func(s string) string {
		if len(s) > 8 {
			return s[:8]
		}
		return s
	},
	"periods": func() []int { return []int{7, 30, 90} },
	"tabs":    func() []string { return []string{"overview", "people", "errors", "releases"} },
	"title":   func(s string) string { return strings.ToUpper(s[:1]) + s[1:] },
}).Option("missingkey=zero").Parse(dashboardHTML))

// This handler is registered on the dedicated admin listener only. Keep
// Host local even when a browser visits via SSH port forwarding.
func adminHandler(db *sql.DB, name string, policy policy, reader *budgetReader) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		w.Header().Set("Cache-Control", "no-store")
		w.Header().Set("X-Content-Type-Options", "nosniff")
		w.Header().Set("Referrer-Policy", "no-referrer")
		w.Header().Set("Content-Security-Policy", "default-src 'none'; style-src 'unsafe-inline'; frame-ancestors 'none'; base-uri 'none'; form-action 'self'")
		host := r.Host
		if h, _, e := net.SplitHostPort(host); e == nil {
			host = h
		}
		// SSH forwards bytes unchanged. Reject requests relayed by an HTTP
		// proxy even if it rewrites the Host header to its loopback upstream.
		forwarded := false
		for _, field := range []string{"Forwarded", "X-Forwarded-For", "X-Forwarded-Host", "X-Forwarded-Proto", "X-Real-IP"} {
			forwarded = forwarded || r.Header.Get(field) != ""
		}
		localHost := host == "localhost" || host == "127.0.0.1" || host == "::1"
		if !localHost || forwarded || r.Header.Get("Sec-Fetch-Site") == "cross-site" {
			http.Error(w, "Use the local tunnel.", http.StatusForbidden)
			return
		}
		if r.Method != http.MethodGet {
			w.WriteHeader(http.StatusMethodNotAllowed)
			return
		}
		api := strings.HasPrefix(r.URL.Path, "/api/")
		tab := strings.TrimPrefix(strings.TrimPrefix(r.URL.Path, "/api"), "/")
		if tab == "" {
			tab = "overview"
		}
		if !slices.Contains([]string{"overview", "people", "errors", "releases"}, tab) {
			http.NotFound(w, r)
			return
		}
		days, _ := strconv.Atoi(r.URL.Query().Get("days"))
		if !slices.Contains([]int{7, 30, 90}, days) {
			days = 30
		}
		query := strings.TrimSpace(r.URL.Query().Get("q"))
		if len(query) > 128 {
			w.WriteHeader(http.StatusBadRequest)
			return
		}
		d := dashboard{Days: days, Tab: tab, Query: query, Name: name, Policy: policy}
		if err := d.read(r.Context(), db, reader, time.Now().UTC()); err != nil {
			http.Error(w, "The database is unavailable.", http.StatusServiceUnavailable)
			return
		}
		if api {
			w.Header().Set("Content-Type", "application/json")
			json.NewEncoder(w).Encode(d)
			return
		}
		var page strings.Builder
		if err := dashboardTemplate.Execute(&page, d); err != nil {
			http.Error(w, "Could not display this view.", 500)
			return
		}
		w.Header().Set("Content-Type", "text/html; charset=utf-8")
		w.Write([]byte(page.String()))
	}
}
