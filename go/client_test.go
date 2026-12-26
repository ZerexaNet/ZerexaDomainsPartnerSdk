package partnersdk

import (
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"net/http"
	"net/http/httptest"
	"reflect"
	"strings"
	"sync"
	"testing"
	"time"
)

const testToken = "secret-inbound-token"

type reply struct {
	status  int
	body    string
	headers map[string]string
	delay   time.Duration
}

type call struct {
	method, path string
	query        map[string]string
	header       http.Header
	body         map[string]any
}

type stub struct {
	mu      sync.Mutex
	replies []reply
	calls   []call
	srv     *httptest.Server
}

func newStub(t *testing.T, replies ...reply) *stub {
	s := &stub{replies: replies}
	s.srv = httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		raw, _ := io.ReadAll(r.Body)
		c := call{method: r.Method, path: r.URL.Path, query: map[string]string{}, header: r.Header.Clone()}
		for k, v := range r.URL.Query() {
			c.query[k] = v[0]
		}
		if len(raw) > 0 {
			_ = json.Unmarshal(raw, &c.body)
		}
		s.mu.Lock()
		s.calls = append(s.calls, c)
		rep := s.replies[0]
		if len(s.replies) > 1 {
			s.replies = s.replies[1:]
		}
		s.mu.Unlock()
		if rep.delay > 0 {
			select {
			case <-time.After(rep.delay):
			case <-r.Context().Done():
				return
			}
		}
		for k, v := range rep.headers {
			w.Header().Set(k, v)
		}
		w.Header().Set("Content-Type", "application/json")
		w.WriteHeader(rep.status)
		_, _ = io.WriteString(w, rep.body)
	}))
	t.Cleanup(s.srv.Close)
	return s
}

func okReply(extra string) reply {
	if extra == "" {
		return reply{status: 200, body: `{"success":true}`}
	}
	return reply{status: 200, body: `{"success":true,` + extra + `}`}
}

func testClient(t *testing.T, base string, mod func(*Options)) (*Client, *[]time.Duration) {
	opts := Options{PartnerID: "acme", Token: testToken, BaseURL: base}
	if mod != nil {
		mod(&opts)
	}
	c, err := NewClient(opts)
	if err != nil {
		t.Fatal(err)
	}
	var sleeps []time.Duration
	c.sleep = func(ctx context.Context, d time.Duration) error { sleeps = append(sleeps, d); return ctx.Err() }
	return c, &sleeps
}

