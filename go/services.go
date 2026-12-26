package partnersdk

import (
	"context"
	"net/http"
)

// DomainsService manages domains registered through this partner.
type DomainsService struct{ c *Client }

// Register registers a Zerexa suffix domain. It is safe to retry: a repeat
// by the same email returns AlreadyRegistered.
func (s *DomainsService) Register(ctx context.Context, p RegisterParams) (*RegisterResponse, error) {
	email, err := emailArg("email", p.Email)
	if err != nil {
		return nil, err
	}
	sub, err := text("subdomain", p.Subdomain)
	if err != nil {
		return nil, err
	}
	domain, err := text("domain", p.Domain)
	if err != nil {
		return nil, err
	}
	ns, err := nameserversArg(p.Nameservers)
	if err != nil {
		return nil, err
	}
	body := map[string]any{"email": email, "subdomain": sub, "domain": domain, "nameservers": ns}
	if p.WhoisPrivacy != nil {
		body["whoisPrivacy"] = *p.WhoisPrivacy
	}
	var out RegisterResponse
	raw, err := s.c.do(ctx, http.MethodPost, "register", nil, body, true, &out)
	out.Raw = raw
	return finish(&out, err)
}

// List returns the email's domains registered through this partner.
func (s *DomainsService) List(ctx context.Context, email string) ([]Domain, error) {
	q, err := query("email", email, true)
	if err != nil {
		return nil, err
	}
	var out struct {
		Domains []Domain `json:"domains"`
	}
	if _, err := s.c.do(ctx, http.MethodGet, "domains", q, nil, true, &out); err != nil {
		return nil, err
	}
	if out.Domains == nil {
		out.Domains = []Domain{}
	}
	return out.Domains, nil
}

// Get returns one domain.
func (s *DomainsService) Get(ctx context.Context, email, fqdn string) (*Domain, error) {
	q, err := query("email", email, true, "fqdn", fqdn, false)
	if err != nil {
		return nil, err
	}
	var out struct {
		Domain Domain `json:"domain"`
	}
	if _, err := s.c.do(ctx, http.MethodGet, "domain", q, nil, true, &out); err != nil {
		return nil, err
	}
	return &out.Domain, nil
}

// UpdateNameservers replaces the nameservers (2-10), optionally switching WHOIS privacy too.
func (s *DomainsService) UpdateNameservers(ctx context.Context, p UpdateNameserversParams) (*Domain, error) {
	email, err := emailArg("email", p.Email)
	if err != nil {
		return nil, err
	}
	fqdn, err := text("fqdn", p.FQDN)
	if err != nil {
		return nil, err
	}
	ns, err := nameserversArg(p.Nameservers)
	if err != nil {
		return nil, err
	}
	body := map[string]any{"email": email, "fqdn": fqdn, "nameservers": ns}
	if p.WhoisPrivacy != nil {
		body["whoisPrivacy"] = *p.WhoisPrivacy
	}
	var out struct {
		Domain Domain `json:"domain"`
	}
	if _, err := s.c.do(ctx, http.MethodPost, "update", nil, body, false, &out); err != nil {
		return nil, err
	}
	return &out.Domain, nil
}

// SetWhoisPrivacy switches WHOIS privacy on or off.
func (s *DomainsService) SetWhoisPrivacy(ctx context.Context, email, fqdn string, enabled bool) (*WhoisPrivacyResult, error) {
	e, f, err := emailFQDN(email, fqdn)
	if err != nil {
		return nil, err
	}
	var out WhoisPrivacyResult
	_, err = s.c.do(ctx, http.MethodPost, "whois-privacy", nil, map[string]any{"email": e, "fqdn": f, "enabled": enabled}, false, &out)
	return finish(&out, err)
}

// Transfer moves the domain to another email.
func (s *DomainsService) Transfer(ctx context.Context, email, fqdn, recipientEmail string) (*TransferResult, error) {
	e, f, err := emailFQDN(email, fqdn)
	if err != nil {
		return nil, err
	}
	r, err := emailArg("recipientEmail", recipientEmail)
	if err != nil {
		return nil, err
	}
	var out TransferResult
	raw, err := s.c.do(ctx, http.MethodPost, "transfer", nil, map[string]any{"email": e, "fqdn": f, "recipient_email": r}, false, &out)
	out.Raw = raw
	return finish(&out, err)
}

// Delete deletes the domain. A DOMAIN_NOT_FOUND APIError means it is already gone.
func (s *DomainsService) Delete(ctx context.Context, email, fqdn string) error {
	e, f, err := emailFQDN(email, fqdn)
	if err != nil {
		return err
	}
	_, err = s.c.do(ctx, http.MethodPost, "delete", nil, map[string]any{"email": e, "fqdn": f}, false, nil)
	return err
}

// DNSService manages records of a domain delegated to Zerexa DNS, or of a
// hosted zone (pass the zone itself as fqdn).
type DNSService struct{ c *Client }

