// Type declarations for zerexa-partner-sdk.
// Field names follow docs/PARTNER_API.md and docs/NOXC_API.md.

export declare const VERSION: string;
export declare const DEFAULT_BASE_URL: string;
/** Use these as `nameservers` to host the domain on Zerexa DNS and manage records with `client.dns`. */
export declare const ZEREXA_DNS_NAMESERVERS: readonly ['ns1.dns.zerexa.net', 'ns2.dns.zerexa.net', 'ns3.dns.zerexa.net', 'ns4.dns.zerexa.net'];

export interface ClientOptions {
  /** Partner ID set in Zerexa admin: the path segment in /api/<partnerId>/. */
  partnerId: string;
  /** Inbound token for that partner. Keep it on your server. */
  token: string;
  /** Defaults to https://nic.fj.kg. */
  baseUrl?: string;
  /** Per-attempt timeout in milliseconds. Default 15000. */
  timeoutMs?: number;
  /** Retries for busy responses and for network failures on safe calls. Default 2. */
  maxRetries?: number;
  /** Custom fetch implementation. Defaults to globalThis.fetch. */
  fetch?: (input: string, init?: RequestInit) => Promise<Response>;
  /** Extra text appended to the SDK User-Agent. */
  userAgent?: string;
  /** Allow use inside a browser page. This exposes the token to every visitor. */
  dangerouslyAllowBrowser?: boolean;
}

export interface CallOptions {
  /** Abort the call, including any pending retry wait. */
  signal?: AbortSignal;
}

export interface RequestOptions extends CallOptions {
  query?: Record<string, string | number | boolean | undefined | null>;
  body?: unknown;
  /** Allow retries after network failures and 502/504. Defaults to true for GET. */
  idempotent?: boolean;
}

export type AccountSource = 'noxc' | 'zerexa' | (string & {});
export type AccountStatus = 'pending_activation' | 'active' | 'not_registered' | (string & {});

export interface Account {
  email: string;
  source: AccountSource;
  status: AccountStatus;
  /** True when this request created a pending shadow account. */
  created: boolean;
}

export interface Quota {
  type: 'regular' | 'psl' | 'web3';
  rootDomain: string;
  /** Always true for partner registrations. */
  unlimited: boolean;
  canRegister: boolean;
  reason: string | null;
  /** The email's own direct-registration quota, informational only. */
  remaining: number;
  used: number;
  totalLimit: number;
  reserved?: number;
  baseLimit?: number;
  extraLimit?: number;
  sharedPslRemaining?: number;
  dedicated?: number;
  dedicatedRemaining?: number;
  shared?: number;
  sharedUsed?: number;
  sharedRemaining?: number;
  sponsoredRemaining?: number;
  [key: string]: unknown;
}

export interface QuotaResponse {
  success: true;
  email: string;
  domain: string;
  accountExists: boolean;
  willCreateAccount: boolean;
  accountStatus: AccountStatus;
  account: Account;
  banned: boolean;
  canRegister: boolean;
  reason: string | null;
  quota: Quota;
  [key: string]: unknown;
}

export interface Domain {
  fqdn: string;
  displayFqdn: string;
  subdomain: string;
  domain: string;
  email: string;
  nameservers: string[];
  whoisPrivacy: boolean;
  whois_privacy_enabled: boolean;
  statuses: string[];
  /** Historical value "noxc" for every partner; see `partner`. */
  source: string;
  managedBy: string;
  /** Partner ID that registered the domain. */
  partner: string;
  /** Always false: partner domains are read-only in the Zerexa user dashboard. */
  manageable: boolean;
  created_at: number | null;
  noxc_created_at: number | null;
  [key: string]: unknown;
}

export interface RegisterParams {
  email: string;
  /** Single label, e.g. "hello". */
  subdomain: string;
  /** Suffix, e.g. "fj.kg" or "ccp.tw". */
  domain: string;
  /** 2 to 10 host names. Use ZEREXA_DNS_NAMESERVERS to host on Zerexa DNS. */
  nameservers: string[];
  /** Default true. */
  whoisPrivacy?: boolean;
}

export interface RegisterResponse {
  success: true;
  fqdn: string;
  displayFqdn: string;
  email: string;
  source: string;
  managedBy: string;
  account: Account;
  quota: Quota;
  /** True when this email had already registered this domain through you. */
  alreadyRegistered?: boolean;
  [key: string]: unknown;
}

export interface DomainListResponse {
  success: true;
  email: string;
  domains: Domain[];
  [key: string]: unknown;
}

export interface DomainResponse {
  success: true;
  domain: Domain;
  [key: string]: unknown;
}

export interface UpdateNameserversParams {
  email: string;
  fqdn: string;
  nameservers: string[];
  whoisPrivacy?: boolean;
}

export interface WhoisPrivacyParams {
  email: string;
  fqdn: string;
  enabled: boolean;
}

export interface WhoisPrivacyResponse {
  success: true;
  fqdn: string;
  enabled: boolean;
  /** Relay address while enabled, null when disabled. */
  proxy_email: string | null;
  [key: string]: unknown;
}