func TestEveryMethodHitsTheDocumentedEndpoint(t *testing.T) {
	ctx := context.Background()
	e, fqdn := "u@example.com", "hello.fj.kg"
	f := false
	rec := DNSRecordInput{Name: "www.hello.fj.kg", Type: "A", Content: "192.0.2.9", TTL: 600}
	recMap := map[string]any{"name": "www.hello.fj.kg", "type": "A", "content": "192.0.2.9", "ttl": float64(600)}
	cases := []struct {
		name   string
		run    func(*Client) error
		method string
		path   string
		query  map[string]string
		body   map[string]any
	}{
		{"quota", func(c *Client) error { _, err := c.Quota(ctx, "U@Example.com", "fj.kg"); return err }, "GET", "quota", map[string]string{"email": e, "domain": "fj.kg"}, nil},
		{"register", func(c *Client) error {
			_, err := c.Domains.Register(ctx, RegisterParams{Email: e, Subdomain: "hello", Domain: "fj.kg", Nameservers: ZerexaDNSNameservers(), WhoisPrivacy: &f})
			return err
		}, "POST", "register", map[string]string{}, map[string]any{"email": e, "subdomain": "hello", "domain": "fj.kg", "nameservers": []any{"ns1.dns.zerexa.net", "ns2.dns.zerexa.net", "ns3.dns.zerexa.net", "ns4.dns.zerexa.net"}, "whoisPrivacy": false}},
		{"list", func(c *Client) error { _, err := c.Domains.List(ctx, e); return err }, "GET", "domains", map[string]string{"email": e}, nil},
		{"get", func(c *Client) error { _, err := c.Domains.Get(ctx, e, fqdn); return err }, "GET", "domain", map[string]string{"email": e, "fqdn": fqdn}, nil},
		{"update", func(c *Client) error {
			_, err := c.Domains.UpdateNameservers(ctx, UpdateNameserversParams{Email: e, FQDN: fqdn, Nameservers: []string{"a.example.net", "b.example.net"}})
			return err
		}, "POST", "update", map[string]string{}, map[string]any{"email": e, "fqdn": fqdn, "nameservers": []any{"a.example.net", "b.example.net"}}},
		{"whois", func(c *Client) error { _, err := c.Domains.SetWhoisPrivacy(ctx, e, fqdn, false); return err }, "POST", "whois-privacy", map[string]string{}, map[string]any{"email": e, "fqdn": fqdn, "enabled": false}},
		{"transfer", func(c *Client) error { _, err := c.Domains.Transfer(ctx, e, fqdn, "v@example.com"); return err }, "POST", "transfer", map[string]string{}, map[string]any{"email": e, "fqdn": fqdn, "recipient_email": "v@example.com"}},
		{"delete", func(c *Client) error { return c.Domains.Delete(ctx, e, fqdn) }, "POST", "delete", map[string]string{}, map[string]any{"email": e, "fqdn": fqdn}},
		{"dns list", func(c *Client) error { _, err := c.DNS.List(ctx, e, fqdn); return err }, "GET", "dns/records", map[string]string{"email": e, "fqdn": fqdn}, nil},
		{"dns create", func(c *Client) error { _, err := c.DNS.Create(ctx, e, fqdn, rec); return err }, "POST", "dns/records", map[string]string{}, map[string]any{"email": e, "fqdn": fqdn, "action": "create", "record": recMap}},
		{"dns update", func(c *Client) error { _, err := c.DNS.Update(ctx, e, fqdn, "7", rec); return err }, "POST", "dns/records", map[string]string{}, map[string]any{"email": e, "fqdn": fqdn, "action": "update", "id": "7", "record": recMap}},
		{"dns delete", func(c *Client) error { _, err := c.DNS.Delete(ctx, e, fqdn, "7"); return err }, "POST", "dns/records", map[string]string{}, map[string]any{"email": e, "fqdn": fqdn, "action": "delete", "id": "7"}},
		{"zone create", func(c *Client) error { _, err := c.HostedZones.Create(ctx, e, "example.com"); return err }, "POST", "hosted-zones", map[string]string{}, map[string]any{"email": e, "domain": "example.com"}},
		{"zone list", func(c *Client) error { _, err := c.HostedZones.List(ctx, e); return err }, "GET", "hosted-zones", map[string]string{"email": e}, nil},
		{"zone get", func(c *Client) error { _, err := c.HostedZones.Get(ctx, e, "example.com"); return err }, "GET", "hosted-zone", map[string]string{"email": e, "domain": "example.com"}, nil},
		{"zone transfer", func(c *Client) error { return c.HostedZones.Transfer(ctx, e, "example.com", "v@example.com") }, "POST", "hosted-zones/transfer", map[string]string{}, map[string]any{"email": e, "domain": "example.com", "recipient_email": "v@example.com"}},
		{"zone delete", func(c *Client) error { return c.HostedZones.Delete(ctx, e, "example.com") }, "POST", "hosted-zones/delete", map[string]string{}, map[string]any{"email": e, "domain": "example.com"}},
	}
	for _, tc := range cases {
		t.Run(tc.name, func(t *testing.T) {
			s := newStub(t, okReply(""))
			c, _ := testClient(t, s.srv.URL, nil)
			if err := tc.run(c); err != nil {
				t.Fatal(err)
			}
			if len(s.calls) != 1 {
				t.Fatalf("calls = %d", len(s.calls))
			}
			got := s.calls[0]
			if got.method != tc.method || got.path != "/api/acme/"+tc.path {
				t.Fatalf("%s %s", got.method, got.path)
			}
			if !reflect.DeepEqual(got.query, tc.query) {
				t.Fatalf("query = %v, want %v", got.query, tc.query)
			}
			if !reflect.DeepEqual(got.body, tc.body) {
				t.Fatalf("body = %v, want %v", got.body, tc.body)
			}
			if got.header.Get("Authorization") != "Bearer "+testToken || got.header.Get("User-Agent") != "zerexa-partner-sdk-go/"+Version {
				t.Fatalf("headers = %v", got.header)
			}
			if wantCT := map[bool]string{true: "", false: "application/json"}[tc.body == nil]; got.header.Get("Content-Type") != wantCT {
				t.Fatalf("content-type = %q", got.header.Get("Content-Type"))
			}
		})
	}
}

func TestTypedResponsesDecode(t *testing.T) {
	s := newStub(t, reply{status: 200, body: `{"success":true,"records":[{"id":7,"name":"a.fj.kg","type":"A","content":"192.0.2.1","ttl":600,"priority":0},{"id":"x","name":"b","type":"TXT","content":"v","ttl":60,"priority":0}]}`})
	c, _ := testClient(t, s.srv.URL, nil)
	recs, err := c.DNS.List(context.Background(), "u@example.com", "a.fj.kg")
	if err != nil {
		t.Fatal(err)
	}
	if recs.Records[0].ID != "7" || recs.Records[1].ID != "x" {
		t.Fatalf("ids = %q %q", recs.Records[0].ID, recs.Records[1].ID)
	}
}

