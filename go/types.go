package partnersdk

import (
	"encoding/json"
	"fmt"
)

// Account describes the Zerexa Domains account a request touched.
type Account struct {
	Email string `json:"email"`
	// Source is "noxc" (a partner shadow account) or "zerexa".
	Source string `json:"source"`
	// Status is "pending_activation", "active" or "not_registered".
	Status string `json:"status"`
	// Created is true when this request created a pending shadow account.
	Created bool `json:"created"`
}

// Quota is the email's own direct-registration quota. Partner registrations
// are unlimited, so these numbers are informational only.
type Quota struct {
	Type               string  `json:"type"` // "regular", "psl" or "web3"
	RootDomain         string  `json:"rootDomain"`
	Unlimited          bool    `json:"unlimited"`
	CanRegister        bool    `json:"canRegister"`
	Reason             *string `json:"reason"`
	Remaining          int     `json:"remaining"`
	Used               int     `json:"used"`
	TotalLimit         int     `json:"totalLimit"`
	Reserved           *int    `json:"reserved,omitempty"`
	BaseLimit          *int    `json:"baseLimit,omitempty"`
	ExtraLimit         *int    `json:"extraLimit,omitempty"`
	SharedPslRemaining *int    `json:"sharedPslRemaining,omitempty"`
	Dedicated          *int    `json:"dedicated,omitempty"`
	DedicatedRemaining *int    `json:"dedicatedRemaining,omitempty"`
	Shared             *int    `json:"shared,omitempty"`
	SharedUsed         *int    `json:"sharedUsed,omitempty"`
	SharedRemaining    *int    `json:"sharedRemaining,omitempty"`
	SponsoredRemaining *int    `json:"sponsoredRemaining,omitempty"`
}

// QuotaResponse is the answer to Client.Quota.
type QuotaResponse struct {
	Email             string          `json:"email"`
	Domain            string          `json:"domain"`
	AccountExists     bool            `json:"accountExists"`
	WillCreateAccount bool            `json:"willCreateAccount"`
	AccountStatus     string          `json:"accountStatus"`
	Account           Account         `json:"account"`
	Banned            bool            `json:"banned"`
	CanRegister       bool            `json:"canRegister"`
	Reason            *string         `json:"reason"`
	Quota             Quota           `json:"quota"`
	Raw               json.RawMessage `json:"-"`
}

// Domain is a domain registered through this partner.
type Domain struct {
	FQDN         string   `json:"fqdn"`
	DisplayFQDN  string   `json:"displayFqdn"`
	Subdomain    string   `json:"subdomain"`
	Domain       string   `json:"domain"`
	Email        string   `json:"email"`
	Nameservers  []string `json:"nameservers"`
	WhoisPrivacy bool     `json:"whoisPrivacy"`
	Statuses     []string `json:"statuses"`
	Source       string   `json:"source"`
	ManagedBy    string   `json:"managedBy"`
	// Partner is the partner ID that registered the domain.
	Partner string `json:"partner"`
	// Manageable is always false: partner domains are read-only in the Zerexa dashboard.
	Manageable       bool   `json:"manageable"`
	CreatedAt        *int64 `json:"created_at"`
	PartnerCreatedAt *int64 `json:"noxc_created_at"`
}

// RegisterParams are the fields of Domains.Register.
type RegisterParams struct {
	Email     string
	Subdomain string // single label, e.g. "hello"
	Domain    string // suffix, e.g. "fj.kg"
	// Nameservers takes 2 to 10 host names. Use ZerexaDNSNameservers() to host on Zerexa DNS.
	Nameservers []string
	// WhoisPrivacy defaults to true on the server when nil.
	WhoisPrivacy *bool
}

