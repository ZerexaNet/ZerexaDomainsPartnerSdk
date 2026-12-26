// Zerexa Domains partner SDK.
//
// Client for the inbound partner API (/api/<partnerId>/*): a partner's own
// server registers and manages Zerexa Domains domains and hosted zones for
// its users. Zero dependencies; runs anywhere with a standard fetch: Node.js
// 18+, Deno, Bun, Cloudflare Workers and other edge runtimes.
//
// The inbound token can register, transfer and delete domains, so it must
// stay on the partner's server. The client refuses to run in a browser page
// unless dangerouslyAllowBrowser is set.
//
// Source rule for the CommonJS build (scripts/build-cjs.mjs): exports are
// only `export const|class|function <name>` declarations, no other forms.

export const VERSION = '0.0.1';
export const DEFAULT_BASE_URL = 'https://nic.fj.kg';
export const ZEREXA_DNS_NAMESERVERS = Object.freeze(['ns1.dns.zerexa.net', 'ns2.dns.zerexa.net', 'ns3.dns.zerexa.net', 'ns4.dns.zerexa.net']);

const PARTNER_ID_PATTERN = /^[a-z0-9][a-z0-9-]{0,31}$/;
const EMAIL_PATTERN = /^[^\s@]+@[^\s@]+\.[^\s@]+$/;
// The server asks callers to retry these after retryAfterSeconds.
const BUSY_CODES = new Set(['DOMAIN_BUSY', 'ACCOUNT_BUSY']);
const MAX_RETRY_DELAY_MS = 30000;

export class ZerexaApiError extends Error {
  constructor(message, { status, code = null, retryAfterSeconds = null, body = null } = {}) {
    super(message);
    this.name = 'ZerexaApiError';
    this.status = status;
    this.code = code;
    this.retryAfterSeconds = retryAfterSeconds;
    this.banned = body?.banned === true;
    this.body = body;
  }
}

export class ZerexaNetworkError extends Error {
  constructor(message, { cause, timeout = false } = {}) {
    super(message, cause === undefined ? undefined : { cause });
    this.name = 'ZerexaNetworkError';
    this.timeout = timeout;
  }
}

function isBrowserPage() {
  return typeof window !== 'undefined' && typeof document !== 'undefined';
}

function requireText(params, key) {
  const value = params?.[key];
  if (typeof value !== 'string' || !value.trim()) {
    throw new TypeError(`${key} is required`);
  }
  return value.trim();
}

function requireEmail(params, key = 'email') {
  const value = requireText(params, key).toLowerCase();
  if (!EMAIL_PATTERN.test(value)) throw new TypeError(`${key} is not a valid email address`);
  return value;
}

function requireNameservers(params) {
  const list = params?.nameservers;
  if (!Array.isArray(list) || list.length < 2 || list.length > 10 ||
      list.some((item) => typeof item !== 'string' || !item.trim())) {
    throw new TypeError('nameservers must be an array of 2 to 10 host names');
  }
  return list.map((item) => item.trim());
}

function optionalBoolean(params, key) {
  const value = params?.[key];
  if (value === undefined) return undefined;
  if (typeof value !== 'boolean') throw new TypeError(`${key} must be a boolean`);
  return value;
}

function requireRecordId(params) {
  const id = params?.id;
  if ((typeof id !== 'string' && typeof id !== 'number') || String(id).trim() === '') {
    throw new TypeError('id is required (use the id returned by dns.list)');
  }
  return String(id);
}

function requireRecord(params) {
  const record = params?.record;
  if (!record || typeof record !== 'object' || Array.isArray(record)) {
    throw new TypeError('record must be an object with name, type and content');
  }
  return record;
}

function parseRetryAfter(body, response) {
  const fromBody = Number(body?.retryAfterSeconds);
  if (Number.isFinite(fromBody) && fromBody >= 0) return fromBody;
  const header = Number(response.headers.get('Retry-After'));
  return Number.isFinite(header) && header >= 0 ? header : null;
}