func TestAPIErrorFields(t *testing.T) {
	s := newStub(t, reply{status: 403, body: `{"success":false,"code":"EMAIL_MISMATCH","error":"mismatch","banned":true}`})
	c, _ := testClient(t, s.srv.URL, nil)
	_, err := c.Domains.Get(context.Background(), "u@example.com", "x.fj.kg")
	var apiErr *APIError
	if !errors.As(err, &apiErr) {
		t.Fatalf("err = %v", err)
	}
	if apiErr.Status != 403 || apiErr.Code != "EMAIL_MISMATCH" || apiErr.Message != "mismatch" || !apiErr.Banned || len(apiErr.Body) == 0 {
		t.Fatalf("%+v", apiErr)
	}
}

func TestSuccessFalseAndNonJSON(t *testing.T) {
	s := newStub(t, reply{status: 200, body: `{"success":false,"code":"X","error":"nope"}`}, reply{status: 400, body: `<html>bad</html>`})
	c, _ := testClient(t, s.srv.URL, nil)
	var apiErr *APIError
	if _, err := c.Domains.List(context.Background(), "u@example.com"); !errors.As(err, &apiErr) || apiErr.Status != 200 || apiErr.Code != "X" {
		t.Fatalf("err = %v", err)
	}
	if _, err := c.Domains.List(context.Background(), "u@example.com"); !errors.As(err, &apiErr) || apiErr.Status != 400 || apiErr.Code != "" || apiErr.Body != nil {
		t.Fatalf("err = %v", err)
	}
}

func TestBusyRetriesAfterRetryAfterSeconds(t *testing.T) {
	s := newStub(t, reply{status: 409, body: `{"success":false,"code":"DOMAIN_BUSY","error":"busy","retryAfterSeconds":3}`}, okReply(`"alreadyRegistered":true`))
	c, sleeps := testClient(t, s.srv.URL, nil)
	res, err := c.Domains.Register(context.Background(), RegisterParams{Email: "u@example.com", Subdomain: "a", Domain: "fj.kg", Nameservers: []string{"a.x.net", "b.x.net"}})
	if err != nil || !res.AlreadyRegistered || len(s.calls) != 2 {
		t.Fatalf("res=%v err=%v calls=%d", res, err, len(s.calls))
	}
	if !reflect.DeepEqual(*sleeps, []time.Duration{3 * time.Second}) {
		t.Fatalf("sleeps = %v", *sleeps)
	}
}

func TestBusyStopsAfterMaxRetries(t *testing.T) {
	s := newStub(t, reply{status: 409, body: `{"success":false,"code":"ACCOUNT_BUSY","error":"busy"}`, headers: map[string]string{"Retry-After": "0"}})
	c, _ := testClient(t, s.srv.URL, nil)
	_, err := c.Domains.List(context.Background(), "u@example.com")
	var apiErr *APIError
	if !errors.As(err, &apiErr) || apiErr.Code != "ACCOUNT_BUSY" || apiErr.RetryAfterSeconds == nil || *apiErr.RetryAfterSeconds != 0 || len(s.calls) != 3 {
		t.Fatalf("err=%v calls=%d", err, len(s.calls))
	}
}

func TestTransientRetries(t *testing.T) {
	s := newStub(t, reply{status: 502, body: `{"success":false,"code":"DNS_PROVIDER_ERROR","error":"up"}`}, okReply(""))
	c, sleeps := testClient(t, s.srv.URL, func(o *Options) { o.MaxRetries = 1 })
	if _, err := c.DNS.List(context.Background(), "u@example.com", "a.fj.kg"); err != nil || len(s.calls) != 2 || (*sleeps)[0] != 500*time.Millisecond {
		t.Fatalf("err=%v calls=%d sleeps=%v", err, len(s.calls), *sleeps)
	}
	s2 := newStub(t, reply{status: 503, body: `{"success":false,"code":"NOXC_NOT_CONFIGURED","error":"off"}`})
	c2, _ := testClient(t, s2.srv.URL, func(o *Options) { o.MaxRetries = 3 })
	if _, err := c2.Domains.List(context.Background(), "u@example.com"); err == nil || len(s2.calls) != 1 {
		t.Fatalf("err=%v calls=%d", err, len(s2.calls))
	}
}

func TestNetworkFailuresRetryOnlyIdempotentCalls(t *testing.T) {
	dead := "http://127.0.0.1:9"
	c, sleeps := testClient(t, dead, nil)
	_, err := c.Domains.List(context.Background(), "u@example.com")
	var netErr *NetworkError
	if !errors.As(err, &netErr) || netErr.Timeout {
		t.Fatalf("err = %v", err)
	}
	if !reflect.DeepEqual(*sleeps, []time.Duration{500 * time.Millisecond, time.Second}) {
		t.Fatalf("sleeps = %v", *sleeps)
	}
	c2, sleeps2 := testClient(t, dead, nil)
	if err := c2.Domains.Delete(context.Background(), "u@example.com", "a.fj.kg"); !errors.As(err, &netErr) || len(*sleeps2) != 0 {
		t.Fatalf("delete must not be resent: err=%v sleeps=%v", err, *sleeps2)
	}
}

