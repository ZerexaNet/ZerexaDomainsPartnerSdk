// Package partnersdk is the Go client for the Zerexa Domains partner API
// (/api/<partnerID>/*). It uses only the standard library.
//
// The inbound token can register, transfer and delete domains: keep it on
// your server.
package partnersdk

import (
	"bytes"
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"math"
	"net/http"
	"net/url"
	"regexp"
	"strconv"
	"strings"
	"time"
)

// Version is the SDK version.
const Version = "0.0.1"

// DefaultBaseURL is the production API address.
const DefaultBaseURL = "https://nic.fj.kg"

const (
	defaultTimeout    = 15 * time.Second
	defaultMaxRetries = 2
	maxRetryDelay     = 30 * time.Second
	maxResponseBytes  = 8 << 20
)

var (
	partnerIDPattern = regexp.MustCompile(`^[a-z0-9][a-z0-9-]{0,31}$`)
	emailPattern     = regexp.MustCompile(`^[^\s@]+@[^\s@]+\.[^\s@]+$`)
)

// ZerexaDNSNameservers returns the nameservers that host a domain on Zerexa DNS.
func ZerexaDNSNameservers() []string {
	return []string{"ns1.dns.zerexa.net", "ns2.dns.zerexa.net", "ns3.dns.zerexa.net", "ns4.dns.zerexa.net"}
}

// Options configures a Client.
type Options struct {
	// PartnerID is the partner ID set in Zerexa admin (the path segment in /api/<partnerID>/).
	PartnerID string
	// Token is the partner's inbound token. Keep it on your server.
	Token string
	// BaseURL defaults to DefaultBaseURL. It may carry a path prefix.
	BaseURL string
	// Timeout is per attempt. Zero means 15 seconds.
	Timeout time.Duration
	// MaxRetries is the retry limit. Zero means the default (2); a negative value disables retries.
	MaxRetries int
	// HTTPClient replaces the default client. The default client never follows redirects,
	// so the token is never sent to another host; keep that property in a custom client.
	HTTPClient *http.Client
	// UserAgent is appended to the SDK's own User-Agent.
	UserAgent string
}

// Client calls the partner API for one partner. It is safe for concurrent use.
type Client struct {
	partnerID  string
	baseURL    string
	token      string
	timeout    time.Duration
	maxRetries int
	httpClient *http.Client
	userAgent  string
	sleep      func(context.Context, time.Duration) error

	Domains     *DomainsService
	DNS         *DNSService
	HostedZones *HostedZonesService
}

// NewClient validates the options and returns a Client.
func NewClient(opts Options) (*Client, error) {
	if !partnerIDPattern.MatchString(opts.PartnerID) {
		return nil, invalid("PartnerID must be 1-32 lowercase letters, digits or hyphens, starting with a letter or digit")
	}
	token := strings.TrimSpace(opts.Token)
	if token == "" {
		return nil, invalid("Token is required")
	}
	base := opts.BaseURL
	if base == "" {
		base = DefaultBaseURL
	}
	parsed, err := url.Parse(base)
	if err != nil || (parsed.Scheme != "https" && parsed.Scheme != "http") || parsed.Host == "" {
		return nil, invalid("BaseURL must be an absolute https URL")
	}
	if opts.Timeout < 0 {
		return nil, invalid("Timeout must not be negative")
	}
	timeout := opts.Timeout
	if timeout == 0 {
		timeout = defaultTimeout
	}
	retries := opts.MaxRetries
	switch {
	case retries == 0:
		retries = defaultMaxRetries
	case retries < 0:
		retries = 0
	}
	httpClient := opts.HTTPClient
	if httpClient == nil {
		httpClient = &http.Client{CheckRedirect: func(*http.Request, []*http.Request) error {
			return http.ErrUseLastResponse
		}}
	}
	ua := "zerexa-partner-sdk-go/" + Version
	if opts.UserAgent != "" {
		ua += " " + opts.UserAgent
	}
	c := &Client{
		partnerID:  opts.PartnerID,
		baseURL:    strings.TrimRight(base, "/"),
		token:      token,
		timeout:    timeout,
		maxRetries: retries,
		httpClient: httpClient,
		userAgent:  ua,
		sleep:      sleepContext,
	}
	c.Domains = &DomainsService{c}
	c.DNS = &DNSService{c}
	c.HostedZones = &HostedZonesService{c}
	return c, nil
}