function sleep(ms, signal) {
  return new Promise((resolve, reject) => {
    if (signal?.aborted) {
      reject(signal.reason ?? new Error('Aborted'));
      return;
    }
    const onAbort = () => {
      clearTimeout(timer);
      reject(signal.reason ?? new Error('Aborted'));
    };
    const timer = setTimeout(() => {
      signal?.removeEventListener('abort', onAbort);
      resolve();
    }, ms);
    signal?.addEventListener('abort', onAbort, { once: true });
  });
}

export class ZerexaPartnerClient {
  #token;
  #fetch;
  #userAgent;

  /**
   * @param {object} options
   * @param {string} options.partnerId  Partner ID set in Zerexa admin (the path segment in /api/<partnerId>/).
   * @param {string} options.token      Inbound token for that partner. Server-side only.
   * @param {string} [options.baseUrl]  Defaults to https://nic.fj.kg.
   * @param {number} [options.timeoutMs] Per-attempt timeout, default 15000.
   * @param {number} [options.maxRetries] Retries for busy responses and safe network failures, default 2.
   * @param {Function} [options.fetch]  Custom fetch implementation.
   * @param {string} [options.userAgent] Extra User-Agent text, appended to the SDK's own.
   * @param {boolean} [options.dangerouslyAllowBrowser] Allow use in a browser page. Exposes the token.
   */
  constructor(options = {}) {
    const {
      partnerId,
      token,
      baseUrl = DEFAULT_BASE_URL,
      timeoutMs = 15000,
      maxRetries = 2,
      fetch: fetchImpl,
      userAgent,
      dangerouslyAllowBrowser = false
    } = options;

    if (isBrowserPage() && !dangerouslyAllowBrowser) {
      throw new Error('ZerexaPartnerClient must run on your server: the partner token can register, transfer and delete ' +
        'domains, and anyone who opens this page could read it. Call it from your backend instead. ' +
        'Set dangerouslyAllowBrowser: true only if you accept that risk.');
    }
    if (typeof partnerId !== 'string' || !PARTNER_ID_PATTERN.test(partnerId)) {
      throw new TypeError('partnerId must be 1-32 lowercase letters, digits or hyphens, starting with a letter or digit');
    }
    if (typeof token !== 'string' || !token.trim()) {
      throw new TypeError('token is required');
    }
    let base;
    try {
      base = new URL(baseUrl);
    } catch {
      throw new TypeError('baseUrl must be an absolute URL');
    }
    if (base.protocol !== 'https:' && base.protocol !== 'http:') {
      throw new TypeError('baseUrl must use https');
    }
    if (!Number.isFinite(timeoutMs) || timeoutMs <= 0) throw new TypeError('timeoutMs must be a positive number');
    if (!Number.isInteger(maxRetries) || maxRetries < 0) throw new TypeError('maxRetries must be a non-negative integer');
    if (fetchImpl !== undefined && typeof fetchImpl !== 'function') throw new TypeError('fetch must be a function');
    if (fetchImpl === undefined && typeof globalThis.fetch !== 'function') {
      throw new TypeError('No global fetch is available. Use Node.js 18+ or pass options.fetch.');
    }

    this.partnerId = partnerId;
    this.baseUrl = base.toString().replace(/\/+$/, '');
    this.timeoutMs = timeoutMs;
    this.maxRetries = maxRetries;
    this.#token = token.trim();
    // Resolve global fetch at call time and never call it detached:
    // Cloudflare Workers throws "Illegal invocation" for an unbound fetch.
    this.#fetch = fetchImpl ?? ((...args) => globalThis.fetch(...args));
    this.#userAgent = `zerexa-partner-sdk/${VERSION}${userAgent ? ` ${userAgent}` : ''}`;

    this.domains = Object.freeze({
      /** Register a Zerexa suffix domain. Safe to retry: a repeat returns alreadyRegistered: true. */
      register: (params, opts) => this.request('POST', 'register', {
        body: {
          email: requireEmail(params),
          subdomain: requireText(params, 'subdomain'),
          domain: requireText(params, 'domain'),
          nameservers: requireNameservers(params),
          whoisPrivacy: optionalBoolean(params, 'whoisPrivacy')
        },
        idempotent: true,
        ...opts
      }),
      list: (params, opts) => this.request('GET', 'domains', {
        query: { email: requireEmail(params) }, ...opts
      }),
      get: (params, opts) => this.request('GET', 'domain', {
        query: { email: requireEmail(params), fqdn: requireText(params, 'fqdn') }, ...opts
      }),
      /** Replace the nameservers (2-10). Optionally switch WHOIS privacy in the same call. */
      updateNameservers: (params, opts) => this.request('POST', 'update', {
        body: {
          email: requireEmail(params),
          fqdn: requireText(params, 'fqdn'),
          nameservers: requireNameservers(params),
          whoisPrivacy: optionalBoolean(params, 'whoisPrivacy')
        },
        ...opts
      }),
      setWhoisPrivacy: (params, opts) => {
        const enabled = optionalBoolean(params, 'enabled');
        if (enabled === undefined) throw new TypeError('enabled is required');
        return this.request('POST', 'whois-privacy', {
          body: { email: requireEmail(params), fqdn: requireText(params, 'fqdn'), enabled }, ...opts
        });
      },
      transfer: (params, opts) => this.request('POST', 'transfer', {
        body: {
          email: requireEmail(params),
          fqdn: requireText(params, 'fqdn'),
          recipient_email: requireEmail(params, 'recipientEmail')
        },
        ...opts
      }),
      delete: (params, opts) => this.request('POST', 'delete', {
        body: { email: requireEmail(params), fqdn: requireText(params, 'fqdn') }, ...opts
      })
    });

    this.dns = Object.freeze({
      /** Records of a domain delegated to Zerexa DNS, or of a hosted zone (fqdn = the zone). */
      list: (params, opts) => this.request('GET', 'dns/records', {
        query: { email: requireEmail(params), fqdn: requireText(params, 'fqdn') }, ...opts
      }),
      create: (params, opts) => this.request('POST', 'dns/records', {
        body: { email: requireEmail(params), fqdn: requireText(params, 'fqdn'), action: 'create', record: requireRecord(params) },
        ...opts
      }),
      /** The record name and type cannot change; delete and create instead. */
      update: (params, opts) => this.request('POST', 'dns/records', {
        body: {
          email: requireEmail(params),
          fqdn: requireText(params, 'fqdn'),
          action: 'update',
          id: requireRecordId(params),
          record: requireRecord(params)
        },
        ...opts
      }),
      delete: (params, opts) => this.request('POST', 'dns/records', {
        body: { email: requireEmail(params), fqdn: requireText(params, 'fqdn'), action: 'delete', id: requireRecordId(params) },
        ...opts
      })
    });

    this.hostedZones = Object.freeze({
      /**
       * Host any domain on Zerexa DNS. No ownership check is done server-side:
       * verify that the user owns the domain before calling. Safe to retry.
       */
      create: (params, opts) => this.request('POST', 'hosted-zones', {
        body: { email: requireEmail(params), domain: requireText(params, 'domain') }, idempotent: true, ...opts
      }),
      list: (params, opts) => this.request('GET', 'hosted-zones', {
        query: { email: requireEmail(params) }, ...opts
      }),
      get: (params, opts) => this.request('GET', 'hosted-zone', {
        query: { email: requireEmail(params), domain: requireText(params, 'domain') }, ...opts
      }),
      transfer: (params, opts) => this.request('POST', 'hosted-zones/transfer', {
        body: {
          email: requireEmail(params),
          domain: requireText(params, 'domain'),
          recipient_email: requireEmail(params, 'recipientEmail')
        },
        ...opts
      }),
      delete: (params, opts) => this.request('POST', 'hosted-zones/delete', {
        body: { email: requireEmail(params), domain: requireText(params, 'domain') }, ...opts
      })
    });
  }