func TestTimeout(t *testing.T) {
	s := newStub(t, reply{status: 200, body: `{"success":true}`, delay: time.Second})
	c, _ := testClient(t, s.srv.URL, func(o *Options) { o.Timeout = 50 * time.Millisecond; o.MaxRetries = -1 })
	_, err := c.Domains.List(context.Background(), "u@example.com")
	var netErr *NetworkError
	if !errors.As(err, &netErr) || !netErr.Timeout {
		t.Fatalf("err = %v", err)
	}
}

func TestCallerCancelStopsRetries(t *testing.T) {
	c, err := NewClient(Options{PartnerID: "acme", Token: testToken, BaseURL: "http://127.0.0.1:9", MaxRetries: 5})
	if err != nil {
		t.Fatal(err)
	}
	ctx, cancel := context.WithTimeout(context.Background(), 100*time.Millisecond)
	defer cancel()
	start := time.Now()
	_, err = c.Domains.List(ctx, "u@example.com")
	if !errors.Is(err, context.DeadlineExceeded) || time.Since(start) > 2*time.Second {
		t.Fatalf("err=%v elapsed=%v", err, time.Since(start))
	}
}

func TestRedirectsAreNotFollowed(t *testing.T) {
	s := newStub(t, reply{status: 302, body: `{}`, headers: map[string]string{"Location": "http://127.0.0.1:9/steal"}})
	c, _ := testClient(t, s.srv.URL, nil)
	_, err := c.Domains.List(context.Background(), "u@example.com")
	var apiErr *APIError
	if !errors.As(err, &apiErr) || apiErr.Status != 302 || len(s.calls) != 1 {
		t.Fatalf("err=%v calls=%d", err, len(s.calls))
	}
}

func TestInvalidArgumentsFailBeforeRequest(t *testing.T) {
	s := newStub(t, okReply(""))
	c, _ := testClient(t, s.srv.URL, nil)
	ctx := context.Background()
	checks := []error{
		func() error { _, err := c.Domains.List(ctx, "not-an-email"); return err }(),
		func() error {
			_, err := c.Domains.Register(ctx, RegisterParams{Email: "u@example.com", Subdomain: "a", Domain: "fj.kg", Nameservers: []string{"one"}})
			return err
		}(),
		func() error {
			_, err := c.DNS.Update(ctx, "u@example.com", "a.fj.kg", "", DNSRecordInput{})
			return err
		}(),
		func() error {
			_, err := c.DNS.Create(ctx, "u@example.com", "a.fj.kg", DNSRecordInput{Name: "a"})
			return err
		}(),
		func() error { _, err := c.Domains.Transfer(ctx, "u@example.com", "a.fj.kg", ""); return err }(),
	}
	for i, err := range checks {
		if !errors.Is(err, ErrInvalidArgument) {
			t.Fatalf("check %d: err = %v", i, err)
		}
	}
	if len(s.calls) != 0 {
		t.Fatalf("calls = %d", len(s.calls))
	}
}

func TestOptionsValidation(t *testing.T) {
	for _, o := range []Options{
		{PartnerID: "Bad_ID", Token: testToken},
		{PartnerID: "acme", Token: " "},
		{PartnerID: "acme", Token: testToken, BaseURL: "ftp://x"},
		{PartnerID: "acme", Token: testToken, Timeout: -1},
	} {
		if _, err := NewClient(o); !errors.Is(err, ErrInvalidArgument) {
			t.Fatalf("%+v: err = %v", o.PartnerID, err)
		}
	}
}

func TestTokenNotInFormattedOutput(t *testing.T) {
	c, _ := testClient(t, "https://nic.fj.kg", nil)
	for _, verb := range []string{"%v", "%+v", "%#v", "%s"} {
		if out := fmt.Sprintf(verb, c); strings.Contains(out, testToken) {
			t.Fatalf("%s leaked the token: %s", verb, out)
		}
	}
}

func TestBaseURLPathPrefix(t *testing.T) {
	s := newStub(t, okReply(`"domains":[]`))
	c, _ := testClient(t, s.srv.URL+"/prefix/", nil)
	list, err := c.Domains.List(context.Background(), "u@example.com")
	if err != nil || list == nil || len(list) != 0 || s.calls[0].path != "/prefix/api/acme/domains" {
		t.Fatalf("list=%v err=%v path=%s", list, err, s.calls[0].path)
	}
}
