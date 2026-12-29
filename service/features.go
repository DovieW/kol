package main

import (
	"encoding/json"
	"errors"
	"io"
	"maps"
	"regexp"
	"strings"
)

// Names match the desktop settings schema. A missing entry is locally
// configurable. False hides the feature and blocks its entry points.
type featureMap map[string]bool
type featurePolicy struct {
	Defaults featureMap            `json:"defaults"`
	Users    map[string]featureMap `json:"users"`
}

var accountName = regexp.MustCompile(`^[a-z0-9][a-z0-9._@+-]{0,127}$`)
var invalidPolicy = errors.New("invalid KOL_FEATURE_POLICY: supply known boolean defaults and lowercase user overrides behind an authenticated config proxy")

func (m *featureMap) UnmarshalJSON(data []byte) error {
	var values map[string]*bool
	if err := json.Unmarshal(data, &values); err != nil || values == nil {
		return invalidPolicy
	}
	result := featureMap{}
	for key, value := range values {
		switch key {
		case "featureFiles", "featureYouTube", "featureMeetings", "featureShared",
			"featureCleanup", "featureRules", "featureCli", "featureMods",
			"featureScreenshots", "featureBrowser":
		default:
			return invalidPolicy
		}
		if value == nil {
			return invalidPolicy
		}
		result[key] = *value
	}
	*m = result
	return nil
}

func loadFeatures(raw string, authenticated bool) (featurePolicy, error) {
	var p featurePolicy
	raw = strings.TrimSpace(raw)
	if raw != "" {
		dec := json.NewDecoder(strings.NewReader(raw))
		dec.DisallowUnknownFields()
		if !strings.HasPrefix(raw, "{") || dec.Decode(&p) != nil || dec.Decode(new(any)) != io.EOF {
			return featurePolicy{}, invalidPolicy
		}
	}
	for user := range p.Users {
		if !authenticated || !accountName.MatchString(user) {
			return featurePolicy{}, invalidPolicy
		}
	}
	defaults := featureMap{"featureMeetings": false, "featureYouTube": false,
		"featureFiles": false, "featureCli": false, "featureMods": false}
	maps.Copy(defaults, p.Defaults)
	p.Defaults = defaults
	return p, nil
}

func (p featurePolicy) forUser(user string) featureMap {
	result := maps.Clone(p.Defaults)
	if accountName.MatchString(user) {
		maps.Copy(result, p.Users[user])
	}
	return result
}