  /** Quota pre-check for an email and suffix. Partner registrations are unlimited except for bans. */
  quota(params, opts) {
    return this.request('GET', 'quota', {
      query: { email: requireEmail(params), domain: requireText(params, 'domain') }, ...opts
    });
  }

  /**
   * Low-level call to /api/<partnerId>/<path>. Resolves with the JSON body on
   * success; rejects with ZerexaApiError (HTTP error or success: false) or
   * ZerexaNetworkError (no response, or timeout).
   *
   * Retries: busy responses (DOMAIN_BUSY / ACCOUNT_BUSY) after retryAfterSeconds.
   * Network failures, timeouts and 502/504 only when `idempotent` is true,
   * which defaults to true for GET. A non-idempotent POST that fails in
   * transit is never resent, since the first attempt may have taken effect.
   */
  async request(method, path, { query, body, idempotent = method === 'GET', signal } = {}) {
    const url = new URL(`${this.baseUrl}/api/${this.partnerId}/${path}`);
    if (query) {
      for (const [key, value] of Object.entries(query)) {
        if (value !== undefined && value !== null) url.searchParams.set(key, String(value));
      }
    }
    const headers = {
      Accept: 'application/json',
      Authorization: `Bearer ${this.#token}`
    };
    if (!isBrowserPage()) headers['User-Agent'] = this.#userAgent;
    let payload;
    if (body !== undefined) {
      headers['Content-Type'] = 'application/json';
      // Drop undefined optional fields so the server applies its defaults.
      payload = JSON.stringify(body);
    }

    for (let attempt = 0; ; attempt += 1) {
      let response;
      try {
        response = await this.#send(url, { method, headers, body: payload }, signal);
      } catch (error) {
        if (signal?.aborted) throw signal.reason ?? error;
        const networkError = error instanceof ZerexaNetworkError
          ? error
          : new ZerexaNetworkError(`Request to ${path} failed: ${error?.message || error}`, { cause: error });
        if (idempotent && attempt < this.maxRetries) {
          await sleep(this.#backoff(attempt), signal);
          continue;
        }
        throw networkError;
      }

      const text = await response.text();
      let data = null;
      if (text) {
        try {
          data = JSON.parse(text);
        } catch {
          data = null;
        }
      }

      if (response.ok && data && typeof data === 'object' && data.success !== false) return data;

      const code = typeof data?.code === 'string' ? data.code : (response.ok ? 'INVALID_RESPONSE' : null);
      const message = typeof data?.error === 'string' && data.error
        ? data.error
        : response.ok ? 'Response was not a JSON success body' : `HTTP ${response.status}`;
      const retryAfterSeconds = parseRetryAfter(data, response);
      const error = new ZerexaApiError(message, { status: response.status, code, retryAfterSeconds, body: data });

      const busy = BUSY_CODES.has(code);
      const transient = idempotent && (response.status === 502 || response.status === 504 ||
        (response.status === 503 && !code));
      if ((busy || transient) && attempt < this.maxRetries) {
        const delay = retryAfterSeconds !== null
          ? Math.min(retryAfterSeconds * 1000, MAX_RETRY_DELAY_MS)
          : this.#backoff(attempt);
        await sleep(delay, signal);
        continue;
      }
      throw error;
    }
  }

  #backoff(attempt) {
    return Math.min(500 * 2 ** attempt, MAX_RETRY_DELAY_MS);
  }

  async #send(url, init, signal) {
    if (signal?.aborted) throw signal.reason ?? new Error('Aborted');
    const controller = new AbortController();
    let timedOut = false;
    const timer = setTimeout(() => {
      timedOut = true;
      controller.abort();
    }, this.timeoutMs);
    const onAbort = () => controller.abort();
    signal?.addEventListener('abort', onAbort, { once: true });
    try {
      return await this.#fetch(url.toString(), { ...init, signal: controller.signal });
    } catch (error) {
      if (timedOut) {
        throw new ZerexaNetworkError(`Request timed out after ${this.timeoutMs} ms`, { cause: error, timeout: true });
      }
      throw error;
    } finally {
      clearTimeout(timer);
      signal?.removeEventListener('abort', onAbort);
    }
  }

  /** Keep the token out of console.log / util.inspect / JSON output. */
  toJSON() {
    return { partnerId: this.partnerId, baseUrl: this.baseUrl };
  }
}

export function createPartnerClient(options) {
  return new ZerexaPartnerClient(options);
}