// String keeps the token out of fmt output, %+v included.
func (c *Client) String() string {
	return fmt.Sprintf("partnersdk.Client{PartnerID: %q, BaseURL: %q}", c.partnerID, c.baseURL)
}

// GoString keeps the token out of %#v output.
func (c *Client) GoString() string { return c.String() }

// PartnerID returns the partner ID the client was created with.
func (c *Client) PartnerID() string { return c.partnerID }

// Quota is the quota pre-check for an email and suffix. Partner registrations
// are unlimited except for banned accounts.
func (c *Client) Quota(ctx context.Context, email, domain string) (*QuotaResponse, error) {
	q, err := query("email", email, true, "domain", domain, false)
	if err != nil {
		return nil, err
	}
	var out QuotaResponse
	raw, err := c.do(ctx, http.MethodGet, "quota", q, nil, true, &out)
	out.Raw = raw
	return finish(&out, err)
}

// Request calls /api/<partnerID>/<path> for endpoints this SDK does not wrap yet.
// out, if not nil, receives the decoded JSON body; the raw body is returned too.
//
// Retries: busy responses (DOMAIN_BUSY / ACCOUNT_BUSY) after retryAfterSeconds;
// network errors, timeouts, 502/504 and an uncoded 503 only when idempotent is true.
func (c *Client) Request(ctx context.Context, method, path string, q url.Values, body any, idempotent bool, out any) (json.RawMessage, error) {
	return c.do(ctx, method, path, q, body, idempotent, out)
}

func finish[T any](v *T, err error) (*T, error) {
	if err != nil {
		return nil, err
	}
	return v, nil
}

func (c *Client) do(ctx context.Context, method, path string, q url.Values, body any, idempotent bool, out any) (json.RawMessage, error) {
	if ctx == nil {
		ctx = context.Background()
	}
	target := c.baseURL + "/api/" + c.partnerID + "/" + path
	if len(q) > 0 {
		target += "?" + q.Encode()
	}
	var payload []byte
	if body != nil {
		var err error
		if payload, err = json.Marshal(body); err != nil {
			return nil, invalid("body cannot be encoded as JSON: %v", err)
		}
	}

	for attempt := 0; ; attempt++ {
		status, raw, header, err := c.send(ctx, method, target, payload)
		if err != nil {
			if ctx.Err() != nil {
				return nil, ctx.Err()
			}
			if idempotent && attempt < c.maxRetries {
				if serr := c.sleep(ctx, backoff(attempt)); serr != nil {
					return nil, serr
				}
				continue
			}
			return nil, err
		}

		var envelope struct {
			Success           *bool    `json:"success"`
			Code              *string  `json:"code"`
			Error             *string  `json:"error"`
			Banned            bool     `json:"banned"`
			RetryAfterSeconds *float64 `json:"retryAfterSeconds"`
		}
		isJSON := len(raw) > 0 && json.Unmarshal(raw, &envelope) == nil && bytes.HasPrefix(bytes.TrimSpace(raw), []byte("{"))
		ok := status >= 200 && status < 300
		if ok && isJSON && (envelope.Success == nil || *envelope.Success) {
			if out != nil {
				if err := json.Unmarshal(raw, out); err != nil {
					return raw, &APIError{Status: status, Code: "INVALID_RESPONSE", Message: "response did not match the expected shape: " + err.Error(), Body: raw}
				}
			}
			return raw, nil
		}

		apiErr := &APIError{Status: status}
		if isJSON {
			apiErr.Body = raw
			apiErr.Banned = envelope.Banned
			if envelope.Code != nil {
				apiErr.Code = *envelope.Code
			}
			if envelope.Error != nil && *envelope.Error != "" {
				apiErr.Message = *envelope.Error
			}
			if envelope.RetryAfterSeconds != nil && *envelope.RetryAfterSeconds >= 0 {
				v := *envelope.RetryAfterSeconds
				apiErr.RetryAfterSeconds = &v
			}
		}
		if apiErr.RetryAfterSeconds == nil {
			if v, err := strconv.ParseFloat(header.Get("Retry-After"), 64); err == nil && v >= 0 {
				apiErr.RetryAfterSeconds = &v
			}
		}
		if apiErr.Code == "" && ok {
			apiErr.Code = "INVALID_RESPONSE"
		}
		if apiErr.Message == "" {
			if ok {
				apiErr.Message = "response was not a JSON success body"
			} else {
				apiErr.Message = "HTTP " + strconv.Itoa(status)
			}
		}

		busy := apiErr.Code == "DOMAIN_BUSY" || apiErr.Code == "ACCOUNT_BUSY"
		transient := idempotent && (status == 502 || status == 504 || (status == 503 && apiErr.Code == ""))
		if (busy || transient) && attempt < c.maxRetries {
			delay := backoff(attempt)
			if apiErr.RetryAfterSeconds != nil {
				delay = time.Duration(math.Min(*apiErr.RetryAfterSeconds*float64(time.Second), float64(maxRetryDelay)))
			}
			if serr := c.sleep(ctx, delay); serr != nil {
				return nil, serr
			}
			continue
		}
		return raw, apiErr
	}
}