// List returns the zone's records.
func (s *DNSService) List(ctx context.Context, email, fqdn string) (*DNSRecords, error) {
	q, err := query("email", email, true, "fqdn", fqdn, false)
	if err != nil {
		return nil, err
	}
	var out DNSRecords
	_, err = s.c.do(ctx, http.MethodGet, "dns/records", q, nil, true, &out)
	return finish(&out, err)
}

// Create adds a record and returns the full record list.
func (s *DNSService) Create(ctx context.Context, email, fqdn string, record DNSRecordInput) (*DNSRecords, error) {
	return s.change(ctx, email, fqdn, "create", "", &record)
}

// Update changes a record. The name and type cannot change; delete and create instead.
func (s *DNSService) Update(ctx context.Context, email, fqdn string, id RecordID, record DNSRecordInput) (*DNSRecords, error) {
	if id == "" {
		return nil, invalid("id is required (use the ID returned by DNS.List)")
	}
	return s.change(ctx, email, fqdn, "update", id, &record)
}

// Delete removes a record and returns the remaining records.
func (s *DNSService) Delete(ctx context.Context, email, fqdn string, id RecordID) (*DNSRecords, error) {
	if id == "" {
		return nil, invalid("id is required (use the ID returned by DNS.List)")
	}
	return s.change(ctx, email, fqdn, "delete", id, nil)
}

func (s *DNSService) change(ctx context.Context, email, fqdn, action string, id RecordID, record *DNSRecordInput) (*DNSRecords, error) {
	e, f, err := emailFQDN(email, fqdn)
	if err != nil {
		return nil, err
	}
	body := map[string]any{"email": e, "fqdn": f, "action": action}
	if id != "" {
		body["id"] = string(id)
	}
	if record != nil {
		if record.Name == "" || record.Type == "" || record.Content == "" {
			return nil, invalid("record needs Name, Type and Content")
		}
		body["record"] = record
	}
	var out DNSRecords
	_, err = s.c.do(ctx, http.MethodPost, "dns/records", nil, body, false, &out)
	return finish(&out, err)
}

// HostedZonesService manages any domain hosted on Zerexa DNS through this partner.
type HostedZonesService struct{ c *Client }

// Create hosts a domain on Zerexa DNS. The server does not check ownership:
// verify that the user owns the domain first. Safe to retry.
func (s *HostedZonesService) Create(ctx context.Context, email, domain string) (*HostedZoneCreateResult, error) {
	e, d, err := emailDomain(email, domain)
	if err != nil {
		return nil, err
	}
	var out HostedZoneCreateResult
	raw, err := s.c.do(ctx, http.MethodPost, "hosted-zones", nil, map[string]any{"email": e, "domain": d}, true, &out)
	out.Raw = raw
	return finish(&out, err)
}

// List returns the email's hosted zones.
func (s *HostedZonesService) List(ctx context.Context, email string) ([]HostedZone, error) {
	q, err := query("email", email, true)
	if err != nil {
		return nil, err
	}
	var out struct {
		HostedZones []HostedZone `json:"hostedZones"`
	}
	if _, err := s.c.do(ctx, http.MethodGet, "hosted-zones", q, nil, true, &out); err != nil {
		return nil, err
	}
	if out.HostedZones == nil {
		out.HostedZones = []HostedZone{}
	}
	return out.HostedZones, nil
}

// Get returns one hosted zone.
func (s *HostedZonesService) Get(ctx context.Context, email, domain string) (*HostedZone, error) {
	q, err := query("email", email, true, "domain", domain, false)
	if err != nil {
		return nil, err
	}
	var out struct {
		HostedZone HostedZone `json:"hostedZone"`
	}
	if _, err := s.c.do(ctx, http.MethodGet, "hosted-zone", q, nil, true, &out); err != nil {
		return nil, err
	}
	return &out.HostedZone, nil
}

// Transfer moves the hosted zone to another email.
func (s *HostedZonesService) Transfer(ctx context.Context, email, domain, recipientEmail string) error {
	e, d, err := emailDomain(email, domain)
	if err != nil {
		return err
	}
	r, err := emailArg("recipientEmail", recipientEmail)
	if err != nil {
		return err
	}
	_, err = s.c.do(ctx, http.MethodPost, "hosted-zones/transfer", nil, map[string]any{"email": e, "domain": d, "recipient_email": r}, false, nil)
	return err
}

// Delete removes the hosted zone and all its records.
func (s *HostedZonesService) Delete(ctx context.Context, email, domain string) error {
	e, d, err := emailDomain(email, domain)
	if err != nil {
		return err
	}
	_, err = s.c.do(ctx, http.MethodPost, "hosted-zones/delete", nil, map[string]any{"email": e, "domain": d}, false, nil)
	return err
}

func emailFQDN(email, fqdn string) (string, string, error) {
	e, err := emailArg("email", email)
	if err != nil {
		return "", "", err
	}
	f, err := text("fqdn", fqdn)
	return e, f, err
}

func emailDomain(email, domain string) (string, string, error) {
	e, err := emailArg("email", email)
	if err != nil {
		return "", "", err
	}
	d, err := text("domain", domain)
	return e, d, err
}