export interface TransferParams {
  email: string;
  fqdn: string;
  recipientEmail: string;
}

export interface TransferResponse {
  success: true;
  recipient_email: string;
  recipientAccount: Account;
  account: Account;
  domain: Domain;
  [key: string]: unknown;
}

export interface DomainRef {
  email: string;
  fqdn: string;
}

export type DnsRecordType = 'A' | 'AAAA' | 'CNAME' | 'MX' | 'TXT' | 'SRV' | 'CAA' | 'NS' | 'HTTPS' | 'SVCB' |
  'TLSA' | 'SSHFP' | 'NAPTR' | 'LOC' | (string & {});

export interface DnsRecordInput {
  /** Full host name, or "@" for the zone apex of a hosted zone. */
  name: string;
  type: DnsRecordType;
  content: string;
  /** 60 to 86400, default 600. */
  ttl?: number;
  /** MX and SRV only. */
  priority?: number;
}

export interface DnsRecord {
  id: string;
  name: string;
  type: DnsRecordType;
  content: string;
  ttl: number;
  priority: number;
  [key: string]: unknown;
}

export interface DnsRecordsResponse {
  success: true;
  fqdn: string;
  nameservers?: string[];
  recordTypes?: string[];
  maxRecords?: number;
  records: DnsRecord[];
  [key: string]: unknown;
}

export interface HostedZone {
  domain: string;
  displayDomain: string;
  email: string;
  nameservers: string[];
  source: string;
  managedBy: string;
  manageable: boolean;
  created_at: number | null;
  [key: string]: unknown;
}

export interface HostedZoneCreateResponse extends HostedZone {
  success: true;
  account: Account;
  /** True when this email already hosted this domain through you. */
  alreadyHosted?: boolean;
}

export interface HostedZoneRef {
  email: string;
  domain: string;
}

export interface ApiResponse {
  success: true;
  [key: string]: unknown;
}

export declare class ZerexaApiError extends Error {
  name: 'ZerexaApiError';
  /** HTTP status. */
  status: number;
  /** Server error code such as DOMAIN_TAKEN or EMAIL_MISMATCH, or null. */
  code: string | null;
  /** Seconds the server asked to wait before retrying, when given. */
  retryAfterSeconds: number | null;
  /** True for a banned account. */
  banned: boolean;
  /** Parsed response body, or null if it was not JSON. */
  body: Record<string, unknown> | null;
}

export declare class ZerexaNetworkError extends Error {
  name: 'ZerexaNetworkError';
  /** True when the per-attempt timeout fired. */
  timeout: boolean;
}

export declare class ZerexaPartnerClient {
  constructor(options: ClientOptions);
  readonly partnerId: string;
  readonly baseUrl: string;
  readonly timeoutMs: number;
  readonly maxRetries: number;

  quota(params: { email: string; domain: string }, options?: CallOptions): Promise<QuotaResponse>;

  readonly domains: {
    register(params: RegisterParams, options?: CallOptions): Promise<RegisterResponse>;
    list(params: { email: string }, options?: CallOptions): Promise<DomainListResponse>;
    get(params: DomainRef, options?: CallOptions): Promise<DomainResponse>;
    updateNameservers(params: UpdateNameserversParams, options?: CallOptions): Promise<DomainResponse & ApiResponse>;
    setWhoisPrivacy(params: WhoisPrivacyParams, options?: CallOptions): Promise<WhoisPrivacyResponse>;
    transfer(params: TransferParams, options?: CallOptions): Promise<TransferResponse>;
    delete(params: DomainRef, options?: CallOptions): Promise<ApiResponse>;
  };

  readonly dns: {
    list(params: DomainRef, options?: CallOptions): Promise<DnsRecordsResponse>;
    create(params: DomainRef & { record: DnsRecordInput }, options?: CallOptions): Promise<DnsRecordsResponse>;
    update(params: DomainRef & { id: string | number; record: DnsRecordInput }, options?: CallOptions): Promise<DnsRecordsResponse>;
    delete(params: DomainRef & { id: string | number }, options?: CallOptions): Promise<DnsRecordsResponse>;
  };

  readonly hostedZones: {
    create(params: HostedZoneRef, options?: CallOptions): Promise<HostedZoneCreateResponse>;
    list(params: { email: string }, options?: CallOptions): Promise<ApiResponse & { hostedZones: HostedZone[] }>;
    get(params: HostedZoneRef, options?: CallOptions): Promise<ApiResponse & { hostedZone: HostedZone }>;
    transfer(params: HostedZoneRef & { recipientEmail: string }, options?: CallOptions): Promise<ApiResponse>;
    delete(params: HostedZoneRef, options?: CallOptions): Promise<ApiResponse>;
  };

  /** Low-level call to /api/<partnerId>/<path>, for endpoints this SDK does not wrap yet. */
  request<T = ApiResponse>(method: 'GET' | 'POST', path: string, options?: RequestOptions): Promise<T>;

  toJSON(): { partnerId: string; baseUrl: string };
}

export declare function createPartnerClient(options: ClientOptions): ZerexaPartnerClient;