// RegisterResponse is the answer to Domains.Register.
type RegisterResponse struct {
	FQDN        string  `json:"fqdn"`
	DisplayFQDN string  `json:"displayFqdn"`
	Email       string  `json:"email"`
	Source      string  `json:"source"`
	ManagedBy   string  `json:"managedBy"`
	Account     Account `json:"account"`
	Quota       Quota   `json:"quota"`
	// AlreadyRegistered is true when this email had already registered the domain through you.
	AlreadyRegistered bool            `json:"alreadyRegistered"`
	Raw               json.RawMessage `json:"-"`
}

// UpdateNameserversParams are the fields of Domains.UpdateNameservers.
type UpdateNameserversParams struct {
	Email        string
	FQDN         string
	Nameservers  []string
	WhoisPrivacy *bool
}

// WhoisPrivacyResult is the answer to Domains.SetWhoisPrivacy.
type WhoisPrivacyResult struct {
	FQDN    string `json:"fqdn"`
	Enabled bool   `json:"enabled"`
	// ProxyEmail is the relay address while enabled, nil when disabled.
	ProxyEmail *string `json:"proxy_email"`
}

// TransferResult is the answer to Domains.Transfer.
type TransferResult struct {
	RecipientEmail   string          `json:"recipient_email"`
	RecipientAccount Account         `json:"recipientAccount"`
	Domain           Domain          `json:"domain"`
	Raw              json.RawMessage `json:"-"`
}

// RecordID is a DNS record ID. The server may send it as a string or a number.
type RecordID string

// UnmarshalJSON accepts both "7" and 7.
func (r *RecordID) UnmarshalJSON(data []byte) error {
	var s string
	if err := json.Unmarshal(data, &s); err == nil {
		*r = RecordID(s)
		return nil
	}
	var n json.Number
	if err := json.Unmarshal(data, &n); err != nil {
		return fmt.Errorf("record id: %w", err)
	}
	*r = RecordID(n.String())
	return nil
}

// DNSRecord is one record as the server returns it.
type DNSRecord struct {
	ID       RecordID `json:"id"`
	Name     string   `json:"name"`
	Type     string   `json:"type"`
	Content  string   `json:"content"`
	TTL      int      `json:"ttl"`
	Priority int      `json:"priority"`
}

// DNSRecordInput is a record to create or update.
type DNSRecordInput struct {
	// Name is the full host name, or "@" for the apex of a hosted zone.
	Name string `json:"name"`
	// Type is A, AAAA, CNAME, MX, TXT, SRV, CAA, NS, HTTPS, SVCB, TLSA, SSHFP, NAPTR or LOC.
	Type    string `json:"type"`
	Content string `json:"content"`
	// TTL is 60 to 86400; zero lets the server use its default (600).
	TTL int `json:"ttl,omitempty"`
	// Priority is used by MX and SRV only.
	Priority *int `json:"priority,omitempty"`
}

// DNSRecords is the answer to every DNS call: the zone's full record list.
type DNSRecords struct {
	FQDN        string      `json:"fqdn"`
	Nameservers []string    `json:"nameservers"`
	RecordTypes []string    `json:"recordTypes"`
	MaxRecords  int         `json:"maxRecords"`
	Records     []DNSRecord `json:"records"`
}

// HostedZone is any domain hosted on Zerexa DNS through this partner.
type HostedZone struct {
	Domain        string   `json:"domain"`
	DisplayDomain string   `json:"displayDomain"`
	Email         string   `json:"email"`
	Nameservers   []string `json:"nameservers"`
	Source        string   `json:"source"`
	ManagedBy     string   `json:"managedBy"`
	Manageable    bool     `json:"manageable"`
	CreatedAt     *int64   `json:"created_at"`
}

// HostedZoneCreateResult is the answer to HostedZones.Create.
type HostedZoneCreateResult struct {
	HostedZone
	Account Account `json:"account"`
	// AlreadyHosted is true when this email already hosted the domain through you.
	AlreadyHosted bool            `json:"alreadyHosted"`
	Raw           json.RawMessage `json:"-"`
}

func (r RecordID) String() string { return string(r) }