func (c *Client) send(ctx context.Context, method, target string, payload []byte) (int, []byte, http.Header, error) {
	attemptCtx, cancel := context.WithTimeout(ctx, c.timeout)
	defer cancel()
	var reader io.Reader
	if payload != nil {
		reader = bytes.NewReader(payload)
	}
	req, err := http.NewRequestWithContext(attemptCtx, method, target, reader)
	if err != nil {
		return 0, nil, nil, invalid("cannot build request: %v", err)
	}
	req.Header.Set("Accept", "application/json")
	req.Header.Set("Authorization", "Bearer "+c.token)
	req.Header.Set("User-Agent", c.userAgent)
	if payload != nil {
		req.Header.Set("Content-Type", "application/json")
	}
	resp, err := c.httpClient.Do(req)
	if err != nil {
		timedOut := errors.Is(attemptCtx.Err(), context.DeadlineExceeded) && ctx.Err() == nil
		return 0, nil, nil, &NetworkError{Timeout: timedOut, Err: err}
	}
	defer resp.Body.Close()
	raw, err := io.ReadAll(io.LimitReader(resp.Body, maxResponseBytes))
	if err != nil {
		timedOut := errors.Is(attemptCtx.Err(), context.DeadlineExceeded) && ctx.Err() == nil
		return 0, nil, nil, &NetworkError{Timeout: timedOut, Err: err}
	}
	return resp.StatusCode, raw, resp.Header, nil
}

func backoff(attempt int) time.Duration {
	d := 500 * time.Millisecond << attempt
	if d > maxRetryDelay || d <= 0 {
		return maxRetryDelay
	}
	return d
}

func sleepContext(ctx context.Context, d time.Duration) error {
	if d <= 0 {
		return ctx.Err()
	}
	t := time.NewTimer(d)
	defer t.Stop()
	select {
	case <-ctx.Done():
		return ctx.Err()
	case <-t.C:
		return nil
	}
}

// ---- argument helpers ----

func text(name, v string) (string, error) {
	v = strings.TrimSpace(v)
	if v == "" {
		return "", invalid("%s is required", name)
	}
	return v, nil
}

func emailArg(name, v string) (string, error) {
	v = strings.ToLower(strings.TrimSpace(v))
	if v == "" {
		return "", invalid("%s is required", name)
	}
	if !emailPattern.MatchString(v) {
		return "", invalid("%s is not a valid email address", name)
	}
	return v, nil
}

func nameserversArg(list []string) ([]string, error) {
	if len(list) < 2 || len(list) > 10 {
		return nil, invalid("nameservers must have 2 to 10 host names")
	}
	out := make([]string, len(list))
	for i, ns := range list {
		ns = strings.TrimSpace(ns)
		if ns == "" {
			return nil, invalid("nameservers must not contain empty host names")
		}
		out[i] = ns
	}
	return out, nil
}

// query builds url.Values from name/value/isEmail triples.
func query(parts ...any) (url.Values, error) {
	q := url.Values{}
	for i := 0; i+2 < len(parts); i += 3 {
		name, value, isEmail := parts[i].(string), parts[i+1].(string), parts[i+2].(bool)
		var v string
		var err error
		if isEmail {
			v, err = emailArg(name, value)
		} else {
			v, err = text(name, value)
		}
		if err != nil {
			return nil, err
		}
		q.Set(name, v)
	}
	return q, nil
}
